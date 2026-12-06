/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* speakdump: every text the screen reader can be sent (#1716, D-1381), over every page the panel test walks: each text in
 * screen_text.h's table, once, as fm1-reader's tools/audit.mjs reads a dump ("SCREEN<TAB>text" a line), to check
 * firmware/words.tsv against:
 *   gcc -O1 -w -o build/speakdump firmware/test/speakdump.c && build/speakdump > /dev/null 2> build/speak.tsv
 *   node ../fm1-reader/tools/audit.mjs build/speak.tsv --words web/public/words/<id>.json --max 120 */
#include "panel_test.c"
#include "../src/reader_text.h"
#define SD_N 8192u
static char sd_seen[SD_N][SCR_CH * 2u + 8u];
static uint8_t sd_used[SD_N];
static void sd_note(const char *s)
{
    uint32_t h = 2166136261u, i;
    for (i = 0; s[i]; i++)
        h = (h ^ (uint8_t)s[i]) * 16777619u;
    for (i = h % SD_N; sd_used[i]; i = (i + 1u) % SD_N)
        if (!strcmp(sd_seen[i], s))
            return;
    sd_used[i] = 1;
    strcpy(sd_seen[i], s);
    fprintf(stderr, "SCREEN\t%s\n", s);
}
static void sd_transfer(void)
{
    uint32_t i;
    char o[SCR_CH * 2u + 8u];
    for (i = 0; i < SCR_N; i++)
        if (scr_text[i].w && rdr_text(o, 0, sizeof o - 1u, scr_text[i].s))
            sd_note(o);
}
__attribute__((constructor)) static void sd_hook(void) { lcd_test_transfer = sd_transfer; }
