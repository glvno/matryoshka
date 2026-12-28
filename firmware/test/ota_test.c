// SPDX-License-Identifier: GPL-3.0-only
/* Host test of the update check in ota.c (ota_stage, steps 1-2): the device side of an update session run against the
 * real packages, with a simulated flash and a simulated host answering its read requests. Covers the size check and
 * the head check, including Matryoshka's change for M-VAVE Official Open (#183): a shorter flash.bin passes only with
 * M-VAVE's loader and a head equal to the device's; the head is never replaced by another. Also the head read (cmd 0x12,
 * #264) that tells a host which head the device has, and a head whose chip-key block holds the same key in other bytes
 * (#264).
 *   tools/ota_test.sh */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FELUCCA_ID "FM-1_7010800"

static uint8_t flash[0x100000];
static uint8_t *img;                     /* the logical image the host serves */
static uint32_t img_len;
static uint8_t pend[700];                /* the reply waiting for ota_frame_get (7-bit bytes between F0 and F7) */
static uint32_t pend_n, now, committed;
static uint32_t erases, finish;
static uint32_t addrs[64], naddr;
static uint8_t head_reply[80];           /* the last cmd 0x12 answer (decoded), head_n its length */
static uint32_t head_n;

static int ota_wire_send(const uint8_t *p, uint32_t n);
static int ota_frame_get(const uint8_t **p, uint32_t *n) { if (!pend_n) return 0; *p = pend; *n = pend_n; return 1; }
static void ota_frame_done(void) { pend_n = 0; }
static uint32_t ota_now_ms(void) { return now++; }
static void ota_idle(void) {}
static int ota_erase(uint32_t off) { erases++; memset(flash + off, 0xFF, 0x1000); return 0; }
static int ota_prog(uint32_t off, const void *p, uint32_t n)
{
    const uint8_t *s = p;
    for (uint32_t i = 0; i < n; i++)
        flash[off + i] &= s[i];
    return 0;
}
static int ota_fread(uint32_t off, void *p, uint32_t n) { memcpy(p, flash + off, n); return 0; }
static void ota_show(uint32_t step, int32_t code) { (void)step; (void)code; }
static void ota_commit(const uint8_t *parm) { (void)parm; committed = 1; }

#ifdef __APPLE__
#define section(s) used                   /* Mach-O takes no ".pool" section: the buffers are plain statics here */
#endif
#include "../src/ota.c"
#ifdef __APPLE__
#undef section
#endif

/* the host: answers a read request (cmd 0x30) from the image, the check step's finish address with "success" */
static int ota_wire_send(const uint8_t *p, uint32_t n)
{
    uint8_t m[96], r[540];
    uint32_t d = ota_unpack7(p + 1, n - 2u, m, sizeof m), addr, len, i, s = 0;
    if (d <= sizeof head_reply && d >= 7u && m[2] == 0x12) {
        memcpy(head_reply, m, d);
        head_n = d;
        return 0;
    }
    if (d < 15u || m[2] != 0x30)
        return 0;
    addr = ota_rd32(m + 7);
    if (addr == 0xF0000000u)
        finish++;
    len = ota_rd16(m + 11);
    if (naddr < 64u)
        addrs[naddr++] = addr;
    r[0] = 0, r[1] = 0x59, r[2] = 0x30;
    r[3] = (uint8_t)(len + 8u), r[4] = (uint8_t)((len + 8u) >> 8), r[5] = 0, r[6] = 0;
    ota_wr32(r + 7, addr);
    r[11] = (uint8_t)len, r[12] = (uint8_t)(len >> 8), r[13] = 0;
    for (i = 0; i < len; i++)
        r[14 + i] = addr == 0xE0000000u ? (uint8_t)"success"[i < 7u ? i : 7u]   /* "success" and its NUL */
                  : addr + i < img_len ? img[addr + i] : 0xFFu;
    for (i = 6; i < 14u + len; i++)
        s += r[i];
    r[14 + len] = (uint8_t)~s;
    pend_n = ota_pack7(r, 15u + len, pend);
    return 0;
}

static uint8_t *load(const char *path, uint32_t *n)           /* a .fwsc -> its logical image (marker bytes out) */
{
    FILE *f = fopen(path, "rb");
    uint8_t *raw, *out;
    long sz;
    uint32_t i, o = 0;
    if (!f) { perror(path); exit(2); }
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    raw = malloc((size_t)sz);
    if (fread(raw, 1, (size_t)sz, f) != (size_t)sz) { perror(path); exit(2); }
    fclose(f);
    out = malloc((size_t)sz);
    for (i = 0; i < (uint32_t)sz; i++)
        if (!(i < 20u * 0x30u && i % 0x30u == 0x2Fu))
            out[o++] = raw[i];
    free(raw);
    *n = o;
    return out;
}

