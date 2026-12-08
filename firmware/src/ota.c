/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* M-UPGRADE entry: "step 1 lite".
 *
 * The updater talks SysEx (F0 pack7(00 59 cmd len24 body chk) F7):
 *   cmd 0x11  handshake -> we answer our package identity (FELUCCA_ID)
 *   cmd 0x12  (Matryoshka change, #264) body: offset (2 bytes, a multiple of 64 below 0x4000) -> we answer the offset
 *     and 64 bytes of our head from there: read only, so a host can tell which boot code the FM-1 has before an update
 *   F0 22 24 35 7F F7  upgrade -> ota_session(): pull parts of the package
 *     with cmd 0x30 read requests, check them, stage the package's update
 *     loader at 0xE0000 (outside Felucca's store), ask 0xE0000000 ("success"),
 *     then write the UPDATA_PARM record (flash 0xE4F00 + RAM 0x01C7FD88) and
 *     reset. The SPL runs the loader, which installs the package.
 * Nothing is committed before the host's "success"; a failure after the
 * staging began erases the staging area, and Felucca carries on. A package
 * whose flash.bin is not exactly this board's size (OTA_FL_LEN: another
 * board's package) is refused in step 1, before anything is erased.
 * (Matryoshka change, #183: except a shorter one with M-VAVE's loader whose head equals ours: Official Open's.)
 * (Matryoshka change, #264: "equals" lets the chip key's block differ when both decode to the same key.)
 * (Matryoshka change, D-189: and except a longer one, whole sectors up to the bank at 0x97000, with a Felucca-family
 * loader: a later release's larger app area, which that package's own loader writes.)
 *
 * Portable core: the firmware (felucca.c) and the Mac test (ota_test.c)
 * supply these hooks:
 *   ota_wire_send(p, n)        one complete F0..F7 message to the host
 *   ota_frame_get(&p, &n)      next received SysEx (7-bit bytes between F0/F7), 0 if none
 *   ota_frame_done()           release it
 *   ota_now_ms(), ota_idle()   time; called while waiting (watchdog, USB)
 *   ota_erase(off) ota_prog(off, p, n) ota_fread(off, p, n)   flash, 0 = ok
 *   ota_show(step, code)       progress / result for the screen
 *   ota_commit(parm)           write RAM record + reset (never returns on hardware)
 */
#define OTA_AREA 0x000E0000u                     /* staged loader, 5 x 4 KiB */
#define OTA_AREA_LEN 0x5000u
#define OTA_RES (OTA_AREA + OTA_AREA_LEN - 0x100u)  /* 0xE4F00 = 4K boundary - 256: SPL scan */
#define OTA_FL_LEN 0x93000u                      /* flash.bin = [0, the PRCT end): the head and this board's app area,
                                                  * the size the update loader writes (ldr_core.c LDR_APP_HI) */
/* Matryoshka change (#183): M-VAVE Official Open's flash.bin is shorter (0x6F000 in V12, 0x73000 in V14); a shorter one
 * is whole 4 KiB sectors past the 16 KiB head */
#define OTA_FL_SHORT_OK(n) ((n) < OTA_FL_LEN && (n) > 0x4000u && !((n) & 0xFFFu))
/* Matryoshka change (D-189): a later release's flash.bin may be longer, whole 4 KiB sectors up to the bank (0x97000,
 * slotstore.c), its app area grown over the font area's first run; only with a Felucca-family loader (the package's
 * own, which writes the app area alone and checks the size itself), never M-VAVE's, which writes the whole flash.bin */
#define OTA_FL_MAX 0x97000u
#define OTA_FL_LONG_OK(n) ((n) > OTA_FL_LEN && (n) <= OTA_FL_MAX && !((n) & 0xFFFu))
#define OTA_LDR_HCRC 0xEBAAu                     /* official update loader (usb_hid_ota.bin) */
#define OTA_LDR_DCRC 0x5881u
#define OTA_LDR_LEN 0x4DE1u
#define OTA_FRAME_MAX 640u                       /* 512-B response = 605 wire bytes */

static int ota_wire_send(const uint8_t *p, uint32_t n);
static int ota_frame_get(const uint8_t **p, uint32_t *n);
static void ota_frame_done(void);
static uint32_t ota_now_ms(void);
static void ota_idle(void);
static int ota_erase(uint32_t off);
static int ota_prog(uint32_t off, const void *p, uint32_t n);
static int ota_fread(uint32_t off, void *p, uint32_t n);
static void ota_show(uint32_t step, int32_t code);
static void ota_commit(const uint8_t *parm);

static uint32_t ota_rd16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t ota_rd24(const uint8_t *p) { return ota_rd16(p) | (uint32_t)p[2] << 16; }
static uint32_t ota_rd32(const uint8_t *p) { return ota_rd24(p) | (uint32_t)p[3] << 24; }
static void ota_wr16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void ota_wr32(uint8_t *p, uint32_t v) { ota_wr16(p, v); ota_wr16(p + 2, v >> 16); }

static uint32_t ota_crc16(const uint8_t *p, uint32_t n, uint32_t c)   /* poly 0x1021, init 0 */
{
    uint32_t i;
    while (n--) {
        c ^= (uint32_t)*p++ << 8;
        for (i = 0; i < 8u; i++)
            c = c & 0x8000u ? (c << 1) ^ 0x1021u : c << 1;
        c &= 0xFFFFu;
    }
    return c;
}

static void ota_jl_enc(uint8_t *p, uint32_t n)   /* UFW header cipher, key 0xFFFF */
{
    uint32_t k = 0xFFFFu;
    while (n--) {
        *p++ ^= (uint8_t)k;
        k = ((k << 1) ^ (k & 0x8000u ? 0x1021u : 0u)) & 0xFFFFu;
    }
}

/* 8-to-7, LSB first */
static uint32_t ota_pack7(const uint8_t *in, uint32_t n, uint8_t *out)
{
    uint32_t acc = 0, nb = 0, o = 0;
    while (n--) {
        acc |= (uint32_t)*in++ << nb;
        nb += 8u;
        while (nb >= 7u) {
            out[o++] = (uint8_t)(acc & 0x7Fu);
            acc >>= 7;
            nb -= 7u;
        }
    }
    if (nb)
        out[o++] = (uint8_t)(acc & 0x7Fu);
    return o;
}

static uint32_t ota_unpack7(const uint8_t *in, uint32_t n, uint8_t *out, uint32_t max)
{
    uint32_t acc = 0, nb = 0, o = 0;
    while (n--) {
        acc |= (uint32_t)(*in++ & 0x7Fu) << nb;
        nb += 7u;
        if (nb >= 8u) {
            if (o < max)
                out[o] = (uint8_t)acc;
            o++;
            acc >>= 8;
            nb -= 8u;
        }
    }
    return o;
}

static uint8_t ota_msg[8 + 66], ota_wire[2 + 84];   /* Matryoshka (#264): 66-byte bodies (was 32) */
static uint8_t ota_dec[OTA_FRAME_MAX] __attribute__((section(".pool"), aligned(4)));   /* decoded host message (a session's;
                                                 * the #594 spike lends it to Bluetooth's link layer outside one, D-1375) */

static int ota_send_msg(uint32_t cmd, const uint8_t *body, uint32_t n)   /* n <= 66 */
{
    uint32_t i, s = 0, w;
    ota_msg[0] = 0;
    ota_msg[1] = 0x59;
    ota_msg[2] = (uint8_t)cmd;
    ota_msg[3] = (uint8_t)n;
    ota_msg[4] = 0;
    ota_msg[5] = 0;
    for (i = 0; i < n; i++) {
        ota_msg[6 + i] = body[i];
        s += body[i];
    }
    ota_msg[6 + n] = (uint8_t)~s;
    ota_wire[0] = 0xF0;
    w = 1u + ota_pack7(ota_msg, 7u + n, ota_wire + 1);
    ota_wire[w++] = 0xF7;
    return ota_wire_send(ota_wire, w);
}

static void ota_reply_identity(void)
{
    static const char ID[] = FELUCCA_ID;         /* == the package marker string */
    _Static_assert(sizeof FELUCCA_ID <= 28u, "the identity fits the handshake's 27 bytes (build.py check_identity)");
    uint8_t id[27];
    uint32_t i;
    for (i = 0; i < sizeof id; i++)
        id[i] = i < sizeof ID - 1u ? (uint8_t)ID[i] : 0;
    ota_send_msg(0x11, id, sizeof id);
}

/* decode the pending frame into dec (max bytes); returns its decoded length (0 = not ours) */
static uint32_t ota_take(uint8_t *dec, uint32_t max)
{
    const uint8_t *p;
    uint32_t n, d, s = 0, i;
    if (!ota_frame_get(&p, &n))
        return 0;
    d = ota_unpack7(p, n, dec, max);
    ota_frame_done();
    if (d < 7u || d > max || dec[0] != 0 || dec[1] != 0x59 || ota_rd24(dec + 3) + 7u != d)
        return 0;
    for (i = 6; i + 1u < d; i++)
        s += dec[i];
    if ((uint8_t)~s != dec[d - 1u])
        return 0;
    return d;
}

/* Matryoshka change (#264): 64 bytes of the head (flash 0x0000-0x3FFF) for a host; nothing else is readable */
static void ota_reply_head(const uint8_t *dec)
{
    uint8_t r[66];
    uint32_t off = ota_rd16(dec + 6);
    if ((off & 63u) || off >= 0x4000u || ota_fread(off, r + 2, 64))
        return;
    ota_wr16(r, off);
    ota_send_msg(0x12, r, sizeof r);
}

/* main loop, outside a session: answer handshakes (and head reads). They decode into the stack, not ota_dec, which
 * Bluetooth holds outside a session (#594 spike, D-1375); anything longer than a head read is not one of them. */
static void ota_service(void)
{
    uint8_t dec[16];
    uint32_t d = ota_take(dec, sizeof dec);
    if (d == 7u && dec[2] == 0x11)
        ota_reply_identity();
    if (d == 9u && dec[2] == 0x12)
        ota_reply_head(dec);
}

/* one read request (3 tries x 5 s); data -> dst */
static uint32_t ota_deadline;                    /* 0 = none; else ota_now_ms() limit of the session */

static int ota_read(uint32_t addr, uint8_t *dst, uint32_t len)
{
    uint8_t q[8];
    uint32_t tries, t, d, i;
    if (ota_deadline && (int32_t)(ota_now_ms() - ota_deadline) > 0)
        return -1;                                  /* the whole session took too long: give up */
    q[0] = 0;
    ota_wr32(q + 1, addr);
    q[5] = (uint8_t)len;
    q[6] = (uint8_t)(len >> 8);
    q[7] = 0;
    for (tries = 0; tries < 3u; tries++) {
        if (ota_send_msg(0x30, q, 8))
            return -1;
        for (t = ota_now_ms(); ota_now_ms() - t < 5000u;) {
            ota_idle();
            d = ota_take(ota_dec, sizeof ota_dec);
            if (!d)
                continue;
            if (d == 7u && ota_dec[2] == 0x11) {
                ota_reply_identity();
                continue;
            }
            if (d == len + 15u && ota_dec[2] == 0x30 && ota_rd24(ota_dec + 3) == len + 8u &&
                ota_rd32(ota_dec + 7) == addr && ota_rd24(ota_dec + 11) == len) {
                for (i = 0; i < len; i++)
                    dst[i] = ota_dec[14 + i];
                return 0;
            }
        }
    }
    return -1;
}

static int ota_memeq(const uint8_t *a, const uint8_t *b, uint32_t n)
{
    while (n--)
        if (*a++ != *b++)
            return 0;
    return 1;
}

/* JLFS head "LOADER.BIN" in front of the staged loader (vm_update_defrag), written last */
static int ota_stage_head(uint32_t len)
{
    static const char NAME[16] = "LOADER.BIN";
    uint8_t h[32];
    uint32_t i;
    for (i = 0; i < 32u; i++)
        h[i] = 0;
    ota_wr16(h + 2, 0xFFFFu);
    ota_wr32(h + 4, OTA_AREA);
    ota_wr32(h + 8, len + 32u);
    h[12] = 0x41u;
    h[13] = 0xFFu;
    ota_wr16(h + 14, 0xFFFFu);
    for (i = 0; i < 16u; i++)
        h[16 + i] = (uint8_t)NAME[i];
    ota_wr16(h, ota_crc16(h + 2, 30, 0));
    return ota_prog(OTA_AREA, h, 32);
}

/* UFW header + entry list (hdr: 1 KiB) from the host -> offset / length of
 * flash.bin (entry type 0) and ota.bin (type 100), 0 if absent; -1 read, -2 CRC */
static int ota_ufw(uint8_t *hdr, uint32_t *fl_off, uint32_t *fl_len, uint32_t *ota_off, uint32_t *ota_len)
{
    uint32_t i, nent;
    *fl_off = *fl_len = *ota_off = *ota_len = 0;
    if (ota_read(0, hdr, 512) || ota_read(512, hdr + 512, 512))
        return -1;
    ota_jl_enc(hdr, 0x40);
    nent = ota_rd16(hdr + 8);
    if (ota_crc16(hdr + 2, 0x3E, 0) != ota_rd16(hdr) || nent == 0 || nent > 11u ||
        ota_crc16(hdr + 0x40, nent * 0x50u, 0) != ota_rd16(hdr + 2))
        return -2;
    for (i = 0; i < nent; i++) {
        uint8_t *e = hdr + 0x40 + i * 0x50u;
        ota_jl_enc(e, 0x50);
        if (ota_rd16(e) == 0) {                             /* flash.bin */
            *fl_off = ota_rd32(e + 8);
            *fl_len = ota_rd32(e + 12);
        }
        if (ota_rd16(e) == 100) {                           /* ota.bin */
            *ota_off = ota_rd32(e + 8);
            *ota_len = ota_rd32(e + 12);
        }
    }
    return 0;
}

/* Matryoshka change (#264): where our head keeps the chip key: the isd_config.ini entry, whose first 4 bytes are its two
 * CRCs (*ent), and its key block, 32 bytes + CRC16 (*blk). A JieLi tool can write that block again with other bytes for
 * the same key (seen on an FM-1, #264). 0 = found */
static int ota_key_area(uint32_t *ent, uint32_t *blk)
{
    uint8_t e[32];
    uint32_t off;
    for (off = 32; off < 0x400u; off += 32u) {
        if (ota_fread(off, e, 32))
            return -1;
        ota_jl_enc(e, 32);
        if (ota_crc16(e + 2, 30, 0) != ota_rd16(e))
            return -1;
        if (ota_memeq(e + 16, (const uint8_t *)"isd_config.ini", 15)) {
            *ent = off;
            *blk = ota_rd32(e + 4);
            return *blk >= 0x400u && *blk + 34u <= 0x4000u ? 0 : -1;
        }
        if (ota_rd16(e + 14))
            return -1;                                      /* last entry */
    }
    return -1;
}

/* the chip key a key block decodes to (as the loader's ldr_core.c ldr_chip_key); 0 = its CRC holds */
static int ota_key_of(const uint8_t *blob, uint32_t *key)
{
    uint32_t i, sum = 0, k = 0;
    if (ota_crc16(blob, 32, 0) != ota_rd16(blob + 32))
        return -1;
    for (i = 0; i < 16u; i++)
        sum += blob[i];
    sum &= 0xFFu;
    sum = sum >= 0xE0u ? 0xAAu : sum <= 0x10u ? 0x55u : sum;
    for (i = 0; i < 16u; i++)
        if ((uint32_t)(blob[16 + i] ^ blob[15 - i]) < sum)
            k |= 1u << i;
    *key = k;
    return 0;
}

/* ota_stage's buffers, 2 KiB in the pool: idle outside an update session, so the app's MIDI clock-in log (clock_in.h,
 * modular.c CIN_LOG_RING, #870) shares them; an update session empties that log */
static union {
    struct {
        uint8_t hdr[0x400], b[512], mine[512];
    } st;
    uint32_t words[512];
} ota_buf __attribute__((section(".pool")));
/* ota_stage's failures from step 4's first erase on (-8 .. -13; the steps before: -1 .. -7 and -15, nothing written) */
#define OTA_STAGED_RC(rc) ((rc) <= -8 && (rc) >= -13)
static int ota_stage(void)                       /* steps 1..6; 0 = host said success */
{
    uint8_t *hdr = ota_buf.st.hdr, *b = ota_buf.st.b, *mine = ota_buf.st.mine;
    uint32_t i, n, ota_off, ota_len, fl_off, fl_len, c, len, own, official;
    int rc;
    /* 1. UFW header + entry list */
    ota_show(1, 0);
    if ((rc = ota_ufw(hdr, &fl_off, &fl_len, &ota_off, &ota_len)) != 0)
        return rc;
    if (!fl_off || !ota_off)
        return -3;
    /* Matryoshka change (#183): a shorter flash.bin (M-VAVE Official Open's) is let through to step 2, which takes
     * it only with the official loader and only when the whole head equals ours; (D-189) a longer one only with a
     * Felucca-family loader; any other size: as Felucca */
    if (fl_len != OTA_FL_LEN && !OTA_FL_SHORT_OK(fl_len) && !OTA_FL_LONG_OK(fl_len))
        return -15;                                         /* another board's package: nothing staged, nothing erased */
    /* 2. which loader: the official one (known CRCs; it rewrites the whole flash.bin
     *    including the head) or Felucca's own (app area only, checks the chip key) */
    if (ota_read(ota_off, b, 512))
        return -6;
    len = ota_rd32(b + 8);
    if (ota_crc16(b + 2, 30, 0) != ota_rd16(b) || ota_rd32(b + 4) != 0x20u || b[12] != 0x41u ||
        ota_len != len + 0x20u || len > OTA_AREA_LEN - 0x200u || ota_crc16(b + 0x22, 30, 0) != ota_rd16(b + 0x20) ||
        ota_rd32(b + 0x20 + 8) != 0x01C0A800u)
        return -7;
    official = ota_rd16(b) == OTA_LDR_HCRC && ota_rd16(b + 2) == OTA_LDR_DCRC && len == OTA_LDR_LEN;
    for (i = 0x48, own = 0; i + 16u <= 0x48u + 64u && !own; i++)    /* first LZ4 literals: crt0_ldr.S */
        own = ota_memeq(b + i, (const uint8_t *)"FELUCCA-LOADER-1", 16) && ota_rd32(b + 0x20 + 4) <= 0x14000u;
    if (!official && !own)
        return -7;
    if (OTA_FL_SHORT_OK(fl_len) && !official)
        return -15;                                         /* Matryoshka (#183): a shorter one only with M-VAVE's loader */
    if (OTA_FL_LONG_OK(fl_len) && !own)
        return -15;                                         /* Matryoshka (D-189): a longer one only with our loader */
    if (official) {                    /* the official loader writes the head: it must equal ours */
        /* Matryoshka change (#264): apart from the chip key's block and its entry's CRCs, when both blocks hold the
         * same key: the head the loader writes then starts this chip the same way */
        uint8_t pk[34], dk[34];
        uint32_t ent = 0, blk = 0, keyed = !ota_key_area(&ent, &blk), moved = 0, j, a, kp, kd;
        ota_show(2, 0);
        for (i = 0; i < 0x4000u; i += 512u) {
            if (ota_read(fl_off + i, b, 512) || ota_fread(i, mine, 512))
                return -4;
            for (j = 0; j < 512u; j++) {
                a = i + j;
                if (keyed && a >= blk && a < blk + 34u) {
                    pk[a - blk] = b[j];
                    dk[a - blk] = mine[j];
                    moved |= b[j] != mine[j];
                } else if (keyed && a >= ent && a < ent + 4u) {
                    moved |= b[j] != mine[j];
                } else if (b[j] != mine[j]) {
                    return -5;
                }
            }
        }
        if (moved && (ota_key_of(pk, &kp) || ota_key_of(dk, &kd) || kp != kd))
            return -5;
    }
    /* 4. stage the package's loader: erase, body, verify, head last */
    ota_show(3, 0);
    if (ota_read(ota_off, b, 512))
        return -6;
    c = ota_rd16(b + 2);                                    /* outer dcrc of the body */
    for (i = 0; i < OTA_AREA_LEN; i += 0x1000u)
        if (ota_erase(OTA_AREA + i))
            return -8;
    {
        uint32_t crc = 0;
        for (i = 0; i < len; i += n) {
            n = len - i > 512u ? 512u : len - i;
            if (ota_read(ota_off + 0x20u + i, b, n))
                return -9;
            crc = ota_crc16(b, n, crc);
            if (ota_prog(OTA_AREA + 32u + i, b, n))
                return -10;
        }
        if (crc != c)
            return -11;
        for (i = 0, crc = 0; i < len; i += n) {             /* read back from flash */
            n = len - i > 512u ? 512u : len - i;
            if (ota_fread(OTA_AREA + 32u + i, b, n))
                return -11;
            crc = ota_crc16(b, n, crc);
        }
        if (crc != c)
            return -11;
    }
    if (ota_stage_head(len))
        return -12;
    /* 6. the host confirms: nothing is committed without it */
    ota_show(4, 0);
    for (i = 0; i < 4u; i++)
        if (!ota_read(0xE0000000u, b, 8) && ota_memeq(b, (const uint8_t *)"success", 8))
            return 0;
    return -13;
}

static void ota_unstage(void)
{
    uint32_t i;
    for (i = 0; i < OTA_AREA_LEN; i += 0x1000u)
        ota_erase(OTA_AREA + i);
}

/* returns only when nothing was committed (refused, failed, or dry run) */
static int ota_session(void)
{
    static uint8_t parm[112];
    uint8_t back[112];
    uint32_t i;
    int rc;
    ota_deadline = ota_now_ms() + 120000u;          /* step 1 normally takes ~5 s; a stalled host gives up after 2 min */
    rc = ota_stage();
    if (rc) {
        if (OTA_STAGED_RC(rc))                          /* (refused before staging: nothing to erase) */
            ota_unstage();
        ota_show(9, rc);
        return rc;
    }
    /* 5./7. UPDATA_PARM (update_mode_api_v2 layout), flash copy first */
    for (i = 0; i < sizeof parm; i++)
        parm[i] = 0;
    ota_wr16(parm + 2, 0x5A0Du);
    ota_wr16(parm + 4, 0x5A01u);
    ota_wr16(parm + 6, 0x5441u);
    for (i = 0; i < 12u; i++)
        parm[8 + i] = (uint8_t)"ota-FM-1_015"[i];    /* the loader's own USB identity */
    ota_wr32(parm + 72, OTA_AREA);
    ota_wr16(parm, ota_crc16(parm + 2, 78, 0));
#if FELUCCA_OTA_DRYRUN
    ota_unstage();
    ota_show(9, 1);                                 /* 1 = dry run complete */
    return 1;
#endif
#ifndef FELUCCA_OTA_RAMONLY
#define FELUCCA_OTA_RAMONLY 0                       /* 1: RAM record only, no power-loss resume (a power
                                                     * cycle leaves a broken loader behind) */
#endif
    if (!FELUCCA_OTA_RAMONLY && (ota_prog(OTA_RES, parm, sizeof parm) || ota_fread(OTA_RES, back, sizeof back) ||
        !ota_memeq(back, parm, sizeof parm))) {
        ota_unstage();
        ota_show(9, -14);
        return -14;
    }
    ota_show(5, 0);
    ota_commit(parm);
    return 0;
}

/* boot: a staging area left over (we are running, so the update finished or
 * never started): erase it so the SPL does not re-enter the loader */
static int ota_boot_cleanup(void)
{
    uint8_t a[4], r[8];
    uint32_t i, used = 0;
    if (ota_fread(OTA_AREA, a, 4) || ota_fread(OTA_RES, r, 8))
        return -1;
    for (i = 0; i < 4u; i++)
        used |= a[i] != 0xFFu;
    for (i = 0; i < 8u; i++)
        used |= r[i] != 0xFFu;
    if (used)
        ota_unstage();
    return (int)used;
}
