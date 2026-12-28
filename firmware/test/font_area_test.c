/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* The font area (#602, firmware/src/font_area.c) on the host, over a whole flash chip in RAM that behaves like NOR (an
 * erase sets 0xFF, a write only clears bits):
 *   - today's image (firmware/src/font_area.bin, tools/gen_font.py) placed in its sectors is this firmware's
 *     font; a blank area, a changed byte in any of the image's sectors or another font's header is not (FONT_S draws);
 *   - every glyph read through the device addresses matches the host's raw glyph; fallback draws FONT_S;
 *   - the link's install (FONT BEGIN, WRITE, SUM, COMMIT) and its refusals;
 *   - a power cut after every byte the install programs and inside every erase: the next boot finds the font or none,
 *     never the font before its header's magic; the install run again from a cut finishes it;
 *   - the update loader's record sweep (firmware/loader/ldr_record.h) leaves the image alone, and the image never puts a
 *     record's bytes where the sweep looks.
 *   tools/font_area_test.sh */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "../src/engine.h"

static _Alignas(uint16_t) uint8_t flash[0x100000];
#define LDR_REC_LO 0x97000u
#define LDR_REC_HI 0xFC000u
#define LDR_DATA_LO 0x97000u
#define LDR_DATA_HI 0xE0000u
static int ldr_fread(uint32_t off, void *p, uint32_t n) { memcpy(p, flash + off, n); return 0; }
static int ldr_erase(uint32_t off) { memset(flash + off, 0xFF, 0x1000u); return 0; }

/* proto.c's and storage_hw.c's parts factory.c needs */
#define M1_NAME 20u
#define M1_PATCH_MAX 7680u
enum { S_OK, S_RANGE, S_CRC, S_LOAD, S_FLASH, S_CMD, S_NONE, S_FULL, S_MISSING, S_USED, S_BANK };
static uint8_t flash_ok = 1;
static uint16_t m1_crc16(const uint8_t *p, uint32_t n)
{
    uint32_t c = 0xFFFFu, k;
    while (n--) {
        c ^= (uint32_t)*p++ << 8;
        for (k = 0; k < 8u; k++)
            c = c & 0x8000u ? ((c << 1) ^ 0x1021u) & 0xFFFFu : (c << 1) & 0xFFFFu;
    }
    return (uint16_t)c;
}
static int st_read(uint32_t off, void *dst, uint32_t n)
{
    if (off >= sizeof flash || n > sizeof flash - off)
        return -8;
    memcpy(dst, flash + off, n);
    return 0;
}
/* every program and erase the install makes: each programmed byte is probed (the boot after a power cut right after it);
 * cut_erase cuts the next erase short (half the sector erased) and stops the writes */
static void (*probe)(void);
static int cut_erase = -1, cut_hit;
static int st_erase(uint32_t off)
{
    if (cut_hit || (off & 0xFFFu) || off >= sizeof flash)
        return -8;
    if (cut_erase == 0) {
        memset(flash + off, 0xFF, 0x800u);
        cut_hit = 1;
        return -1;
    }
    if (cut_erase > 0)
        cut_erase--;
    memset(flash + off, 0xFF, 0x1000u);
    return 0;
}
static int st_prog(uint32_t off, const void *src, uint32_t n)
{
    uint32_t k;
    if (cut_hit)
        return -1;
    if (off >= sizeof flash || n > sizeof flash - off)
        return -8;
    for (k = 0; k < n; k++) {
        flash[off + k] &= ((const uint8_t *)src)[k];
        if (probe)
            probe();
    }
    return 0;
}
#include "../src/factory.c"

