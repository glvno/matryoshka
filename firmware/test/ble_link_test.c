/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* FM-1 LINK's state machine on the host (#595, firmware/src/ble_link.h): fed advertising reports through the stack's
 * own scan table (firmware/src/ble/ble_scan.c, as the firmware builds it), over stand-ins for the stack's calls. It
 * searches only while wanted and while no Mac holds a link to this FM-1, picks an FM-1 by its BLE-MIDI service and name
 * (and only the remembered one once there is one: its address's type and three lowest octets), connects, remembers it in
 * 4 bytes once MIDI runs both ways, rests 2 s
 * after a failure, a lost link or 10 s without getting there, and FORGET starts the search afresh.
 *   tools/ble_test.sh */
#include <stdio.h>
#include <string.h>

#define BLE_API static
#define BLE_CENTRAL 3
#define BLE_SCAN_N 4u                   /* (midi_ble.c's) */
#define BLE_DEVICE_NAME "Matryoshka"
#include "../src/ble/ble.h"
#include "../src/ble/ble_scan.c"
#define LINK_PEER_ON 1u                 /* (ui.c's) */
#define LINK_PEER_RANDOM 2u

static int fails;
static void check(const char *what, int ok)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        fails++;
}

/* ---- the stack's side, as midi_ble.c binds it */
static int scan_on, scans, connects, cancels, connect_ok = 1, other;
static uint8_t cs = BLE_CS_IDLE, cf = BLE_CF_NONE, conn_addr[6], conn_rand;
static void blk_hw_scan(int on) { scan_on = on; scans++; }
static int blk_hw_connect(const uint8_t addr[6], uint8_t addr_rand)
{
    if (!connect_ok)
        return 0;
    memcpy(conn_addr, addr, 6);
    conn_rand = addr_rand;
    connects++;
    cs = BLE_CS_CONNECTING;
    cf = BLE_CF_NONE;
    return 1;
}
static void blk_hw_cancel(void) { cancels++; cs = BLE_CS_IDLE; }
static uint8_t blk_hw_state(void) { return cs; }
static uint8_t blk_hw_fail(void) { return cf; }
static int blk_hw_other(void) { return other; }
#include "../src/ble_link.h"

static struct ble_scan_tab tab;
static struct blk_run run;
static uint8_t peer[LINK_PEER_BYTES];
static uint32_t now;

/* an advertiser's ADV_IND (flags, the BLE-MIDI service when midi) and SCAN_RSP (its name), heard now */
static void heard(const uint8_t a[6], int midi, const char *name)
{
    uint8_t p[2 + 37];
    uint32_t n = 0, k = strlen(name);
    p[0] = 0x00u | 0x40u;               /* ADV_IND, TxAdd random */
    memcpy(p + 2, a, 6);
    p[8 + n++] = 2, p[8 + n++] = 0x01, p[8 + n++] = 0x06;
    if (midi) {
        p[8 + n++] = 17, p[8 + n++] = 0x07;
        memcpy(p + 8 + n, BLE_UUID_MIDI_SVC, 16);
        n += 16;
    }
    p[1] = (uint8_t)(6u + n);
    ble_scan_add(&tab, p, 2u + p[1], 0, now);
    p[0] = 0x04u | 0x40u;               /* SCAN_RSP */
    p[8] = (uint8_t)(k + 1u), p[9] = 0x09;
    memcpy(p + 10, name, k);
    p[1] = (uint8_t)(6u + 2u + k);
    ble_scan_add(&tab, p, 2u + p[1], 0, now);
}

static int step(int want) { return blk_step(&run, &tab, peer, want, now); }

