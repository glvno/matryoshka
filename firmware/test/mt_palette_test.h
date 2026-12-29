/* SPDX-License-Identifier: GPL-3.0-only */
/* Included after pal_panel_test.h. The palette describes the saved slot, not the patch playing now. */
#include "../src/mt_palette.h"
static void mt_palette_suite(void)
{
    char text[PAL_LABEL], presets[PAL_PJOIN + 1];
    pal_ix_t was = pal_ix[0];
    uint8_t cur = pal_cur, multi = mt_multi[0];
    memcpy(presets, pal_pnames[0], sizeof presets);
    cfg.layout = 1;
    if (ct_load_factory("SILVER BOX")) {
        check("Multitrack palette: Silver Box loads", 0);
        goto done;
    }
    ct_pick_track(1);
    ct_down(BTN_ENV);
    enc(6, 1);
    ct_up(BTN_ENV);
    if (eng_steps_count() != 2 || mt_tone_device() < 0) {
        check("Multitrack palette: second instrument installed", 0);
        goto done;
    }
    pal_ix[0] = (pal_ix_t){.slot = 3, .state = PAL_OK, .name = "NIGHT TRAIN"};
    pt_pname(0, "Rhea Plucked Bas + Echo");
    pal_cur = PAL_NONE;
    mt_index_slot(3, pv_bin, pv_len);
    pal_ix[0].rsv = mt_multi[0] & (1u << 3) ? PAL_IX_MULTI : 0;
    mt_delete(1);
    pal_name(text, 0);
    check("A saved multitrack entry keeps its patch name even while a single track plays",
          eng_steps_count() == 1 && !strcmp(text, "NIGHT TRAIN"));
    pal_label(text, 0);
    check("The mirror names the multitrack patch, not its first device preset", !strcmp(text, "NIGHT TRAIN"));
    cfg.layout = 0;
    pal_name(text, 0);
    check("LEGACY still shows the saved presets", !strcmp(text, "RHEA PLUCKED BAS + ECHO"));
    cfg.layout = 1;
    pal_ix[0].rsv = PAL_IX_SCENE | PAL_IX_HERE;
    pt_pname(0, "Drop");
    pal_name(text, 0);
    check("A multitrack scene keeps its own name", !strcmp(text, "DROP"));
    pt_pname(0, "Acid Line");
    mt_index_slot(3, pv_bin, pv_len);
    pal_ix[0].rsv = mt_multi[0] & (1u << 3) ? PAL_IX_MULTI : 0;
    pal_name(text, 0);
    check("Replacing that slot with a single-track patch restores preset labels", !strcmp(text, "ACID LINE"));
done:
    mt_multi[0] = multi;
    pal_ix[0] = was;
    pal_cur = cur;
    memcpy(pal_pnames[0], presets, sizeof presets);
    ct_reset();
    cfg.layout = 0;
}