/* Use the device renderer, mapping its XIP addresses into the flash under test. */
#define FONT_AREA 1
#define FM1_XIP(off) (flash + (off))
extern const uint8_t FONT5X7[59][5];
extern uint16_t *lcd_line;
extern void lcd_line_out(uint32_t, uint32_t, uint32_t);
extern void scr_pend(uint32_t, uint32_t, uint32_t, const char *, int32_t);
#include "../src/font_bc.c"
static uint32_t font_changes;
static void m1_font_changed(void) { font_changes++; }
/* slotstore.c's: the bank's claim left the font area's first run alone (0: a bank of more than 48 patches keeps it) */
static int font_room = 1;
static int sl_font_room(void) { return font_room; }
#define FA_PTR(off) FM1_XIP(off)
#include "../src/font_area.c"

static int fails;
static void check(const char *what, int ok)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        fails++;
}

static uint8_t img[FA_SECTORS * 0x1000u];
static uint32_t img_len;

static void place(void)
{
    uint32_t s;
    for (s = 0; s < FA_SECTORS; s++) {
        memset(flash + fa_addr(s), 0xFF, 0x1000u);
        if (s * 0x1000u < img_len)
            memcpy(flash + fa_addr(s), img + s * 0x1000u, img_len - s * 0x1000u < 0x1000u ? img_len - s * 0x1000u : 0x1000u);
    }
}
static void blank(void)
{
    uint32_t s;
    for (s = 0; s < FA_SECTORS; s++)
        memset(flash + fa_addr(s), 0xFF, 0x1000u);
}
/* the image's byte at offset o, as the flash holds it */
static uint8_t *at(uint32_t o) { return flash + fa_addr(o >> 12) + (o & 0xFFFu); }

/* sector s of the image as the flash holds it before the commit (the header's 64 bytes erased) */
static uint32_t sector_sum(uint32_t s)
{
    uint8_t b[0x1000];
    uint32_t k;
    memset(b, 0xFF, sizeof b);
    for (k = 0; k < 0x1000u && s * 0x1000u + k < img_len; k++)
        b[k] = (s || k >= FA_HDR) ? img[s * 0x1000u + k] : 0xFFu;
    return crc16_from(0xFFFFu, b, sizeof b);
}
/* the CRC-16 a blank sector sums to */
static uint32_t sector_sum_ff(void)
{
    uint8_t b[0x1000];
    memset(b, 0xFF, sizeof b);
    return crc16_from(0xFFFFu, b, sizeof b);
}
/* the editor's install (web/src/font-content.ts, tools/m1_link.py font_install): BEGIN, each sector whose SUM differs
 * written in pages, then COMMIT. The status of the first step that failed, else S_OK */
static uint32_t install(const uint8_t *hdr)
{
    uint32_t st, s, off, crc, sectors = (img_len + 0xFFFu) / 0x1000u;
    if ((st = m1_font_begin()) != S_OK)
        return st;
    for (s = 0; s < sectors; s++) {
        if (!m1_font_sum(s, &crc) && crc == sector_sum(s))
            continue;
        for (off = s ? 0u : FA_HDR; off < 0x1000u && s * 0x1000u + off < img_len; off = (off | 0xFFu) + 1u) {
            uint32_t n = 256u - (off & 0xFFu), a = s * 0x1000u + off;
            uint8_t page[256];
            if (a + n > img_len)
                n = img_len - a;
            memcpy(page, img + a, n);
            if ((off & 0xF00u) == 0xF00u && n < LDR_REC_LEN) {       /* (the record's page: written whole, 0xFF after) */
                memset(page + n, 0xFF, 256u - n);
                n = 256u;
            }
            if ((st = m1_font_write(s, off, page, n)) != S_OK)
                return st;
        }
        if (m1_font_sum(s, &crc) || crc != sector_sum(s))
            return S_CRC;
    }
    return m1_font_commit(hdr);
}

/* the boot after a power cut: the area holds the font whole, or the firmware finds none */
static int probe_bad;
static void boot_probe(void)
{
    uint32_t i;
    fa_scan();
    if (font_ok) {                                       /* (a font found: every byte the image's) */
        for (i = 0; i < img_len; i++)
            if (*at(i) != img[i]) {
                probe_bad++;
                return;
            }
    }
}

/* The host and wasm use uncompressed glyphs, compiled separately so the device definitions above are real. */
extern const font_t *const raw_fonts[];

