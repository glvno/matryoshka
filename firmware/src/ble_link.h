/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* FM-1 LINK (#595): one FM-1 leads and connects out to another over Bluetooth (the central role, BLE_CENTRAL 3: no
 * pairing, which an FM-1's peripheral refuses anyway); the other stays a peripheral, as with a Mac. Plain logic over
 * the stack's calls, so firmware/test/ble_link_test.c drives it on the host; midi_ble.c binds it to the stack and runs it
 * from ble_poll (main loop, the radio on).
 *
 *   OFF       FM-1 LINK off (or Bluetooth off): nothing; going there stops the scan and leaves our link.
 *   SEARCH    scan (our advertising stops meanwhile: an FM-1 that searches is not VISIBLE) for the remembered FM-1,
 *             else for the first FM-1 heard: its advertising carries the BLE-MIDI service and a name "Matryoshka XXXX"
 *             (the scan response) or "Matryosh" (the advert, D-1384). A link a Mac made to this FM-1 holds the scan off until it ends.
 *   CONNECT   initiating, then the BLE-MIDI characteristic found and subscribed (ble_central.c); BLK_TRY_MS without
 *             getting there, or a failure, rests.
 *   LINKED    MIDI both ways (BLE_CS_READY): the FM-1 heard is remembered (4 bytes in the settings extension); its end
 *             rests, then searches again.
 *   REST      BLK_REST_MS with the scan off (advertising again), then SEARCH with an empty table.
 *
 * The memory (link_peer, settings_ext.h): byte 0 LINK_PEER_ON (an FM-1 is remembered) and LINK_PEER_RANDOM (its address
 * is a random one), bytes 1..3 its address's three lowest octets, least significant first (the settings extension has
 * room for no more, D-1396). An FM-1 heard matches when its address type and those 24 bits agree and it advertises as an
 * FM-1 (the BLE-MIDI service, the name); the connection takes the whole address from its advertising. FORGET clears it.
 *
 * Needs, before it: ble_scan.h (ble_scan_clear, ble_scan_list), ble.h's BLE_CS_* and BLE_CF_*, LINK_PEER_ON and
 * LINK_PEER_RANDOM (ui.c), BLE_DEVICE_NAME, and the bindings blk_hw_scan (scan on / off), blk_hw_connect (initiate: 1
 * started), blk_hw_cancel (stop initiating or leave our link), blk_hw_state (ble_central_state), blk_hw_fail
 * (ble_central_fail) and blk_hw_other (a link of any kind is up). */
#ifndef BLE_LINK_H
#define BLE_LINK_H

#define LINK_PEER_BYTES 4u
#define BLK_TRY_MS 10000u                       /* initiating and the GATT set-up, at most */
#define BLK_REST_MS 2000u                       /* after a failure or a lost link */
#define BLK_TIMEOUT 0xFFu                       /* blk_run.fail: BLK_TRY_MS ran out (else a BLE_CF_*) */
enum { BLK_OFF, BLK_SEARCH, BLK_CONNECT, BLK_LINKED, BLK_REST };

struct blk_run {
    uint8_t st;                                 /* BLK_* */
    uint8_t scanning;                           /* blk_hw_scan(1) is in force */
    uint8_t fail;                               /* why the last attempt or link ended (BLE_CF_*, BLK_TIMEOUT) */
    uint8_t addr_rand, addr[6];                 /* the FM-1 picked */
    uint8_t peer_fm1;                           /* the other side: a leader's link hello came (link_panel.h), until our
                                                 * link ends (in the padding before t: the pool does not grow) */
    uint8_t sync;                               /* (midi_ble.c) broadcast sync holds the radio and the scan table: its
                                                 * mode (ble_sync_fw.h BSY_*), 0 FM-1 LINK does (#1836, D-1476) */
    uint32_t t;                                 /* fm1_ms when the state began */
};
_Static_assert(sizeof(struct blk_run) == 16u, "blk_run: peer_fm1 and sync sit in the padding (the pool does not grow)");

static void blk_scan_set(struct blk_run *k, int on)
{
    if (k->scanning != (uint8_t)on) {
        k->scanning = (uint8_t)on;
        blk_hw_scan(on);
    }
}

