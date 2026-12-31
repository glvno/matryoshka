/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
#ifndef M1_ROW_MORE_H
#define M1_ROW_MORE_H

/* The running patch's page row extras (ENG_ROW_MORE), or 0: targets a MIDI map or restored lock also moves. */
static const uint8_t *m1_row_more(uint32_t m, uint32_t j)
{
    const uint8_t *b = m1_cur;
    uint32_t len = m1_cur_len, at = (b[6] & 32u) ? eng_section_at(b, len, ENG_SEC_DEVICES) : 0u, n, d, g, np, r, nr;
    if (!at || !eng_devices_end(b, len, at))
        return 0;
    at = eng_devs_first(b, at, &n);
    for (d = 0; d < n; d++) {
        if (b[at] != 1u) {                            /* (a plain module, named or not) */
            at += b[at] == ENG_DEV_NAMED ? 2u + eng_text_size(b, at + 2u) : 2u;
            continue;
        }
        at++;
        at += eng_text_size(b, at);
        np = b[at++];
        for (g = 0; g < np; g++) {
            at += eng_text_size(b, at);
            nr = b[at + 3u];
            at += 4u;
            for (r = 0; r < nr; r++) {
                uint32_t mod = b[at], par = b[at + 1u];
                at += 2u + eng_text_size(b, at + 2u);   /* (the label) */
                if (!(par & ENG_ROW_MORE))
                    continue;
                if (par & 0x80u) {                    /* (a poly row's top) */
                    at++;
                    continue;
                }
                if (mod == m && (par & ~ENG_ROW_MORE) == j)
                    return b + at;
                at = eng_row_more_end(b, len, at, 0x80u);
            }
        }
    }
    return 0;
}

#endif