/* a copy whose flash.bin entry claims another length (the header and entry list re-sealed as M-VAVE's packer does) */
static uint8_t *with_flash_len(const uint8_t *src, uint32_t n, uint32_t fl_len)
{
    uint8_t *c = malloc(n), h[0x40];
    uint32_t nent, i;
    memcpy(c, src, n);
    memcpy(h, c, 0x40);
    ota_jl_enc(h, 0x40);
    nent = ota_rd16(h + 8);
    for (i = 0; i < nent; i++) {
        uint8_t *e = c + 0x40 + i * 0x50u;
        ota_jl_enc(e, 0x50);
        if (ota_rd16(e) == 0)
            ota_wr32(e + 12, fl_len);
        ota_jl_enc(e, 0x50);
    }
    ota_wr16(h + 2, ota_crc16(c + 0x40, nent * 0x50u, 0));
    ota_wr16(h, ota_crc16(h + 2, 0x3E, 0));
    ota_jl_enc(h, 0x40);
    memcpy(c, h, 0x40);
    return c;
}

static uint32_t fl_off_of(const uint8_t *im)              /* where flash.bin sits in the image */
{
    uint8_t hdr[0x400];
    uint32_t nent, i, fo = 0;
    memcpy(hdr, im, sizeof hdr);
    ota_jl_enc(hdr, 0x40);
    nent = ota_rd16(hdr + 8);
    for (i = 0; i < nent; i++) {
        uint8_t *e = hdr + 0x40 + i * 0x50u;
        ota_jl_enc(e, 0x50);
        if (ota_rd16(e) == 0)
            fo = ota_rd32(e + 8);
    }
    return fo;
}

static int fails;

/* a stand-in for Official Open's head (M-VAVE's bytes are not in the repository): any other 16 KB */
static void open_like_head(uint8_t *h)
{
    uint32_t y;
    for (y = 0; y < 0x4000u; y++)
        h[y] = (uint8_t)(y * 7u + 3u);
}

/* `h` with its chip-key block written again (as a JieLi tool did on an FM-1, #264): other bytes for `key`, the block's CRC
 * and its isd_config.ini entry's two CRCs made to hold; bad_crc leaves the block's CRC wrong */
static void rekey(uint8_t *h, uint32_t key, int bad_crc)
{
    uint8_t e[32];
    uint32_t off, blk, size, i;
    for (off = 32; off < 0x400u; off += 32u) {
        memcpy(e, h + off, 32);
        ota_jl_enc(e, 32);
        if (ota_memeq(e + 16, (const uint8_t *)"isd_config.ini", 15))
            break;
    }
    blk = ota_rd32(e + 4), size = ota_rd32(e + 8);
    for (i = 0; i < 16u; i++)
        h[blk + i] = 0x20;                                  /* sum 0x00 -> threshold 0x55 */
    for (i = 0; i < 16u; i++)
        h[blk + 16 + i] = h[blk + 15 - i] ^ (key >> i & 1u ? 0x01u : 0xF0u);
    ota_wr16(h + blk + 32, ota_crc16(h + blk, 32, 0) ^ (bad_crc ? 1u : 0u));
    ota_wr16(e + 2, ota_crc16(h + blk, size, 0));
    ota_wr16(e, ota_crc16(e + 2, 30, 0));
    ota_jl_enc(e, 32);
    memcpy(h + off, e, 32);
}

/* one update session: the device holds `head` (0x0000-0x3FFF) */
static void run(const char *what, uint8_t *im, uint32_t n, const uint8_t *head, int want)
{
    int rc, staged;
    memset(flash, 0xFF, sizeof flash);
    memcpy(flash, head, 0x4000);
    img = im, img_len = n, naddr = 0, committed = 0, pend_n = 0, now = 0;
    erases = 0;
    rc = ota_session();
    staged = flash[OTA_AREA] != 0xFFu || flash[OTA_RES] != 0xFFu;
    if (rc != want || (want == 0) != (committed && staged) || (want && (staged || erases || committed))) {
        printf("FAIL %s: rc %d (want %d), committed %u, staging area %s\n", what, rc, want, committed, staged ? "written" : "empty");
        fails++;
        return;
    }
    if (want == -5 && !(naddr >= 4u && addrs[0] == 0 && addrs[1] == 512u && addrs[naddr - 1] < addrs[2])) {
        printf("FAIL %s: -5, but the reads are not the pattern the installers recognise\n", what);
        fails++;
        return;
    }
    printf("ok   %s: %s\n", what, rc ? (rc == -5 ? "refused (-5), nothing erased" : "refused (-15), nothing erased") : "staged and committed");
}