int main(void)
{
    static const uint8_t KORG[6] = {0x11, 0x22, 0x33, 0x44, 0x55, 0xC1}, FM_A[6] = {0xB2, 0xA1, 3, 4, 5, 0xC6},
                         FM_B[6] = {0xD4, 0xC3, 9, 9, 9, 0xC7}, MAC[6] = {7, 7, 7, 7, 7, 0xC8};
    int r;

    /* off: nothing */
    r = step(0);
    check("FM-1 LINK OFF: no scan, nothing remembered", !r && run.st == BLK_OFF && !scans && !connects && !peer[0]);

    /* on: the search */
    step(1);
    step(1);
    check("ON: searching, the scan on", run.st == BLK_SEARCH && scan_on && run.scanning);
    heard(KORG, 1, "nanoKEY Studio");
    heard(MAC, 0, "Matryoshka F00D");   /* (no BLE-MIDI service: never listed) */
    step(1);
    check("  a BLE-MIDI controller and a name without the service: not picked", run.st == BLK_SEARCH && !connects && scan_on);
    other = 1;
    step(1);
    check("  a Mac's link to this FM-1: the scan waits", run.st == BLK_SEARCH && !scan_on);
    other = 0;
    connect_ok = 0;
    now += 100u;
    heard(FM_A, 1, "Matryoshka A1B2");
    step(1);
    check("  an FM-1 heard while the link layer says not now: scan off, still searching", run.st == BLK_SEARCH && !scan_on && !connects);
    connect_ok = 1;
    r = scans;
    step(1);
    check("  the next pass: the scan on again, the FM-1 picked, connecting to it, the scan off", run.st == BLK_CONNECT && connects == 1
          && !memcmp(conn_addr, FM_A, 6) && conn_rand == 1 && scans == r + 2 && !scan_on);

    /* ready: linked, remembered */
    now += 400u;
    step(1);
    check("  setting up: still connecting, nothing remembered", run.st == BLK_CONNECT && !peer[0]);
    cs = BLE_CS_READY;
    r = step(1);
    check("MIDI both ways: LINKED, the FM-1 remembered (4 bytes: random, its address's three lowest octets)", r == 1 && run.st == BLK_LINKED
          && peer[0] == (LINK_PEER_ON | LINK_PEER_RANDOM) && !memcmp(peer + 1, FM_A, 3) && LINK_PEER_BYTES == 4u);
    check("  remembered once", step(1) == 0 && run.st == BLK_LINKED);

    /* the link lost: rest, then search with an empty table */
    cs = BLE_CS_IDLE;
    cf = BLE_CF_LOST;
    now += 5000u;
    step(1);
    check("the link lost: resting, the scan off, why kept", run.st == BLK_REST && !scan_on && run.fail == BLE_CF_LOST && !cancels);
    now += BLK_REST_MS - 1u;
    step(1);
    check("  1999 ms later: still resting", run.st == BLK_REST && !scan_on);
    now += 1u;
    step(1);
    step(1);
    check("  2 s later: searching again, the table empty", run.st == BLK_SEARCH && scan_on && !ble_scan_list(&tab, (uint8_t[BLE_SCAN_N]){0}));

    /* remembered: only that FM-1 */
    heard(FM_B, 1, "Matryoshka C3D4");
    step(1);
    check("  another FM-1: not the remembered one, not picked", run.st == BLK_SEARCH && connects == 1);
    {
        static const uint8_t LIKE_A[6] = {0xB2, 0xA1, 3, 0x40, 0x50, 0xE6};
        heard(LIKE_A, 0, "Phone");
        step(1);
        check("  a device with the remembered octets, not an FM-1 (no BLE-MIDI service, no name): not picked", run.st == BLK_SEARCH
              && connects == 1);
    }
    heard(FM_A, 1, "Matryoshka A1B2");
    step(1);
    check("  the remembered one: connecting to its whole address", run.st == BLK_CONNECT && connects == 2 && !memcmp(conn_addr, FM_A, 6));

    /* a failure, and 10 s without getting there */
    cs = BLE_CS_IDLE;
    cf = BLE_CF_NEED_PAIR;
    step(1);
    check("it asked for pairing: resting, why kept", run.st == BLK_REST && run.fail == BLE_CF_NEED_PAIR && !scan_on);
    now += BLK_REST_MS;
    step(1);
    heard(FM_A, 1, "Matryoshka A1B2");
    step(1);
    check("  2 s later: searching, the remembered one again", run.st == BLK_CONNECT && connects == 3);
    now += BLK_TRY_MS - 1u;
    step(1);
    check("  9999 ms initiating: still connecting", run.st == BLK_CONNECT && !cancels);
    now += 1u;
    step(1);
    check("  10 s: cancelled, resting (not reached)", run.st == BLK_REST && cancels == 1 && run.fail == BLK_TIMEOUT && cs == BLE_CS_IDLE);

    /* FORGET while linked: the link ends, any FM-1 again */
    now += BLK_REST_MS;
    step(1);
    heard(FM_A, 1, "Matryoshka A1B2");
    step(1);
    cs = BLE_CS_READY;
    step(1);
    check("linked again: nothing new to remember", run.st == BLK_LINKED && peer[0] && !memcmp(peer + 1, FM_A, 3));
    memset(peer, 0, sizeof peer);
    blk_forgot(&run, &tab, now);
    check("FORGET: our link left, searching afresh", run.st == BLK_SEARCH && cancels == 2);
    step(1);
    heard(FM_B, 1, "Matryoshka C3D4");
    step(1);
    cs = BLE_CS_READY;
    r = step(1);
    check("  the first FM-1 heard: linked and remembered", r == 1 && run.st == BLK_LINKED && !memcmp(peer + 1, FM_B, 3));

    /* off while linked */
    step(0);
    check("OFF while linked: our link left, the scan off", run.st == BLK_OFF && cancels == 3 && !scan_on);
    blk_forgot(&run, &tab, now);
    check("  FORGET while off: nothing more", run.st == BLK_OFF && cancels == 3);
    step(1);
    step(1);
    check("ON again: searching for the remembered FM-1", run.st == BLK_SEARCH && scan_on && peer[0]);
    step(0);
    check("OFF while searching: the scan off, no link to leave", run.st == BLK_OFF && !scan_on && cancels == 3);

    printf("%s\n", fails ? "FM-1 LINK: FAILED" : "FM-1 LINK: all passed");
    return fails != 0;
}