static int glyphs_match(void)
{
    const font_t *const sizes[] = { &FONT_S, &FONT_XS, &FONT_M, &FONT_L, &FONT_F, &FONT_H, &FONT_N, &FONT_V, &FONT_T };
    for (unsigned i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        font_t fb;
        const font_t *f = font_use(sizes[i], &fb), *raw = raw_fonts[font_ok ? i : 0];
        if (f->h != raw_fonts[i]->h || f->base != raw_fonts[i]->base || memcmp(f->map, raw->map, 95))
            return 0;
        for (unsigned c = 0; c < 95; c++) {
            if (raw->map[c] == 255)
                continue;
            const fglyph_t *g = f->g + f->map[c], *ref = raw->g + raw->map[c];
            if (g->adv != ref->adv || g->x != ref->x || g->y != ref->y || g->w != ref->w || g->w > FONT_MAX_WIDTH)
                return 0;
            for (unsigned r = 0; r < f->h; r++) {
                uint8_t cov[FONT_MAX_WIDTH];
                memset(cov, 0xFF, sizeof cov);
                int present = coverage_row(f, g, r, cov);
                int32_t n = glyph_row(ref, r);
                for (unsigned j = 0; j < g->w; j++) {
                    unsigned expected = n < 0 ? 0 : glyph_a(raw->bits, (uint32_t)n + j);
                    if ((present ? cov[j] : 0u) != expected) {
                        printf("  (size %u, '%c', row %u column %u)\n", i, c + 32, r, j);
                        return 0;
                    }
                }
            }
        }
    }
    return 1;
}