/* Step 2 runs the actual portable loader over the same wire and simulated NOR. */
static uint32_t cut, writes;
static int ldr_fread(uint32_t off, void *p, uint32_t n) { return ota_fread(off, p, n); }
static int ldr_erase(uint32_t off)
{
    if (off < 0x4000u || off >= 0x97000u || (off & 0xFFFu))
        abort();
    return ota_erase(off);
}
static int ldr_prog(uint32_t off, const void *p, uint32_t n)
{
    if (!((off == OTA_RES || off == 0xE8F00u) && n == 2) &&
        (off < 0x4000u || off >= 0x97000u || (off & 255u) || n != 256))
        abort();
    writes++;
    if (off == cut) {
        ota_prog(off, p, n / 2);
        return -1;
    }
    return ota_prog(off, p, n);
}
static void ldr_record_clear(void) { committed = 0; }
static void ldr_progress(uint32_t done, uint32_t total) { (void)done; (void)total; }
#include "../loader/ldr_core.c"

static void check(const char *what, int ok)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    fails += !ok;
}

/* Exercise both package generations even after the bundled .fwsc is replaced. Keep the
 * original app bytes, move flash.bin after the package and pad its new tail. The marker
 * fixtures test staging only; step 2 runs ldr_core.c, never the fixture's loader bytes. */
static uint8_t *fixture(const uint8_t *src, uint32_t n, uint32_t len)
{
    uint8_t *m = malloc(n + len);
    memcpy(m, src, n);
    ota_jl_enc(m, 0x40);
    uint32_t count = ota_rd16(m + 8);
    for (uint32_t i = 0; i < count; i++) {
        uint8_t *e = m + 0x40 + 0x50 * i;
        ota_jl_enc(e, 0x50);
        uint8_t *data = m + ota_rd32(e + 8);
        if (!ota_rd16(e)) {
            memset(m + n, 0xA5, len);
            memcpy(m + n, data, OTA_FL_LEN);
            ota_wr32(e + 8, n);
            ota_wr32(e + 12, len);
            ota_wr16(e + 4, ota_crc16(m + n, len, 0));
        } else if (ota_rd16(e) == 100) {
            uint32_t j;
            for (j = 0x48; j < 0x88 && memcmp(data + j, "FELUCCA-LOADER-1", 16); j++) ;
            if (j == 0x88)
                abort();
            memcpy(data + j + 16, len == OTA_FL_MAX ? ":97000" : "legacy", 6);
            ota_wr16(data + 2, ota_crc16(data + 32, ota_rd32(data + 8), 0));
            ota_wr16(data, ota_crc16(data + 2, 30, 0));
            ota_wr16(e + 4, ota_crc16(data, ota_rd32(e + 12), 0));
        }
        ota_jl_enc(e, 0x50);
    }
    ota_wr16(m + 2, ota_crc16(m + 0x40, count * 0x50, 0));
    ota_wr16(m, ota_crc16(m + 2, 0x3E, 0));
    ota_jl_enc(m, 0x40);
    return m;
}

