/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* FM-1 LINK's ATT client on the host (#1814, firmware/src/ble/ble_gattc.c as the firmware builds it, BLE_CENTRAL 3: no
 * pairing): against a stand-in server it finds the BLE-MIDI characteristic and subscribes. A server holding two BLE-MIDI
 * services, the first refusing the subscription without security (a Mac's own, before the one an app added), is
 * subscribed on the second; a server whose only BLE-MIDI service asks for security leaves the link as needing pairing.
 *   tools/ble_test.sh */
#include <stdio.h>
#include <string.h>

#define BLE_API static
#define BLE_CENTRAL 3
#define BLE_DIAG 0
#define BLE_ATT_MTU_MAX 122u
#include "../src/ble/ble.h"
#include "../src/ble/ble_host.h"
#include "../src/ble/ble_ll.h"
#include "../src/ble/ble_util.h"

static int fails;
static void check(const char *what, int ok)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        fails++;
}

/* ---- the stack around the client */
static uint8_t sent[32], sent_n, have;
static int ready, failed, auth_code = -1;
BLE_API int ble_ll_send(uint16_t cid, const uint8_t *p, uint16_t n)
{
    (void)cid;
    memcpy(sent, p, n);
    sent_n = (uint8_t)n;
    have = 1;
    return 1;
}
BLE_API uint32_t ble_hw_time_us(void) { return 0; }
BLE_API void ble_att_set_mtu(uint16_t m) { (void)m; }
BLE_API uint16_t ble_att_mtu(void) { return 23; }
BLE_API void ble_att_midi_packet(const uint8_t *p, uint16_t n) { (void)p, (void)n; }
static void ble_central_gattc_ready(void) { ready = 1; }
static void ble_central_gattc_fail(uint8_t why, uint8_t code) { (void)why, (void)code; failed = 1; }
static int ble_central_gattc_auth(uint8_t code) { auth_code = code; failed = 1; return 0; }
#include "../src/ble/ble_gattc.c"

/* ---- the stand-in server: BLE-MIDI services at the given starts, each 6 handles: the service, the MIDI I/O
 * declaration, its value, its CCCD; secure: its CCCD refuses a write with Insufficient Authentication */
static const uint8_t UUID_IO[16] = {0xF3, 0x6B, 0x10, 0x9D, 0x66, 0xF2, 0xA9, 0xA1,
                                    0x12, 0x41, 0x68, 0x38, 0xDB, 0xE5, 0x72, 0x77};
static struct { uint16_t s; int secure; } svc[2];
static int nsvc;

static uint16_t answer(uint8_t *r)
{
    uint16_t s = ble_rd16(sent + 1), e = ble_rd16(sent + 3), n = 0;
    int i;
    switch (sent[0]) {
    case 0x02:
        r[0] = 0x03, ble_wr16(r + 1, 23);
        return 3;
    case 0x06:                                  /* Find By Type Value */
        r[n++] = 0x07;
        for (i = 0; i < nsvc; i++)
            if (svc[i].s >= s) {
                ble_wr16(r + n, svc[i].s), ble_wr16(r + n + 2, (uint16_t)(svc[i].s + 5u));
                n = (uint16_t)(n + 4u);
            }
        if (n > 1u)
            return n;
        break;
    case 0x08:                                  /* Read By Type 0x2803 */
        for (i = 0; i < nsvc; i++)
            if (svc[i].s + 1u >= s && svc[i].s + 1u <= e) {
                r[0] = 0x09, r[1] = 21;
                ble_wr16(r + 2, (uint16_t)(svc[i].s + 1u));
                r[4] = 0x16;
                ble_wr16(r + 5, (uint16_t)(svc[i].s + 2u));
                memcpy(r + 7, UUID_IO, 16);
                return 23;
            }
        break;
    case 0x04:                                  /* Find Information */
        for (i = 0; i < nsvc; i++)
            if (svc[i].s + 3u >= s && svc[i].s + 3u <= e) {
                r[0] = 0x05, r[1] = 1;
                ble_wr16(r + 2, (uint16_t)(svc[i].s + 3u));
                ble_wr16(r + 4, 0x2902);
                return 6;
            }
        break;
    case 0x12:                                  /* Write Request */
        for (i = 0; i < nsvc; i++)
            if (svc[i].s + 3u == s && svc[i].secure) {
                r[0] = 0x01, r[1] = 0x12, ble_wr16(r + 2, s), r[4] = 0x05;
                return 5;
            }
        r[0] = 0x13;
        return 1;
    }
    r[0] = 0x01, r[1] = sent[0], ble_wr16(r + 2, s), r[4] = 0x0A;   /* Attribute Not Found */
    return 5;
}

static void run(void)
{
    uint8_t r[32];
    int k;
    ready = failed = 0, auth_code = -1;
    ble_gattc_start();
    for (k = 0; k < 40 && have && !ready && !failed; k++) {
        have = 0;
        ble_gattc_rx(r, answer(r));
    }
}

int main(void)
{
    nsvc = 1, svc[0].s = 0x10, svc[0].secure = 0;
    run();
    check("one open BLE-MIDI service: subscribed on it", ready && ble_gattc_midi() == 0x12);

    nsvc = 2, svc[0].s = 0x10, svc[0].secure = 1, svc[1].s = 0x20, svc[1].secure = 0;
    run();
    check("a secure BLE-MIDI service, then an open one: the first passed over, subscribed on the second",
          ready && !failed && ble_gattc_midi() == 0x22 && bgc_end.passed == 1u && auth_code < 0);

    nsvc = 1, svc[0].s = 0x10, svc[0].secure = 1;
    run();
    check("only a secure BLE-MIDI service: the link left as needing pairing (Insufficient Authentication)",
          !ready && failed && auth_code == 0x05 && bgc_end.passed == 1u);

    printf("%s\n", fails ? "ATT client: FAILED" : "ATT client: all passed");
    return fails != 0;
}
