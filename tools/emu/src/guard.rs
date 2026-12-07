//! The chip's protection windows for cpu0 (firmware/hal/fm1_guard.h), which fm1-emu does not model (#1755):
//!
//! - **Write limits.** `FM1_WR_LIMIT_L(n)` / `FM1_WR_LIMIT_H(n)` (0x1EEE2C0 + 4n / 0x1EEE280 + 4n) bound window n, and
//!   bit n of `FM1_C0_WR_LIMIT_EN` (0x1EEE348) arms it. A cpu0 write that touches an armed window raises the CPU
//!   exception on the chip (DBG_MSG bit 13). The firmware arms the two stack guard bands (windows 0 and 1,
//!   `fm1_guard_enable`) and the reserved top of RAM, 0x01C7FD50..0x01C7FFFF: boot info, mailbox and the vector table
//!   (window 2, `fm1_guard_lock_top`). The #594 spike attached two interrupt handlers after that lock: every boot faulted
//!   on the test rig before USB came up, while the emulator let the vector write through (build/ble594/brick-analysis.md).
//! - **PC limits.** `FM1_PC_LIMIT0_L..H` and `FM1_PC_LIMIT1_L..H` (0x1EEE384 / 0x1EEE380, 0x1EEE38C / 0x1EEE388): an
//!   instruction fetched outside both windows raises the exception (DBG_MSG bit 12). Both are open (the whole address
//!   space) until the firmware writes them, as the chip must leave them, since our boot runs before it sets them.
//!
//! Where the chip raises the exception, the emulator halts instead (`take_fault`, machine.rs `run_blocks`), naming the
//! address, the window and the pc of the instruction: on the chip the firmware's crash report would run and restart it
//! (on the rig, a red CRASH screen every few seconds), which tells less. The faulting write does not land.
//!
//! Not modelled: the debug unit's write enable (`FM1_DBG_WR_EN`; these registers take every write), the stack limit
//! (`FM1_EMU_SSP` / `FM1_EMU_USP`: a stack that grows into a guard band still faults on its write there), the bus-invalid
//! checks, the second core (`C0_WR_LIMIT_EN` is cpu0's; its PC limits are not applied to cpu1) and the JIT
//! (`M1EMU_JIT`, which skips the per-instruction hook the PC limits use; the write limits still apply).

const X2: u32 = 0x01EE_E000;
const WR_H: u32 = X2 + 0x280;
const WR_L: u32 = X2 + 0x2C0;
const WR_EN: u32 = X2 + 0x348;
const PC0_H: u32 = X2 + 0x380;
const PC1_L: u32 = X2 + 0x38C;
const WINDOWS: usize = 16;
/// The top of RAM's window as `fm1_guard_lock_top` sets it, and the vector table in it (hal/fm1_irq.h FM1_VEC)
const TOP: (u32, u32) = (0x01C7_FD50, 0x01C7_FFFF);
const VEC: u32 = 0x01C7_FE00;

pub struct Guard {
    wr_h: [u32; WINDOWS],
    wr_l: [u32; WINDOWS],
    wr_en: u32,
    /// PC_LIMIT0_H, PC_LIMIT0_L, PC_LIMIT1_H, PC_LIMIT1_L (register order)
    pc: [u32; 4],
    /// the armed write windows (lo, hi, n), worked out when a register changes
    armed: [(u32, u32, u8); WINDOWS],
    n_armed: usize,
    /// a PC limit is narrower than the whole address space
    pc_on: bool,
    /// the instruction retiring now (`fetch`): the one that makes a faulting write
    pc_now: u32,
    fault: Option<String>,
}

impl Guard {
    pub fn new() -> Guard {
        Guard {
            wr_h: [0; WINDOWS],
            wr_l: [0; WINDOWS],
            wr_en: 0,
            pc: [u32::MAX, 0, u32::MAX, 0],
            armed: [(0, 0, 0); WINDOWS],
            n_armed: 0,
            pc_on: false,
            pc_now: 0,
            fault: None,
        }
    }