static void loader_test(uint8_t *m, uint32_t n, const uint8_t *head)
{
    static uint8_t expected[sizeof flash];
    uint32_t off = fl_off_of(m);
    run("expanded package and matching loader", m, n, head, 0);
    if (!committed)
        return;
    ota_deadline = 0;                         /* fresh loader boot */
    erases = writes = finish = 0;
    img = with_flash_len(m, n, 0x93000u);
    check("parked expanded loader refuses downgrade without writing", ldr_session() == -14 && !erases && !writes);
    free(img);
    img = m;
    uint8_t saved[LDR_REC_LEN];
    memcpy(saved, m + off + 0x96F00, sizeof saved);
    memcpy(m + off + 0x96F00, flash + OTA_RES, sizeof saved);
    check("old scan would see a record in app tail: refused before erase", ldr_session() == -15 && !erases && !writes);
    memcpy(m + off + 0x96F00, saved, sizeof saved);
    m[off + 0x96FFF] ^= 1;
    check("damaged last byte refused before erase", ldr_session() == -12 && !erases && !writes);
    m[off + 0x96FFF] ^= 1;

    /* Nonempty bank, samples, settings, palette, VM, Bluetooth, factory, globals and key;
     * old record-like bytes even in protected sectors must not trigger sector erases. */
    memset(flash + 0x97000, 0xAB, 0xE0000 - 0x97000);
    memset(flash + 0xE5000, 0xCD, sizeof flash - 0xE5000);
    for (uint32_t s = 0x93F00; s < sizeof flash; s += 0x1000)
        if (s < OTA_AREA || s >= OTA_AREA + OTA_AREA_LEN)
            memcpy(flash + s, flash + OTA_RES, LDR_REC_LEN);
    memcpy(expected, flash, sizeof expected);
    memcpy(expected + 0x4000, m + off + 0x4000, 0x97000 - 0x4000);
    memset(expected + 0xE8F00, 0, 2);
    memset(expected + OTA_RES, 0, 2);
    cut = 0x96000;
    check("power cut programming last sector leaves resume record", ldr_session() == -10 &&
          ldr_is_record(flash + OTA_RES) && !finish);
    cut = 0xE8F00;
    erases = 0;
    uint32_t torn = memcmp(expected + 0x96000, flash + 0x96000, 4096) != 0;
    check("resume rewrites only torn sector; interrupted stock retirement still resumable",
          ldr_session() == -16 && erases == torn && ldr_is_record(flash + OTA_RES) && !finish);
    /* A torn CRC is already invalid; the remaining byte must be left alone. */
    if (!ldr_is_record(flash + 0xE8F00))
        expected[0xE8F01] = flash[0xE8F01];
    cut = 0;
    erases = 0;
    check("resume verifies full app and preserves all non-update bytes",
          !ldr_session() && !erases && finish == 1 && !committed && !memcmp(expected, flash, sizeof flash));
}

/* the host asks for 64 bytes of the head at `off` (cmd 0x12); -> 1 if it got exactly those bytes, 0 if no answer */
static int head_read(uint32_t off)
{
    uint8_t q[9] = {0, 0x59, 0x12, 2, 0, 0, (uint8_t)off, (uint8_t)(off >> 8), 0}, s;
    s = (uint8_t)~(q[6] + q[7]);
    q[8] = s;
    pend_n = ota_pack7(q, 9, pend);
    head_n = 0;
    ota_service();
    if (!head_n)
        return 0;
    return head_n == 73u && ota_rd24(head_reply + 3) == 66u && ota_rd16(head_reply + 6) == off &&
           !memcmp(head_reply + 8, flash + off, 64);
}

static void head_reads(const uint8_t *head)
{
    uint32_t off, all = 1;
    memset(flash, 0xFF, sizeof flash);
    memcpy(flash, head, 0x4000);
    for (off = 0; off < 0x4000u; off += 64u)
        all &= (uint32_t)head_read(off);
    if (!all || head_read(0x4000u) || head_read(0x20u) || head_read(0xFFC0u)) {
        printf("FAIL head read: %s\n", all ? "answered outside the head or off the 64-byte grid" : "wrong bytes");
        fails++;
        return;
    }
    printf("ok   head read: the whole head, nothing outside it\n");
}

