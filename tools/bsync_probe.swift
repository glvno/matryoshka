// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 michael glaviano
// Bluetooth broadcast sync (#1836, firmware/src/ble_sync.h, D-1398): the Mac as a listener, for the rig session. A CoreBluetooth central
// scans with duplicates allowed and decodes the leader's AD structure (company 0xFFFF, 6 octets) from every advert it
// is told of; CoreMIDI takes the same FM-1's USB MIDI clock (0xF8) with its timestamps. Both on the Mac's host clock.
// At the end (Ctrl-C or SECONDS) it prints:
//   - the adverts: how many (one per advertising event: the Mac reports an event again when it hears another of its
//     channels, so a report with the same sequence number and stamp within 15 ms is the same advert), the spacing of
//     adverts with sequence numbers in a row (30 ms + 0..10 ms as made, 50 ms + 0..10 ms after DIAG 229), the longest
//     silence, the share whose stamp is clean, the pairs
//     (an advert and the one before it, so its stamp has a time);
//   - the line through the pairs (position against the Mac's time): its period (the tempo) and its residuals (the Mac's
//     own reception jitter plus the stamps');
//   - each USB clock against that line: its offset (the USB path's delay less the radio's, a constant) and the offset's
//     spread and drift. The spread is the figure the rig session wants: how well the adverts alone place the leader's ticks.
// The Mac's reception time is coarse (CoreBluetooth gives no radio timestamp), so the line is fitted over all pairs.
//   swiftc -O -o build/bsync_probe tools/bsync_probe.swift && build/bsync_probe [SECONDS] [--name "Matryoshka XXXX"] [--usb "Matryoshka TEST RIG"]
import CoreBluetooth
import CoreMIDI
import Foundation

func now() -> Double {                      // host time, seconds
    var tb = mach_timebase_info_data_t()
    mach_timebase_info(&tb)
    return Double(mach_absolute_time()) * Double(tb.numer) / Double(tb.denom) / 1e9
}
func hostSec(_ t: MIDITimeStamp) -> Double {
    var tb = mach_timebase_info_data_t()
    mach_timebase_info(&tb)
    return Double(t) * Double(tb.numer) / Double(tb.denom) / 1e9
}

struct Advert { let t: Double; let seq: Int; let group: Int; let run: Bool; let clean: Bool; let pos: Double; let rssi: Int }
var adverts: [Advert] = []
var clocks: [(Int, Double)] = []     // (each USB MIDI source's index: several FM-1s share a name) 
var nameFilter: String? = nil
var usbFilter: String? = nil              // (--usb NAME: only that USB MIDI source, e.g. "Matryoshka TEST RIG")
let lock = NSLock()

final class Scanner: NSObject, CBCentralManagerDelegate {
    var cm: CBCentralManager!
    override init() { super.init(); cm = CBCentralManager(delegate: self, queue: DispatchQueue(label: "ble")) }
    func centralManagerDidUpdateState(_ c: CBCentralManager) {
        if c.state == .poweredOn {
            c.scanForPeripherals(withServices: nil, options: [CBCentralManagerScanOptionAllowDuplicatesKey: true])
        } else {
            FileHandle.standardError.write("Bluetooth state \(c.state.rawValue)\n".data(using: .utf8)!)
        }
    }
    func centralManager(_ c: CBCentralManager, didDiscover p: CBPeripheral, advertisementData ad: [String: Any], rssi: NSNumber) {
        let t = now()
        guard let m = ad[CBAdvertisementDataManufacturerDataKey] as? Data, m.count == 8, m[0] == 0xFF, m[1] == 0xFF else { return }
        if let f = nameFilter, (p.name ?? (ad[CBAdvertisementDataLocalNameKey] as? String) ?? "") != f { return }
        let b = [UInt8](m)
        let pos = UInt32(b[3]) | UInt32(b[4]) << 8 | UInt32(b[5]) << 16 | UInt32(b[6]) << 24
        let a = Advert(t: t, seq: Int(b[2] & 7), group: Int(b[2] >> 3 & 7), run: b[2] & 0x40 != 0, clean: b[2] & 0x80 != 0,
                       pos: Double(pos) / 256.0, rssi: rssi.intValue)
        lock.lock(); adverts.append(a); lock.unlock()
    }
}

func midiStart() {
    var client = MIDIClientRef(), port = MIDIPortRef()
    MIDIClientCreateWithBlock("bsync_probe" as CFString, &client) { _ in }
    MIDIInputPortCreateWithProtocol(client, "in" as CFString, ._1_0, &port) { list, ref in
        let src = Int(bitPattern: ref)
        var p = list.pointee.packet
        for _ in 0..<list.pointee.numPackets {
            let w = p.words.0
            if (w >> 28) == 0x1 && (w >> 16) & 0xFF == 0xF8 {   // a system realtime clock (UMP type 1)
                lock.lock(); clocks.append((src, hostSec(p.timeStamp))); lock.unlock()
            }
            p = MIDIEventPacketNext(&p).pointee
        }
    }
    for i in 0..<MIDIGetNumberOfSources() {
        let s = MIDIGetSource(i)
        var name: Unmanaged<CFString>?
        MIDIObjectGetStringProperty(s, kMIDIPropertyDisplayName, &name)
        let n = name?.takeRetainedValue() as String? ?? ""
        if let u = usbFilter { if n != u { continue } } else if !(n.contains("Matryoshka") || n.contains("FM-1") || n.contains("Felucca")) { continue }
        do {
            MIDIPortConnectSource(port, s, UnsafeMutableRawPointer(bitPattern: Int(i) + 1))
            print("USB MIDI in \(Int(i) + 1): \(n)")
        }
    }
}

