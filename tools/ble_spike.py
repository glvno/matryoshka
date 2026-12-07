#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""#594 spike (rig only): the BLE DIAG pages of a spike build (firmware/src/midi_ble.c), over the USB link.

  tools/ble_spike.py --rig state          what the radio, the VM trims and the start-up did (pages 210, 215, 220)
  tools/ble_spike.py --rig trims          the four trim records the VM gave (pages 211..214)
  tools/ble_spike.py --rig on | off       arm (the first on of a boot: VM trims, vectors) and start the radio (only while
                                          nothing sounds, never in safe mode) / stop advertising (216 / 217); both report
                                          the measured calibration a unit without VM trims runs (D-1387)
  tools/ble_spike.py --rig counts         BLE MIDI in and out counters (218)
  tools/ble_spike.py --rig note [N]       N test notes (C4, 100 ms) out through midi_out_event: USB and BLE (219)
  tools/ble_spike.py --rig clocklog       the last 32 BLE clocks' arrival (radio, drain) and their periods (220..228)
"""
import json
import statistics
import struct
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import m1_link  # noqa: E402


def page(link, n):
    p = link.ask(m1_link.frame(0x2B, [n]), (0x4B, n))
    return bytes(p[1:])


def words(b):
    return list(struct.unpack(f"<{len(b) // 4}I", b[: len(b) // 4 * 4]))


def state(link):
    s = words(page(link, 210))
    v = words(page(link, 215))
    c = words(page(link, 220))
    flags = s[0]
    out = {
        "cal": bool(flags & 1), "up": bool(flags & 2), "on": bool(flags & 4), "connected": bool(flags & 8),
        "midi_ready": bool(flags & 16), "quiet": bool(flags & 32), "armed": bool(flags & 64),
        "skip_last_start_failed": bool(flags & 128), "gone_for_update": bool(flags & 256),
        "measures_calibration": bool(flags & 512),
        "crumb": f"{s[1]:08X}", "ble_irqs": s[2], "prev_crumb": f"{s[3]:08X}", "rf_ops": s[4],
        "rf_sections": f"{s[5]:08X}", "bbp_timeouts": s[6] & 0xFFFF, "spi_timeouts": s[6] >> 16,
        "addr_bytes_0_1_4_5": f"{s[7]:08X}",
        "vm_area": f"{v[0]:#x}", "vm_size": v[1], "vm_end": v[2], "vm_nrec": v[3] & 0xFFFF,
        "vm_have": f"{(v[3] >> 16) & 0xFF:#x}", "vm_ok187": v[3] >> 24, "vm_wrong_len": v[4] & 0xFF,
        "vm_read_err": (v[4] >> 8) & 0xFF, "vco_found": v[5] & 0xFF, "vco_band": (v[5] >> 8) & 0xFF,
        "vco_steps": (v[5] >> 16) & 0xFF, "burst_writes": v[5] >> 24, "lut_words": v[6] & 0xFFFF, "trims": v[6] >> 16,
        "skipped": v[7] & 0xFFFF, "bad_op": (v[7] >> 16) & 0xFF, "last_section": v[7] >> 24,
        "clk_rx": c[0], "clk_drained": c[1], "links": c[4], "start_us": c[5], "rf_ran": c[6] & 0xFF,
        "start_rc": c[6] >> 8, "conn_interval_1250us": c[7] & 0xFFFF, "att_mtu": c[7] >> 16,
    }
    h = words(page(link, 229))
    out.update(zip(("hw_events", "hw_rx", "hw_rx_repeat", "hw_rx_error", "hw_tx", "hw_acked"), h[:6]))
    out.update(hw_connects=h[6] & 0xFFFF, hw_late_instant=h[6] >> 16, isr_max_us=h[7] / (c[3] or 24))
    print(json.dumps(out, indent=1))


def clocklog(link):
    c = words(page(link, 220))
    n, tpu = c[0], c[3] or 24
    slots = []
    for p in range(221, 229):
        w = words(page(link, p))
        slots += [(w[2 * i], w[2 * i + 1]) for i in range(4)]
    k = min(n, 32)
    order = [slots[(n - k + i) % 32] for i in range(k)]   # oldest first
    rx = [a for a, _ in order]
    dr = [b for _, b in order]
    per = [((b - a) & 0xFFFFFFFF) / tpu for a, b in zip(rx, rx[1:])]
    lag = [((d - r) & 0xFFFFFFFF) / tpu for r, d in zip(rx, dr)] if c[1] >= n else []
    res = {"clocks_seen": n, "kept": k}
    if len(per) > 2:
        res.update(period_mean_us=statistics.mean(per), period_sd_us=statistics.pstdev(per), period_min_us=min(per),
                   period_max_us=max(per))
    if lag:
        res.update(drain_lag_mean_us=statistics.mean(lag), drain_lag_max_us=max(lag))
    res["periods_us"] = [round(x) for x in per]
    print(json.dumps(res, indent=1))


def main():
    a = sys.argv[1:]
    link = m1_link.link_from_args(a)
    cmd = a[0] if a else "state"
    if cmd == "state":
        state(link)
    elif cmd == "trims":
        b = b"".join(page(link, p) for p in range(211, 215))[:97]
        print(json.dumps({"x106": b[0:2].hex(), "x107": b[2:9].hex(), "x108": b[9:29].hex(), "x187": b[29:97].hex()}, indent=1))
    elif cmd in ("on", "off"):
        w = words(page(link, 216 if cmd == "on" else 217))
        rcs = ["on", "already", "(unused)", "not quiet", "previous start never finished: off this boot",
               "not now: booting, safe mode or update mode", "stopped for an update: off until the next boot"]
        out = {"rc": w[0], "rc_is": rcs[w[0]] if w[0] < len(rcs) else "?", "start_us": w[1]}
        if len(w) >= 8:
            s8 = lambda x: x - 256 if x > 127 else x  # noqa: E731
            out.update(cal_on=w[2] & 1, cal_scanned=(w[2] >> 1) & 1, cal_trimmed=(w[2] >> 2) & 1,
                       cal_mid_found=(w[2] >> 8) & 0xFF, cal_mid=(w[2] >> 16) & 0xFF, cal_bank121=w[2] >> 24,
                       cal_scan_rc=s8(w[3] & 0xFF), cal_trim_rc=s8((w[3] >> 8) & 0xFF), cal_txlo_i=(w[3] >> 16) & 0xFF,
                       cal_txlo_q=w[3] >> 24, cal_scan_us=w[4], cal_trim_us=w[5], cal_to_filter=w[6] & 0xFFFF,
                       cal_to_dem=w[6] >> 16, cal_dem_reads=w[7] & 0xFFFF, cal_bbp_timeouts=w[7] >> 16)
        print(json.dumps(out))
    elif cmd == "counts":
        w = words(page(link, 218))
        print(json.dumps(dict(zip(("in_pushed", "in_dropped", "in_full", "drained", "drained_on", "out_queued", "out_full",
                                   "out_sent"), w))))
    elif cmd == "note":
        for _ in range(int(a[1]) if len(a) > 1 else 1):
            w = words(page(link, 219))
            time.sleep(0.3)
        print(json.dumps({"links": w[0], "ble_out_waiting": w[1]}))
    elif cmd == "clocklog":
        clocklog(link)
    elif cmd == "clockout":                     # on | off: CLOCK OUT until the next boot (DIAG 230 / 231), not saved
        p = page(link, 230 if a[1:2] == ["on"] else 231)
        print(json.dumps({"clock_out": p[0], "transport_out": p[1]}))
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
