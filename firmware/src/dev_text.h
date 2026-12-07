/* SPDX-License-Identifier: GPL-3.0-only */
/* A device's preset name as a patch's extras keep it (#1740): the editor's rule, web/src/patchbin.ts deviceText, so the
 * FM-1 and the editor write the same bytes for the same name. Printable ASCII only, trimmed; past 12 characters the spaces
 * before a trailing number go (D-862: "Verona Drum 12" is "Verona Drum12"); cut at 12 (the editor's NAME_MAX) and trimmed
 * again. proto.c m1_preset_name (the running patch), pages_ui.c pb_name and pb_named (a binary not loaded) */
#ifndef DEV_TEXT_H
#define DEV_TEXT_H
#include <stdint.h>

#define DEV_TEXT_MAX 12u

/* name as the extras keep it into out (DEV_TEXT_MAX bytes, no terminator); its length */
static uint32_t dev_text(const char *name, char *out)
{
    char b[32];
    uint32_t k, n = 0, d, s;
    for (k = 0; name[k] && n < sizeof b; k++)
        if ((uint8_t)name[k] >= 0x20u && (uint8_t)name[k] <= 0x7Eu && (n || name[k] != ' '))
            b[n++] = name[k];
    while (n && b[n - 1u] == ' ')
        n--;
    if (n > DEV_TEXT_MAX) {
        for (d = n; d && b[d - 1u] >= '0' && b[d - 1u] <= '9'; d--)
            ;
        for (s = d; d < n && s && b[s - 1u] == ' '; s--)
            ;
        for (k = d; k < n; k++)
            b[s + k - d] = b[k];
        n -= d - s;
    }
    if (n > DEV_TEXT_MAX)
        n = DEV_TEXT_MAX;
    while (n && b[n - 1u] == ' ')
        n--;
    for (k = 0; k < n; k++)
        out[k] = b[k];
    return n;
}

#endif
