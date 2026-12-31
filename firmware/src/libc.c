/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The few libc routines the compiler may call implicitly (struct copies,
 * zeroing). Freestanding: no other libc. */
#if FM1_LAYOUT && defined(M1_FW_MAJOR) && !defined(__wasm__)
/* The compact backend emits a counted byte loop even for the audio
 * interrupt's block copies. Never read beyond n or assume word alignment. */
typedef uint32_t copy_word_t __attribute__((may_alias));
#define FM1_WORD_COPIES
#endif
void *memset(void *d, int c, unsigned n)
{
    unsigned char *p = d;
#ifdef FM1_WORD_COPIES
    if (n >= 16 && !((uintptr_t)p & 3u)) {
        copy_word_t v = (unsigned char)c * 0x01010101u;
        for (; n >= 16; p += 16, n -= 16) {
            copy_word_t *w = (copy_word_t *)p;
            w[0] = w[1] = w[2] = w[3] = v;
        }
    }
#endif
    while (n--)
        *p++ = (unsigned char)c;
    return d;
}

void *memcpy(void *d, const void *s, unsigned n)
{
    unsigned char *p = d;
    const unsigned char *q = s;
#ifdef FM1_WORD_COPIES
    if (!(((uintptr_t)p | (uintptr_t)q) & 3u))
        for (; n >= 16; p += 16, q += 16, n -= 16) {
            copy_word_t *w = (copy_word_t *)p;
            const copy_word_t *r = (const copy_word_t *)q;
            w[0] = r[0];
            w[1] = r[1];
            w[2] = r[2];
            w[3] = r[3];
        }
#endif
    while (n--)
        *p++ = *q++;
    return d;
}

int memcmp(const void *a, const void *b, unsigned n)
{
    const unsigned char *p = a, *q = b;
    for (; n; n--, p++, q++)
        if (*p != *q)
            return *p - *q;
    return 0;
}

static int str_eq(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static unsigned str_len(const char *s)
{
    unsigned n = 0;
    while (s[n])
        n++;
    return n;
}

static void str_cpy(char *d, const char *s, unsigned max)
{
    unsigned i = 0;
    while (s[i] && i + 1 < max) {
        d[i] = s[i];
        i++;
    }
    d[i] = 0;
}

/* decimal with an optional fixed point: fmt_fix(buf, -63, 1) -> "-6.3" */
static void fmt_fix(char *b, int32_t v, int decimals)
{
    char t[12];
    int n = 0, neg = v < 0, i;
    uint32_t u = (uint32_t)(neg ? -v : v);
    do {
        t[n++] = (char)('0' + u % 10u);
        u /= 10u;
        if (n == decimals)
            t[n++] = '.';
    } while (u || n <= decimals);
    if (neg)
        t[n++] = '-';
    for (i = 0; i < n; i++)
        b[i] = t[n - 1 - i];
    b[n] = 0;
}

static void fmt_int(char *b, int32_t v) { fmt_fix(b, v, 0); }

static uint32_t rng_state = 0x1234567u;
static uint32_t rng(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return rng_state;
}
