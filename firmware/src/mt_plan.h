/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
/* The writer returns a positive patch length or a negative reason. A module
 * overflow returns the negated projected count (always beyond these codes). */
enum {
    MT_SEPARATE = 1, MT_BYTES, MT_FACTORY, MT_DEVICES, MT_TRACKS, MT_GROUPS,
    MT_CABLES, MT_PAGES, MT_BUTTONS, MT_FX, MT_MAPS, MT_RANGES, MT_VOICES
};

/* Read-only views over the current patch and one verified factory instrument.
 * mm and dm map source modules and devices to the result. */
#define MT_NONE UINT16_MAX
typedef struct {
    const uint8_t *p;
    unsigned len;
    uint16_t mm[ENG_MAX_MODULES];           /* MT_NONE: absent */
    uint8_t dm[DRW_DEVS];                  /* 255: absent */
} mt_input_t;

typedef struct {
    mt_input_t old, add;
    unsigned target, steps, out_steps, nmod, ndev;
    int remove, silent;
    const uint8_t *keys;
    /* Device and module numbers plus one, zero if absent. */
    uint8_t owner, replacement;
    uint16_t processor[2], incoming[2];
    drw_jack_t taps;
} mt_plan_t;

typedef struct { uint8_t *p; unsigned len, cap; } mt_out_t;

static uint8_t *mt_put(mt_out_t *o, const void *src, unsigned n)
{
    if (n > o->cap - o->len)
        return 0;
    uint8_t *p = o->p + o->len;
    if (src)
        memcpy(p, src, n);
    else
        memset(p, 0, n);
    o->len += n;
    return p;
}