    /// The register at `a`, if it is one of these
    fn reg(&mut self, a: u32) -> Option<&mut u32> {
        let o = a.wrapping_sub(WR_H);
        if o > PC1_L - WR_H || a & 3 != 0 {
            return None;
        }
        match a {
            WR_EN => Some(&mut self.wr_en),
            _ if a < WR_L => Some(&mut self.wr_h[(o / 4) as usize]),
            _ if a < WR_L + 4 * WINDOWS as u32 => Some(&mut self.wr_l[((a - WR_L) / 4) as usize]),
            _ if a >= PC0_H => Some(&mut self.pc[((a - PC0_H) / 4) as usize]),
            _ => None,
        }
    }

    /// cpu0 reads `a` (32 bits): Some = one of these registers
    #[inline(always)]
    pub fn read32(&mut self, a: u32) -> Option<u32> {
        if a.wrapping_sub(WR_H) > PC1_L - WR_H {
            return None;
        }
        self.reg(a).map(|r| *r)
    }

    /// cpu0 writes `v` to `a` (32 bits): true = one of these registers took it
    #[inline(always)]
    pub fn write_reg(&mut self, a: u32, v: u32) -> bool {
        if a.wrapping_sub(WR_H) > PC1_L - WR_H {
            return false;
        }
        self.set(a, v)
    }

    #[inline(never)]
    fn set(&mut self, a: u32, v: u32) -> bool {
        let Some(r) = self.reg(a) else { return false };
        *r = v;
        self.n_armed = 0;
        for n in 0..WINDOWS {
            if self.wr_en >> n & 1 != 0 && self.wr_l[n] <= self.wr_h[n] {
                self.armed[self.n_armed] = (self.wr_l[n], self.wr_h[n], n as u8);
                self.n_armed += 1;
            }
        }
        let [h0, l0, h1, l1] = self.pc;
        self.pc_on = !(l0 == 0 && h0 == u32::MAX || l1 == 0 && h1 == u32::MAX);
        true
    }

    /// cpu0 writes `len` bytes at `a`: false = an armed window covers one of them (the chip faults; the write is dropped)
    #[inline(always)]
    pub fn write_ok(&mut self, a: u32, len: u32) -> bool {
        self.n_armed == 0 || self.check_write(a, len)
    }

    #[inline(never)]
    fn check_write(&mut self, a: u32, len: u32) -> bool {
        let end = a.wrapping_add(len - 1);
        let Some(&(lo, hi, n)) = self.armed[..self.n_armed].iter().find(|(lo, hi, _)| a <= *hi && end >= *lo) else {
            return true;
        };
        if self.fault.is_none() {
            let what = if (lo, hi) == TOP {
                let vec = if a >= VEC { format!(", FM1_VEC[{}]", (a - VEC) / 4) } else { String::new() };
                format!("the top of RAM (boot info, mailbox, vectors; fm1_guard_lock_top){vec}")
            } else {
                "a stack guard band (fm1_guard_enable)".to_string()
            };
            self.fault = Some(format!(
                "write limit: cpu0 wrote {len} B at {a:#010x} from pc {:#010x}, inside armed window {n} \
                 {lo:#010x}..{hi:#010x}: {what}. The chip raises the CPU exception here (DBG_MSG bit 13, hal/fm1_guard.h)",
                self.pc_now
            ));
        }
        false
    }

    /// cpu0 runs the instruction at `pc` (the interpreter's retire hook, before it runs)
    #[inline(always)]
    pub fn fetch(&mut self, pc: u32) {
        self.pc_now = pc;
        if self.pc_on {
            self.check_pc(pc);
        }
    }

    #[inline(never)]
    fn check_pc(&mut self, pc: u32) {
        let [h0, l0, h1, l1] = self.pc;
        if (l0..=h0).contains(&pc) || (l1..=h1).contains(&pc) || self.fault.is_some() {
            return;
        }
        self.fault = Some(format!(
            "PC limit: cpu0 runs pc {pc:#010x}, outside both windows {l0:#010x}..{h0:#010x} and {l1:#010x}..{h1:#010x} \
             (fm1_guard_enable). The chip raises the CPU exception here (DBG_MSG bit 12, hal/fm1_guard.h)"
        ));
    }

