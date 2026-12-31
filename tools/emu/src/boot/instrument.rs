// SPDX-License-Identifier: GPL-3.0-only
//! Issue #2221: transfer through boot's USB mailbox, then play a saved step on a cold, normal build.
use super::{frame, reply, Link, HELLO, INFO};
use crate::machine::Machine;
use crate::smoke::{crc16, quick_start, wait_text, C4, DEVICE_PAGE, HOME, LOUD, QUIET};

const ENV: u8 = 4;
const GLO: u8 = 7;
const SAVE: u8 = 9;
const SEQ: u8 = 11;
const PLAY: u8 = 12;
const REC: u8 = 13;
const PRESET: u8 = 6;

fn request(m: &mut Machine, link: &mut Link, cmd: u8, payload: &[u8], response: u8) -> Result<Vec<u8>, String> {
    link.send(&frame(cmd, payload));
    link.wait(m, 5000, |msg| reply(msg, response))?.ok_or_else(|| format!("no reply to {cmd:#x} at {} ms", m.ms()))
}

fn features(m: &mut Machine, link: &mut Link, expected: u8) -> Result<(), String> {
    let info = request(m, link, HELLO, &[], INFO)?;
    let flags = info.get(35).copied().unwrap_or_default();
    if flags & 5 != expected {
        return Err(format!("INFO byte 35: {flags:#x}, expected instrument/bank bits {expected:#x}"));
    }
    Ok(())
}

fn slot(m: &mut Machine, link: &mut Link, id: u8, kind: u8) -> Result<usize, String> {
    let p = request(m, link, 0x15, &[id], 0x42)?;
    if p.len() != 25 || p[0] != id || p[1] != kind || p[24] != 0 {
        return Err(format!("expected SLOT_INFO {id} type {kind}, format 0; got {p:?}"));
    }
    Ok(u16::from_le_bytes([p[2], p[3]]) as usize)
}

// instrument-link.ts: LIST, GET, CHUNK, INSTALL. The first GET supplies the length and CRC.
fn exchange(m: &mut Machine, link: &mut Link, header: [u8; 2], offset: usize, meta: &[u8], data: &[u8]) -> Result<Vec<u8>, String> {
    let mut p = Vec::with_capacity(8 + data.len());
    p.extend(header);
    p.extend((offset as u16).to_le_bytes());
    p.extend(meta);
    p.extend(data);
    let r = request(m, link, 0x0f, &p, 0x6f)?;
    let echoed = if header[0] == 1 && offset == 0 { 4 } else { 8 };
    if r.len() < 9 || r[..echoed] != p[..echoed] || r[8] != 0 {
        return Err(format!("instrument {:?}: reply {:?}", &p[..8], r.get(..9).unwrap_or(&r)));
    }
    Ok(r)
}

fn transfer(m: &mut Machine, link: &mut Link, ins: &[u8]) -> Result<u8, String> {
    features(m, link, 5)?;
    let [lo, hi] = (ins.len() as u16).to_le_bytes();
    let [a, b] = crc16(ins).to_le_bytes();
    let meta = [lo, hi, a, b];
    for (i, chunk) in ins.chunks(384).enumerate() {
        exchange(m, link, [2, 255], i * 384, &meta, chunk)?;
    }
    exchange(m, link, [3, 255], ins.len(), &meta, &[])?;
    features(m, link, 1)?;
    let list = exchange(m, link, [0, 255], 0, &[0; 4], &[])?;
    let mask = u64::from_le_bytes(list[9..].try_into().map_err(|_| "bad instrument mask length")?);
    if mask.count_ones() != 1 { return Err(format!("expected one instrument, mask {mask:#x}")); }
    let id = mask.trailing_zeros() as u8;
    if slot(m, link, id, 3)? != ins.len() { return Err("wrong INS1 slot length".into()); }
    for (i, chunk) in ins.chunks(256).enumerate() {
        let r = exchange(m, link, [1, id], i * 256, if i == 0 { &[0; 4] } else { &meta }, &[])?;
        if r[4..8] != meta || &r[9..] != chunk { return Err(format!("INS1 readback mismatch at {}", i * 256)); }
    }
    println!("INS1: {} bytes installed and read back in slot {id}", ins.len());
    Ok(id)
}