int main(int argc, char **argv)
{
    static uint8_t v15_head[0x4000], open_head[0x4000], other_head[0x4000], mat_head[0x4000], rk[0x4000];
    uint32_t vn, mn;
    uint8_t *v15, *mat, *open14, *open12;
    if (argc < 3) {
        fprintf(stderr, "usage: ota_test FM-1_015.fwsc matryoshka.fwsc [Official-Open.fwsc [expanded.fwsc]]\n");
        return 2;
    }
    v15 = load(argv[1], &vn);
    mat = load(argv[2], &mn);
    memcpy(v15_head, v15 + fl_off_of(v15), 0x4000);
    memcpy(mat_head, mat + fl_off_of(mat), 0x4000);
    if (argc > 3 && *argv[3]) {                         /* M-VAVE's own Official Open, when a copy is at hand */
        uint32_t on;
        uint8_t *o = load(argv[3], &on);
        memcpy(open_head, o + fl_off_of(o), 0x4000);
        run("M-VAVE's own Official Open over its own head", o, on, open_head, 0);
        run("M-VAVE's own Official Open over V15's head", o, on, v15_head, -5);
    } else {
        open_like_head(open_head);
    }
    memcpy(other_head, v15_head, sizeof other_head);
    other_head[0x1234] ^= 0x5A;
    /* Official Open stand-ins: the V15 package with Open's flash.bin size and Open's head */
    open14 = with_flash_len(v15, vn, 0x73000u);
    memcpy(open14 + fl_off_of(open14), open_head, 0x4000);
    open12 = with_flash_len(v15, vn, 0x6F000u);
    memcpy(open12 + fl_off_of(open12), open_head, 0x4000);

    /* the size check */
    run("M-VAVE loader, flash.bin larger than this board's", with_flash_len(v15, vn, 0x94000u), vn, v15_head, -15);
    run("M-VAVE loader, flash.bin not whole sectors", with_flash_len(v15, vn, 0x73001u), vn, v15_head, -15);
    run("M-VAVE loader, flash.bin no longer than the head", with_flash_len(v15, vn, 0x4000u), vn, v15_head, -15);
    run("Matryoshka's own package", mat, mn, other_head, 0);
    run("Matryoshka's loader, a shorter flash.bin", with_flash_len(mat, mn, 0x73000u), mn, mat_head, -15);
    run("M-VAVE loader at expanded length", with_flash_len(v15, vn, 0x97000u), vn, v15_head, -15);
    run("unsupported intermediate size", with_flash_len(mat, mn, 0x94000u), mn, mat_head, -15);
    uint8_t *legacy = fixture(mat, mn, OTA_FL_LEN), *expanded = fixture(mat, mn, OTA_FL_MAX);
    run("downgrade with legacy loader", legacy, mn + OTA_FL_LEN, mat_head, 0);
    run("legacy loader with expanded image", with_flash_len(legacy, mn + OTA_FL_LEN, OTA_FL_MAX), mn + OTA_FL_LEN, mat_head, -15);
    run("expanded loader with legacy image", with_flash_len(expanded, mn + OTA_FL_MAX, OTA_FL_LEN), mn + OTA_FL_MAX, mat_head, -15);
    loader_test(expanded, mn + OTA_FL_MAX, mat_head);
    if (argc > 4) {
        uint32_t size;
        uint8_t *real = load(argv[4], &size);
        loader_test(real, size, mat_head);
        free(real);
    }
    free(expanded);
    free(legacy);
    run("Matryoshka's loader, flash.bin into the bank (0x98000)", with_flash_len(mat, mn, 0x98000u), mn, mat_head, -15);
    run("Matryoshka's loader, a longer flash.bin not whole sectors", with_flash_len(mat, mn, 0x93800u), mn, mat_head, -15);
    /* the head check: package x device head; the head is only ever rewritten with the same bytes */
    run("V15 over V15's head", v15, vn, v15_head, 0);
    run("V15 over Open's head", v15, vn, open_head, -5);
    run("V15 over another head", v15, vn, other_head, -5);
    run("Open (V14 size) over Open's head", open14, vn, open_head, 0);
    run("Open (V12 size) over Open's head", open12, vn, open_head, 0);
    run("Open over V15's head", open14, vn, v15_head, -5);
    run("Open over another head", open14, vn, other_head, -5);
    /* #264: the chip key's block written again with other bytes */
    memcpy(rk, v15_head, sizeof rk);
    rekey(rk, 0x980Fu, 0);
    if (!memcmp(rk, v15_head, sizeof rk)) {
        printf("FAIL the re-keyed head is the same bytes\n");
        fails++;
    }
    run("V15 over V15's head, its key block in other bytes, the same key", v15, vn, rk, 0);
    memcpy(rk, v15_head, sizeof rk);
    rekey(rk, 0x980Fu ^ 0x0100u, 0);
    run("V15 over V15's head, its key block holding another key", v15, vn, rk, -5);
    memcpy(rk, v15_head, sizeof rk);
    rekey(rk, 0x980Fu, 1);
    run("V15 over V15's head, its key block's CRC broken", v15, vn, rk, -5);
    memcpy(rk, v15_head, sizeof rk);
    rekey(rk, 0x980Fu, 0);
    rk[0x1234] ^= 0x5A;
    run("V15 over a re-keyed head that differs elsewhere too", v15, vn, rk, -5);
    head_reads(v15_head);
    if (!fails)
        printf("ota test passed\n");
    return fails ? 1 : 0;
}
