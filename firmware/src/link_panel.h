/* SPDX-License-Identifier: GPL-3.0-only */
/* FM-1 LINK and the panel (D-1396, D-456): an FM-1 never sends its own panel control changes (the buttons', the knobs'
 * and the encoders' CCs, panel.c BTN_CC / ENC_CC) to the other FM-1, which would take them as its own panel (ARP, GLO,
 * K1..K4). They still go out over USB. The keys' notes, Note Out (the sidechain's CC 119 on channel 16), the clock and
 * the transport still cross: they leave through midi_out_event, which taps Bluetooth (usb.c, midi_ble.c).
 * Each FM-1 filters its own sends. The leader (the central) knows it is linked; at link-up it sends the other FM-1 the
 * link hello, F0 7D 4D 31 0D F7 (protocol.ts: the editor's SysEx head and command 0D, LINK_HELLO), and that FM-1 keeps
 * it in blk_run.peer_fm1 until its link ends (midi_ble.c ble_app_state). Included by midi_ble.c and test/ble_test.c. */
#ifndef LINK_PANEL_H
#define LINK_PANEL_H

#define LINK_HELLO_CMD 0x0Du
/* the hello as two USB-MIDI event packets (CIN 4: a SysEx's first three bytes; CIN 7: its last three) */
#define LINK_HELLO_P1 (0x04u | 0xF0u << 8 | 0x7Du << 16 | 0x4Du << 24)
#define LINK_HELLO_P2 (0x07u | 0x31u << 8 | LINK_HELLO_CMD << 16 | 0xF7u << 24)

/* a SysEx frame without its F0 and F7 (tuning.h's ble_sx): the hello */
static int link_hello_is(const uint8_t *p, uint32_t n)
{
    return n == 4u && p[0] == 0x7Du && p[1] == 0x4Du && p[2] == 0x31u && p[3] == LINK_HELLO_CMD;
}

/* main.c midi_send: a panel packet. linked: FM-1 LINK runs (this FM-1 leads it, or the other FM-1 said hello) */
static void link_panel_out(uint32_t pkt, int linked)
{
    if (linked && (pkt & 15u) == 0xBu)  /* (CIN 0xB: a control change) */
        midi_out_usb(pkt);
    else
        midi_out_event(pkt);
}

#endif