    /// The first fault since the last call, if any
    pub fn take_fault(&mut self) -> Option<String> {
        self.fault.take()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// C0_WR_LIMIT_EN read, changed and written back, as the firmware's `|=` / `&=` do
    fn en(g: &mut Guard, f: impl Fn(u32) -> u32) {
        let v = f(g.read32(WR_EN).unwrap());
        assert!(g.write_reg(WR_EN, v));
    }

    /// fm1_guard_enable(FM1_GUARD_WRITE), as the firmware writes it (app.ld's guard bands)
    fn armed() -> Guard {
        let mut g = Guard::new();
        for (a, v) in [(WR_L, 0x01C7_6200), (WR_H, 0x01C7_62FF), (WR_L + 4, 0x01C7_A000), (WR_H + 4, 0x01C7_A0FF)] {
            assert!(g.write_reg(a, v));
        }
        en(&mut g, |v| v | 3);
        g
    }

    #[test]
    fn the_top_faults_only_once_locked() {
        let mut g = armed();
        assert!(g.write_ok(0x01C7_FE74, 4)); // before fm1_guard_lock_top: the vectors are still attached
        assert!(g.write_reg(WR_L + 8, TOP.0));
        assert!(g.write_reg(WR_H + 8, TOP.1));
        en(&mut g, |v| v | 4);
        assert_eq!(g.read32(WR_EN), Some(7)); // fm1_guard_top_locked reads it back
        g.fetch(0x0200_1234);
        assert!(g.write_ok(0x01C7_FD4C, 4)); // just below
        assert!(!g.write_ok(0x01C7_FE74, 4)); // FM1_VEC[29]: the #594 spike's ble_boot
        let f = g.take_fault().unwrap();
        assert!(f.contains("0x01c7fe74") && f.contains("FM1_VEC[29]") && f.contains("pc 0x02001234"), "{f}");
        assert!(!g.write_ok(0x01C7_FD4F, 2)); // a halfword reaching into it
        assert!(g.take_fault().is_some());
        en(&mut g, |v| v & !4); // fm1_guard_unlock_top
        assert!(g.write_ok(0x01C7_FE74, 4));
        assert!(g.write_reg(WR_EN, 0)); // fm1_enter_uboot drops them all
        assert!(g.write_ok(0x01C7_6280, 1));
        assert!(g.take_fault().is_none());
    }

    #[test]
    fn the_stack_guard_bands() {
        let mut g = armed();
        assert!(g.write_ok(0x01C7_6300, 4)); // _ustack_lo
        assert!(!g.write_ok(0x01C7_62FC, 4));
        assert!(g.take_fault().unwrap().contains("stack guard band"));
        assert!(!g.write_ok(0x01C7_A000, 1));
        assert!(g.write_ok(0x01C7_A100, 4)); // _sstack_lo
    }

    #[test]
    fn pc_limits_open_until_set() {
        let mut g = Guard::new();
        g.fetch(0x0000_0010);
        assert!(g.take_fault().is_none());
        // fm1_guard_enable(FM1_GUARD_PC): the XIP code and the RAM code
        for (a, v) in [(PC0_H + 4, 0x0200_0120), (PC0_H, 0x0208_0000), (PC1_L, 0x01C0_0100), (PC1_L - 4, 0x01C7_F72F)] {
            assert!(g.write_reg(a, v));
        }
        g.fetch(0x0200_0120);
        g.fetch(0x01C7_F72F);
        assert!(g.take_fault().is_none());
        g.fetch(0x0208_0004);
        assert!(g.take_fault().unwrap().contains("pc 0x02080004"));
        // fm1_guard_pc_open
        for (a, v) in [(PC0_H + 4, 0), (PC0_H, u32::MAX), (PC1_L, 0), (PC1_L - 4, u32::MAX)] {
            assert!(g.write_reg(a, v));
        }
        g.fetch(0x0000_0010);
        assert!(g.take_fault().is_none());
    }

    #[test]
    fn other_registers_pass_by() {
        let mut g = Guard::new();
        assert!(!g.write_reg(X2 + 0x340, 1)); // FM1_DBG_EN: still fm1-soc's
        assert_eq!(g.read32(X2 + 0x344), None);
        assert_eq!(g.read32(X2 + 0x27C), None);
        assert_eq!(g.read32(X2 + 0x390), None);
    }
}