fn screen(m: &mut Machine, text: &str, max: u64) -> Result<(), String> {
    if !wait_text(m, text, max)? {
        std::fs::create_dir_all("build/emu").map_err(|e| e.to_string())?;
        m.snap("build/emu/instrument-failure.png");
        return Err(format!("LCD missing {text:?} at {} ms (build/emu/instrument-failure.png)", m.ms()));
    }
    Ok(())
}

fn home(m: &mut Machine) -> Result<(), String> {
    quick_start(m, 9000)?;
    screen(m, DEVICE_PAGE, 9000)?;
    m.run_for(2500)
}

pub(crate) fn run(app: &[u8], link_bin: &str, fixture: &str) -> Result<(), String> {
    let read = |p: &str| std::fs::read(p).map_err(|e| format!("{p}: {e}"));
    let ins = read(fixture)?;
    if !ins.starts_with(b"INS1") || ins.len() <= 384 || ins.len() > u16::MAX as usize {
        return Err("expected the multi-chunk glass.ins from tools/instrument_test.sh".into());
    }
    let button = if crate::repo::factory_name() == Some("matryoshka-factory-modern146.bin") { GLO } else { ENV };
    let mut m = Machine::boot(&read(link_bin)?, None);
    let mut link = Link::new();
    home(&mut m)?;
    screen(&mut m, "MONOLITH D", 500)?;
    let id = transfer(&mut m, &mut link, &ins)?;

    // First factory instrument -> None -> the sole user entry. Commit on release.
    m.key(button, true);
    m.run_for(150)?;
    m.turn(PRESET, -2, 400)?;
    screen(&mut m, "Glass Bass", 600)?;
    m.key(button, false);
    m.run_for(2200)?;
    // An empty pattern cannot pass the later PLAY test just because a factory loop is running.
    let mark = m.mark();
    m.tap(PLAY, 120, 500)?;
    if m.peak_since(mark) >= QUIET { return Err("expected an empty first step before recording".into()); }
    m.tap(PLAY, 120, 400)?;
    m.tap(SEQ, 120, 400)?;
    m.tap(REC, 120, 500)?;
    screen(&mut m, "STEP 01/16", 500)?;
    m.tap(C4, 120, 400)?;
    screen(&mut m, "STEP 02/16", 500)?;
    m.tap(HOME, 120, 400)?;
    m.tap(HOME, 120, 400)?;
    m.tap(SAVE, 120, 50)?;
    screen(&mut m, "SAVED", 3000)?;
    link.run(&mut m, 500)?;
    let n = slot(&mut m, &mut link, 0, 4)?;
    if n == 0 || slot(&mut m, &mut link, id, 3)? != ins.len() { return Err("missing project or instrument after SAVE".into()); }
    println!("MTP1: {n} bytes in slot 0 after step entry and SAVE");
    let flash = m.flash();
    drop(m);

    // No editor, mailbox or key presses to start notes. Only the saved step can sound.
    let mut m = Machine::boot(app, Some(&flash));
    home(&mut m)?;
    let idle = m.mark();
    m.run_for(250)?;
    if m.peak_since(idle) >= QUIET { return Err("normal build not silent before PLAY".into()); }
    let mark = m.mark();
    m.tap(PLAY, 120, 500)?;
    let peak = m.peak_since(mark);
    if peak <= LOUD { return Err(format!("saved step did not play on the normal build (peak {peak})")); }
    m.tap(PLAY, 120, 400)?;
    // The card can also exist as factory Silver Box. Only the attached user source has these presets.
    m.turn(PRESET, 1, 400)?;
    let first = crate::font::on_screen(m.lcd(), "ORIGINAL");
    screen(&mut m, if first { "ORIGINAL" } else { "VARIATION" }, 500)?;
    m.turn(PRESET, 1, 400)?;
    screen(&mut m, if first { "VARIATION" } else { "ORIGINAL" }, 500)?;
    println!("instrument check: PASS (normal cold boot, recorded C4 peak {peak}, both Glass Bass presets)");
    Ok(())
}