int main(int argc, char **argv)
{
    FILE *fp = fopen(argc > 1 ? argv[1] : "firmware/src/font_area.bin", "rb");
    uint8_t other[FA_HDR];
    uint32_t s, k, st, ne;
    int ok;
    if (!fp) {
        printf("FAIL: no image\n");
        return 1;
    }
    img_len = (uint32_t)fread(img, 1, sizeof img, fp);
    fclose(fp);
    memset(flash, 0xFF, sizeof flash);

    check("the image is this firmware's font's (FA_LEN, FA_ID in its header)", img_len == FA_LEN && fc_u32(img + 12) == FA_ID &&
          fc_u32(img) == FA_MAGIC && img[4] == FA_LAYOUT && img[5] == FA_SECTORS);
    for (ok = 1, s = 0; s < FA_SECTORS; s++)
        ok &= img[16u + 2u * s] == fa_sec[s] && img[17u + 2u * s] == 0;
    check("its header lists FA_SECTOR_LIST", ok);
    static const uint8_t sectors[] = {0xD0, 0xD1, 0xD2, 0xFC, 0xFD, 0xFE};
    check("only the six sectors outside the expanded app", sizeof fa_sec == sizeof sectors && !memcmp(fa_sec, sectors, sizeof sectors));

    fa_scan();
    check("a blank area: FONT_S draws in each size's line box", !font_ok && glyphs_match());
    place();
    fa_scan();
    check("today's image in its sectors: this firmware's font", font_ok);
    check("every device character map, glyph metric and coverage pixel matches the host", font_ok && glyphs_match());
    at(0)[5] = 10;
    fa_scan();
    check("a ten-sector header cannot enable decoding", !font_ok);
    *at(5) = FA_SECTORS;
    for (ok = 1, s = 0; s < FA_SECTORS; s++) {
        uint32_t o = s * 0x1000u + 0x10u + (s * 997u) % 0xFE0u;  /* (a byte of each sector, header bytes 16.. included) */
        if (o >= img_len)
            continue;
        *at(o) ^= 0x01u;
        fa_scan();
        ok &= !font_ok;
        *at(o) ^= 0x01u;
    }
    fa_scan();
    check("one changed byte in any of its sectors: no font; put back: the font", ok && font_ok);
    memcpy(other, img, FA_HDR);
    other[12] ^= 1u;                                       /* (another font's id) */
    memcpy(at(0), other, FA_HDR);
    fa_scan();
    check("another font's header: no font", !font_ok);
    place();
    font_room = 0;                                         /* (a bank of more than 48 patches: its sectors are the bank's) */
    fa_scan();
    {
        uint8_t p[5];
        m1_font_info(p);
        check("no room (the bank keeps the first run): no font though the image is whole; INFO bit 3", !font_ok && (p[0] & 8u));
        check("no room: FONT BEGIN refused (S_BANK), nothing erased", m1_font_begin() == S_BANK && !memcmp(at(0), img, FA_HDR));
    }
    font_room = 1;
    fa_scan();

    /* the update loader's sweep: the image's sectors stay; the image never has a record where it looks */
    ldr_records_clear();
    fa_scan();
    for (ok = 1, s = 0; s < FA_SECTORS; s++)
        ok &= !ldr_is_record(flash + fa_addr(s) + 0xF00u);
    check("the update loader's record sweep leaves the font area alone", font_ok && ok);

    /* the link's install */
    blank();
    fa_scan();
    check("WRITE before BEGIN: refused", m1_font_write(1, 0, img, 16) == S_NONE);
    check("COMMIT before BEGIN: refused", m1_font_commit(img) == S_NONE);
    font_changes = 0;
    st = install(img);
    check("the install: S_OK, the font found, the screen drawn again at BEGIN and COMMIT", st == S_OK && font_ok && font_changes == 2u);
    fa_scan();
    check("the next boot finds it", font_ok);
    check("BEGIN: the font goes (FONT_S draws) until the commit", m1_font_begin() == S_OK && !font_ok);
    check("WRITE into the header's 64 bytes: refused", m1_font_write(0, 0, img, 16) == S_RANGE);
    check("WRITE past the area's sectors: refused", m1_font_write(FA_SECTORS, 0, img, 16) == S_RANGE);
    check("WRITE across a page: refused", m1_font_write(1, 0xF0, img, 32) == S_RANGE);
    check("SUM past the area's sectors: none", m1_font_sum(FA_SECTORS, &k) != 0);
    check("COMMIT of another font's header: refused (S_LOAD)", m1_font_commit(other) == S_LOAD);
    memcpy(other, img, FA_HDR);
    other[5] = 10;
    check("COMMIT of a ten-sector header: refused (S_LOAD)", m1_font_commit(other) == S_LOAD);
    *at(0x2000u + 5u) ^= 0x10u;                            /* (a bit set again where the image has it clear: as if damaged) */
    st = m1_font_commit(img);
    check("COMMIT over a damaged sector: S_CRC, no font", st == S_CRC && !font_ok);
    check("the install run again after that: S_OK", install(img) == S_OK && font_ok);

    /* a power cut after every programmed byte, then the install run again */
    blank();
    probe = boot_probe;
    probe_bad = 0;
    fa_writing = 0;
    st = install(img);
    probe = 0;
    fa_scan();
    check("a power cut after any programmed byte: the next boot finds the font whole or none", probe_bad == 0 && st == S_OK && font_ok);
    /* the erases an install onto a blank area makes: BEGIN's, then one per sector of the image that is not all 0xFF (a
     * blank sector's SUM already matches such a sector, which is skipped) */
    for (ne = 1, s = 1; s < (img_len + 0xFFFu) / 0x1000u; s++)
        ne += sector_sum(s) != sector_sum_ff();
    for (k = 0; k < ne; k++) {
        blank();
        cut_erase = (int)k;
        cut_hit = 0;
        (void)install(img);
        cut_hit = 0;
        cut_erase = -1;
        fa_scan();
        ok = !font_ok;
        st = install(img);
        if (!ok || st != S_OK || !font_ok) {
            printf("  (cut in erase %u)\n", k);
            break;
        }
    }
    check("a power cut inside any erase: no font, the install run again finishes it", k == ne);

    printf(fails ? "FAIL: %d\n" : "all font area checks passed\n", fails);
    return fails ? 1 : 0;
}
