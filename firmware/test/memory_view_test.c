/* SPDX-License-Identifier: GPL-3.0-only */
/* GLO > SOUND > MEMORY (firmware/src/memory_view.h) on factory patches, driven as panel_test.c drives the panel:
 *   gcc -O1 -Wno-macro-redefined -DFM1_MODERN146=1 -o build/memory_view_test firmware/test/memory_view_test.c
 * PANEL_SNAP_MENU=dir writes the page as dir/memory-N.ppm. */
#define main standard_panel_main
#include "panel_test.c"
#undef main

static uint32_t rows(void)
{
    uint32_t n = 0, key = ~0u;
    while ((key = mem_next(key)) != 0u)
        n++;
    return n;
}

static void open_memory(void)
{
    tap(BTN_GLO);
    glo_to(MP_MEMORY);
    later(300);
}

/* every module holding memory once, never a smaller one before a larger; each row opens a device it belongs to */
static void patch_rows(const char *name, uint32_t shot)
{
    uint32_t m, n = 0, key = ~0u, last = ~0u, sum = 0, want = 0, order = 0, bad = 0, i;
    char what[96];
    if (ct_load_factory(name)) {
        check(name, 0);
        return;
    }
    for (m = 0; m < (uint32_t)eng_nmodules(); m++) {
        want += eng_line_bytes(m);
        n += eng_line_bytes(m) || eng_line_parked(m);
    }
    while ((key = mem_next(key)) != 0u) {
        order += eng_line_bytes(MEM_MOD(key)) > last;
        last = eng_line_bytes(MEM_MOD(key));
        sum += last;
    }
    snprintf(what, sizeof what, "%s: %u rows hold all %u bytes, the largest first", name, (unsigned)n, (unsigned)want);
    check(what, rows() == n && sum == want && !order);
    open_memory();
    snprintf(what, sizeof what, "memory-%u", (unsigned)shot);
    snap_menu(what);
    check("  the header and the free memory show", page == PAGE_MENU && on_screen_whole("MEMORY") && on_screen_start("FREE"));
    for (i = 0; i < n; i++) {
        uint32_t d, g;
        mem_at = (uint8_t)i;
        bad += !mem_target(&d, &g) || d >= pg_ndev || g >= pg_dev[d].npg;
    }
    check("  every row has a device page to open", !bad);
    tap(BTN_HOME);
    tap(BTN_HOME);
}

int main(void)
{
    host_pt_init();
    cfg.layout = 1;
    patch_rows("SILVER BOX", 1);
    patch_rows("SCROUNGE", 2);
    check("nothing takes memory: the page says so", rows() == 0u);
    patch_rows("CANVAS", 3);
    open_memory();
    check("an effect with no panel switch names the editor's off switch",
          !on_screen("TURN OFF") && on_screen("OFF IN EDITOR"));
    tap(BTN_GLO);
    if (ct_load_factory("SILVER BOX"))
        check("SILVER BOX", 0);
    if (rows() > 1u) {
        uint32_t d, g, n = rows(), before, a;
        int32_t was;
        open_memory();
        enc(3, 1);
        check("K2 right picks the next row", mem_at == 1u);
        enc(2, -9);
        check("K1 far left stops at the first", mem_at == 0u);
        for (a = 0; a < n + 5u; a++)
            enc(5, 1);
        check("K4 far right stops at the last", mem_at == n - 1u);
        check("  picked", mem_target(&d, &g));
        before = pg_page[pg_dev[d].pg0 + g].mod[0];
        was = eng_get_param(before, 0);
        tap(BTN_ACC);
        check("FX opens that row's device page, its values untouched", page == 0u && pg_cur_dev == d && pg_cur_page == g
              && eng_get_param(before, 0) == was);
        tap(BTN_GLO);
        check("GLO opens the menu on TIME > TEMPO as before", page == PAGE_MENU && menu_pg == MP_TEMPO);
        tap(BTN_ACC);
        check("FX on another menu page opens nothing", page == PAGE_MENU);
        tap(BTN_GLO);
    } else
        check("a patch with several rows", 0);
    printf(failed ? "memory view: %d FAILED\n" : "memory view: all passed\n", failed);
    return failed != 0;
}