/* to state st: our link left (when one is up or being made), the scan off, the table empty */
static void blk_to(struct blk_run *k, struct ble_scan_tab *tab, uint8_t st, uint32_t now)
{
    if ((k->st == BLK_CONNECT || k->st == BLK_LINKED) && blk_hw_state() != BLE_CS_IDLE)
        blk_hw_cancel();
    blk_scan_set(k, 0);
    ble_scan_clear(tab);
    k->st = st;
    k->t = now;
}

/* a listed advertiser to connect to: an FM-1 (the BLE-MIDI service and a name "Matryoshka ..." from the scan response, or
 * exactly "Matryosh", the advert's shortened name, D-1396), and when one is remembered, that one by its address's type
 * and three lowest octets */
static int blk_pick(const struct ble_found *e, const uint8_t *peer)
{
    static const char name[] = BLE_DEVICE_NAME " ";
    if (!e->midi || (memcmp(e->name, name, sizeof name - 1u) && (memcmp(e->name, name, 8) || e->name[8])))
        return 0;
    return !(peer[0] & LINK_PEER_ON)
           || (e->addr_rand == !!(peer[0] & LINK_PEER_RANDOM) && !memcmp(e->addr, peer + 1, LINK_PEER_BYTES - 1u));
}

static void blk_search(struct blk_run *k, const struct ble_scan_tab *tab, const uint8_t *peer, uint32_t now)
{
    uint8_t idx[BLE_SCAN_N];
    uint32_t i, n;
    if (blk_hw_other()) {                       /* (a Mac connected meanwhile: the scan waits for its link to end) */
        blk_scan_set(k, 0);
        return;
    }
    blk_scan_set(k, 1);
    n = ble_scan_list(tab, idx);
    for (i = 0; i < n; i++) {
        const struct ble_found *e = &tab->e[idx[i]];
        if (!blk_pick(e, peer))
            continue;
        blk_scan_set(k, 0);
        memcpy(k->addr, e->addr, 6);
        k->addr_rand = e->addr_rand;
        if (blk_hw_connect(k->addr, k->addr_rand)) {
            k->st = BLK_CONNECT;
            k->t = now;
        }                                       /* (not now: the scan again at the next pass) */
        return;
    }
}

/* every pass while the radio is on; want: FM-1 LINK on. 1: peer changed (an FM-1 newly remembered: save it) */
static int blk_step(struct blk_run *k, struct ble_scan_tab *tab, uint8_t *peer, int want, uint32_t now)
{
    uint8_t cs, m[LINK_PEER_BYTES];
    if (!want) {
        if (k->st != BLK_OFF)
            blk_to(k, tab, BLK_OFF, now);
        return 0;
    }
    switch (k->st) {
    case BLK_OFF:
        blk_to(k, tab, BLK_SEARCH, now);
        return 0;
    case BLK_REST:
        if (now - k->t < BLK_REST_MS)
            return 0;
        blk_to(k, tab, BLK_SEARCH, now);
        return 0;
    case BLK_SEARCH:
        blk_search(k, tab, peer, now);
        return 0;
    case BLK_CONNECT:
        cs = blk_hw_state();
        if (cs == BLE_CS_READY) {
            k->st = BLK_LINKED;
            k->fail = BLE_CF_NONE;
            m[0] = (uint8_t)(LINK_PEER_ON | (k->addr_rand ? LINK_PEER_RANDOM : 0u));
            memcpy(m + 1, k->addr, LINK_PEER_BYTES - 1u);
            if (!memcmp(m, peer, LINK_PEER_BYTES))
                return 0;
            memcpy(peer, m, LINK_PEER_BYTES);
            return 1;
        }
        if (cs == BLE_CS_IDLE || now - k->t >= BLK_TRY_MS) {
            k->fail = cs == BLE_CS_IDLE ? blk_hw_fail() : BLK_TIMEOUT;
            blk_to(k, tab, BLK_REST, now);
        }
        return 0;
    default:                                    /* BLK_LINKED */
        if (blk_hw_state() != BLE_CS_READY) {
            k->fail = blk_hw_fail();
            blk_to(k, tab, BLK_REST, now);
        }
        return 0;
    }
}

/* FORGET (the memory already cleared): a link or an attempt in progress ends, and the search starts afresh */
static void blk_forgot(struct blk_run *k, struct ble_scan_tab *tab, uint32_t now)
{
    if (k->st != BLK_OFF)
        blk_to(k, tab, BLK_SEARCH, now);
}

#endif
