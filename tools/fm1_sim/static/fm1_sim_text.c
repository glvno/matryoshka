/* SPDX-License-Identifier: GPL-3.0-only */
/* The FM-1 simulator (firmware/test/fm1_sim.c) unchanged, plus the screen as text: the texts screen_text.h keeps (the
 * device's SCREEN command, #291), written when the simulator writes its screen images. For the static conveyance study
 * (tools/fm1_sim/static/walkthrough.py): what each screen of a reference route says, without reading pixels.
 *   fm1_sim_text ACTIONS OUT.ppm STATE.json [HEARD.txt [SETTLED.ppm]]
 * FM1_SIM_TEXT: where the text of OUT.ppm goes; FM1_SIM_TEXT_SETTLED: the settled screen's. One line a text, in reading
 * order: "y x w<TAB>text". tools/fm1_sim/static/build.sh builds it into build/fm1_sim/static/fm1_sim_text. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static FILE *text_fopen(const char *path, const char *mode);
#define fopen text_fopen                            /* (fm1_sim.c opens each image just after drawing it) */
#define main fm1_sim_main
#include "../../../firmware/test/fm1_sim.c"
#undef main
#undef fopen

static const char *img_now, *img_settled;

static void text_dump(const char *to)
{
    uint8_t idx[SCR_N];
    uint32_t n = scr_list(idx), i;
    FILE *f = to ? fopen(to, "w") : 0;
    if (!f)
        return;
    for (i = 0; i < n; i++) {
        const scr_text_t *t = &scr_text[idx[i]];
        fprintf(f, "%u %u %u\t%s\n", (unsigned)t->y, (unsigned)t->x, (unsigned)t->w, t->s);
    }
    fclose(f);
}

static FILE *text_fopen(const char *path, const char *mode)
{
    if (img_now && !strcmp(path, img_now))
        text_dump(getenv("FM1_SIM_TEXT"));
    else if (img_settled && !strcmp(path, img_settled))
        text_dump(getenv("FM1_SIM_TEXT_SETTLED"));
    return fopen(path, mode);
}

int main(int argc, char **argv)
{
    if (argc > 2)
        img_now = argv[2];
    if (argc > 5)
        img_settled = argv[5];
    return fm1_sim_main(argc, argv);
}
