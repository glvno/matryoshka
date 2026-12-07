/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* One screen text as the screen reader is sent it (fm1live.c rdr_poll, #1716, D-1381): the screen's own words (the reader
 * says them with firmware/words.tsv), its marks put plainly. A text of marks only (">", "|", "=", a bar) is not said; a
 * name's closing "*" (changed since it was loaded or saved) is " edited"; ">" is " to " ("LFO 1 > CUTOFF", "1>8"); a
 * leading "<" (the sound playing) and "=" and "^" are dropped; "|" is ", "; "&" is " and ". Included by fm1live.c and
 * firmware/test/speakdump.c (the audit's dump), so the audit hears what the FM-1 sends. */
#ifndef READER_TEXT_H
#define READER_TEXT_H
#include <stdint.h>

/* s put plainly at o[k..] (at most max characters in o, a 0 after); returns the new length (k: nothing to say) */
static uint32_t rdr_text(char *o, uint32_t k, uint32_t max, const char *s)
{
    uint32_t i, n = 0, k0 = k;
    const char *w;
    for (i = 0; s[i]; i++)
        n += (s[i] >= '0' && s[i] <= '9') || ((s[i] | 32) >= 'a' && (s[i] | 32) <= 'z');
    if (!n)
        return k;
    for (n = i; n && (s[n - 1] == ' ' || s[n - 1] == '*'); n--)
        ;
    for (i = 0; i < n && k < max; i++) {
        char c = s[i];
        w = c == '>' ? " to " : c == '|' ? ", " : c == '&' ? " and " : 0;
        if (w) {
            while (k > k0 && o[k - 1] == ' ')
                k--;
            for (; *w && k < max; w++)
                if (*w != ' ' || (k > k0 && o[k - 1] != ' '))
                    o[k++] = *w;
        } else if (c == '=' || c == '^' || c == '<' || (c == ' ' && (k == k0 || o[k - 1] == ' ')))
            ;
        else
            o[k++] = c;
    }
    while (k > k0 && o[k - 1] == ' ')
        k--;
    if (s[n] == '*' || (s[n] == ' ' && s[n + 1] == '*'))
        for (w = " edited"; *w && k < max; w++)
            o[k++] = *w;
    o[k] = 0;
    return k;
}
#endif