func report() {
    lock.lock(); let all = adverts; let c = clocks; lock.unlock()
    var a: [Advert] = []
    for x in all {
        if let l = a.last, l.seq == x.seq, l.pos == x.pos, x.t - l.t < 0.015 { continue }
        a.append(x)
    }
    guard a.count > 10 else { print("adverts heard: \(a.count) (too few)"); return }
    let steps = zip(a.dropFirst(), a).filter { $0.seq == ($1.seq + 1) & 7 }.map { ($0.t - $1.t) * 1000 }.filter { $0 < 125 }
    let silence = zip(a.dropFirst(), a).map { ($0.t - $1.t) * 1000 }.max() ?? 0
    let sm = steps.reduce(0, +) / Double(max(steps.count, 1))
    let ssd = (steps.map { ($0 - sm) * ($0 - sm) }.reduce(0, +) / Double(max(steps.count, 1))).squareRoot()
    print(String(format: "adverts heard %d (%d reports) over %.1f s; spacing of consecutive ones (%d with sequence numbers in a row): "
                 + "mean %.2f ms, min %.2f, sd %.2f; the longest silence: max %.2f, clean %.0f %%",
                 a.count, all.count, a.last!.t - a.first!.t, steps.count, sm, steps.min() ?? 0, ssd, silence,
                 100.0 * Double(a.filter { $0.clean }.count) / Double(a.count)))
    // pairs: advert k's stamp is advert k-1's position (same leader, next seq, 19..125 ms apart: 30 or 50 ms adverts and
    // the Mac's own delivery jitter)
    var pts: [(Double, Double)] = []
    for k in 1..<a.count where a[k].seq == (a[k - 1].seq + 1) & 7 && (a[k].t - a[k - 1].t) > 0.019 && (a[k].t - a[k - 1].t) < 0.125 {
        pts.append((a[k - 1].t, a[k].pos))
    }
    guard pts.count > 10 else { print("pairs: \(pts.count) (too few)"); return }
    // unwrap the position (24.8 wraps) and fit t = t0 + per * pos
    var unwrapped: [(Double, Double)] = []
    var base = 0.0, last = pts[0].1
    for (t, p) in pts { if p < last - 8_388_608 { base += 16_777_216 }; last = p; unwrapped.append((t, p + base)) }
    let n = Double(unwrapped.count)
    let mp = unwrapped.map { $0.1 }.reduce(0, +) / n, mt = unwrapped.map { $0.0 }.reduce(0, +) / n
    let sxy = unwrapped.map { ($0.1 - mp) * ($0.0 - mt) }.reduce(0, +), sxx = unwrapped.map { ($0.1 - mp) * ($0.1 - mp) }.reduce(0, +)
    let per = sxy / sxx, t0 = mt - per * mp
    let res = unwrapped.map { ($0.0 - (t0 + per * $0.1)) * 1000 }
    let sd = (res.map { $0 * $0 }.reduce(0, +) / n).squareRoot()
    print(String(format: "pairs %d; the line: %.3f bpm, residuals sd %.2f ms (min %.2f, max %.2f)", pts.count, 60.0 / (per * 24.0), sd,
                 res.min()!, res.max()!))
    // each USB source's clocks against the nearest whole tick of the line (the leader's is the one with the least spread)
    for src in Set(c.map { $0.0 }).sorted() {
    let cs = c.filter { $0.0 == src }.map { $0.1 }
    guard cs.count > 48 else { print("USB \(src): clocks \(cs.count) (connect the FM-1 by USB with CLOCK OUT on)"); continue }
    var off: [Double] = []
    for t in cs where t > unwrapped.first!.0 && t < unwrapped.last!.0 {
        let p = (t - t0) / per
        off.append((t - (t0 + per * p.rounded())) * 1000)
    }
    let mo = off.reduce(0, +) / Double(off.count)
    let so = (off.map { ($0 - mo) * ($0 - mo) }.reduce(0, +) / Double(off.count)).squareRoot()
    let q = off.count / 4
    let first = off.prefix(q).reduce(0, +) / Double(max(q, 1)), lastq = off.suffix(q).reduce(0, +) / Double(max(q, 1))
    print(String(format: "USB %d: clocks %d against the line: offset mean %+.2f ms, sd %.2f ms; first quarter %+.2f, last quarter %+.2f ms",
                 src, off.count, mo, so, first, lastq))
    }
}

var secs = 60.0
var args = CommandLine.arguments.dropFirst()
while let x = args.first {
    args = args.dropFirst()
    if x == "--name", let n = args.first { nameFilter = n; args = args.dropFirst() } else if x == "--usb", let n = args.first { usbFilter = n; args = args.dropFirst() } else if let v = Double(x) { secs = v }
}
let scanner = Scanner()
midiStart()
signal(SIGINT) { _ in report(); exit(0) }
print("listening \(Int(secs)) s ...")
DispatchQueue.main.asyncAfter(deadline: .now() + secs) { report(); exit(0) }
withExtendedLifetime(scanner) { RunLoop.main.run() }
