/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* The pattern store's glue (#901, option D): between the engine's patterns, the running patch (proto.c m1_cur) and the
 * stored patterns (patstore.c).
 *
 * A stored pattern's payload is one pattern number across the patch's Steps tracks (track k = the k-th Steps module in
 * module order), all LE, byte for byte what web/src/pattern-store.ts writes:
 *   u8 version (1; 2 when a track's n passes ENG_NOTES_1_26: firmware before 1.27 refuses it, pl_check; 3 since 1.43,
 *   whose rate byte holds the swing too: firmware before 1.43 refuses it; 4 since 1.44 when a track plays SWING NOTE
 *   8THS, #1930; 5 for recorded motion, #2131), u32 layout (0
 *   without P-locks, else pl_layout), u8 T (1 + the last track that has the pattern, at least 1), versions 4 and 5: u16
 *   the tracks that play 8THS (bit k: its own, else its track's), per track k < T: n
 *   (0xFF: the track has not got the pattern; else ENG_COUNT_ESC's count, version 2 or later past 128), with n != 0xFF
 *   u8 len (bits 0..6: the length the pattern plays, its own or the track's, 1..64; 0 only from firmware before 1.43,
 *   which wrote it for a pattern on its track's length (#1892); bit 7: short words), u8 rate (the rate and swing level
 *   the pattern plays, its own or the track's, as engine.h ENG_RT; before 1.43 the rate alone, 0xFF the track's) and n
 *   u16 short words (format 48's rule and layout, engine.c eng_notes_short) or u32 note words;
 *   then u8 L, per locked track (ascending k) u8 k, u8 c (1..64) and c locks of 7 bytes as eng_locks_list writes them.
 * Pattern index 0 (pattern 1) is written with its track's length, rate and swing (its nearest level). Loaded, a length,
 * rate or swing level that is the track's is no own one; pattern 1 takes them only from a load off the store
 * (pl_load_entry).
 *
 * The running patch links pattern indices 1..63 to stored ids in format 59's section after the P-locks, and since format
 * 67 (ENG_WIDE, #1292) pattern index 0 too: m1_cur holds the only copy (pl_link reads it, pl_set_link rewrites it).
 * pl_hash keeps each link's payload hash as the store gave it to this patch. A linked pattern whose payload still hashes
 * to that is clean: proto.c leaves it out of the patterns and locks sections (pattern 1: of the notes section and the
 * locks; m1_pat_clean), so the binary carries only the link and the next load copies it from the store again. An edited
 * one stays inline until SAVE (pl_commit, #1202), which puts every pattern 2..64 into the store: a saved slot holds
 * pattern 1, its songs and its links. An edited pattern that another slot or another pattern of the patch links gets an
 * entry of its own then (shared until edited); an entry no slot and not the running patch links goes (pl_gc). When the
 * binary cannot hold the inline ones, they go to entries only the running patch links (m1_pat_spill, #1199), and when it
 * cannot hold pattern 1 either, pattern 1 too (#1292); SAVE brings pattern 1 back inline when the binary can hold it. The
 * store holds user entries only (ids 1..PT_ID_MAX, kept copies
 * among them). The legacy factory patterns (the 808 Kit's and 909 Kit's patterns that were read-only store entries up to
 * 1.25, ids from PL_KIT) are not in the firmware since 1.35 (D-1701): a link to one is a link this FM-1 cannot resolve,
 * so that pattern stays empty and the link stays.
 *
 * The payloads go through m1_up (proto.c's upload buffer: the store works in sl_buf, and the editor sends no patch upload
 * while it talks to the store); an edit the binary may still refuse after m1_pat_spill ran keeps its undo at m1_up's
 * start, and the spill's payloads go after it (pl_mark). Needs, after proto.c and patstore.c: m1_cur, m1_cur_len,
 * m1_edited, m1_up, m1_patch_patterns, m1_patch_locks, m1_patch_links, m1_steps_write, m1_steps_cost, m1_pat_link_now,
 * m1_track_pattern_now, m1_locks_now, m1_patch_name, bank_slots, bank_mask, sl_head / sl_buf (slotstore.c). */
#define PL_KIT (PT_ID_MAX + 1u)            /* one above the user ids: 0xE000 (the legacy factory patterns' first, up to 1.25) */
/* the pattern commands of the SEQ page (#1177, #1178, D-838, D-841, D-848), as the editor's: what the device link's
 * PATTERN_OP says ran (op 3 is retired; proto.c m1_pattern_op_now); op 7 a stored pattern loaded into pattern 1 set a
 * track's length, rate and swing (pl_load_shape, #1892, #1898): to the module, hash len | (rate + 1) << 8 | (swing level
 * + 1) << 16 | its SWING NOTE (16 or 8, #1930) << 24; op 8 pattern `from` of module `to` got its own length, rate and
 * swing (K1..K3 on the SEQ page, or kept as its own when pattern 1's changed: pl_pin, #1898): hash pl_shape_word; from 0:
 * the track's SWING NOTE changed (SEQ + K3 on pattern 1, #1930), hash 1 << 16 for 8THS */
#define PATTERN_OP_COPY 1u
#define PATTERN_OP_CLEAR_ALL 2u
#define PATTERN_OP_DOUBLE 4u
#define PATTERN_OP_HALVE 5u
#define PATTERN_OP_ROTATE 6u
#define PATTERN_OP_TRACK 7u
#define PATTERN_OP_SHAPE 8u
#define PATTERN_OP_DROP 9u                 /* (#333: an undo took back the take that made the pattern) */
#define PATTERN_OP_COPY_SCOPE 10u          /* SAVE + black: hash 0 all tracks, else the Steps module index + 1 */
#define PL_LINK 67u                 /* undo key for the reference a scoped copy replaced */

static uint32_t pl_hash[ENG_PATTERNS];     /* each link's payload hash as the store gave it to this patch */
static uint64_t pl_priv;                   /* bit p: pattern p links an entry m1_pat_spill made since the load or SAVE, which
                                           * only the running patch links */
/* an edit the binary can still refuse after m1_pat_spill sent patterns to the store to make room (pl_double, pl_halve),
 * from pl_mark to pl_unmark: what the spill changes, kept so that a refusal leaves the binary, the links and the
 * editor as they were */
typedef struct {
    uint16_t ids[ENG_PATTERNS];            /* the links before (pl_ids) */
    uint32_t hash[ENG_PATTERNS];           /* pl_hash before */
    uint64_t priv, moved;                  /* pl_priv before; the patterns the spill linked since (the editor not told yet) */
    uint32_t held;                         /* the bytes at m1_up's start the edit keeps (its undo): the spill works after them */
    uint8_t edited, fmt;                   /* m1_edited and the binary's format byte before */
} pl_mark_t;
static pl_mark_t *pl_marked;               /* the edit under way, 0 none */

/* the running patch's links (m1_cur's format 59 section): its entries (3 bytes each), their count in *n */
static const uint8_t *pl_links(uint32_t *n)
{
    uint32_t at = (m1_cur[7] & ENG_FLAG_LINKS) ? eng_links_at(m1_cur, m1_cur_len) : 0u;
    *n = at ? m1_cur[at] : 0u;
    return m1_cur + at + 1u;
}
/* pattern p's stored id, 0 not linked */
static uint32_t pl_link(uint32_t p)
{
    uint32_t n, k;
    const uint8_t *e = pl_links(&n);
    for (k = 0; k < n; k++, e += 3)
        if (e[0] == p)
            return (uint32_t)e[1] | (uint32_t)e[2] << 8;
    return 0;
}
/* pattern p linked to id (0: its link goes) in the binary (proto.c m1_patch_links): 1 done, 0 the binary cannot hold it */
static int pl_set_link(uint32_t p, uint32_t id)
{
    uint8_t s[1u + 3u * ENG_PATTERNS];
    uint32_t n, k, o = 0;
    const uint8_t *e = pl_links(&n);
    for (k = 0; k <= n; k++, e += 3) {
        if (id && (k == n || e[0] > p)) {            /* (in order, once) */
            s[1u + 3u * o] = (uint8_t)p;
            s[2u + 3u * o] = (uint8_t)id;
            s[3u + 3u * o++] = (uint8_t)(id >> 8);
            id = 0;
        }
        if (k < n && e[0] != p) {
            s[1u + 3u * o] = e[0];
            s[2u + 3u * o] = e[1];
            s[3u + 3u * o++] = e[2];
        }
    }
    s[0] = (uint8_t)o;
    return m1_patch_links(s, o ? 1u + 3u * o : 0u);
}

/* a payload as it is made: into o (cap bytes; o 0: only counted and hashed), n bytes so far, h their FNV-1a hash */
typedef struct { uint8_t *o; uint32_t cap, n, h; } pl_out_t;
static void pl_b(pl_out_t *s, uint32_t b)
{
    b &= 255u;
    if (s->o && s->n < s->cap)
        s->o[s->n] = (uint8_t)b;
    s->n++;
    s->h = (s->h ^ b) * 0x01000193u;
}
static void pl_w(pl_out_t *s, uint32_t v, uint32_t k)
{
    for (; k; k--, v >>= 8)
        pl_b(s, v);
}

/* the running patch's layout fingerprint: FNV-1a over its module count and each module's type, 0 made 1 */
static uint32_t pl_layout(void)
{
    pl_out_t s = { 0, 0, 0, PT_FNV0 };
    uint32_t m, n = (uint32_t)eng_nmodules();
    pl_b(&s, n);
    for (m = 0; m < n; m++)
        pl_b(&s, (uint32_t)eng_type(m) & 0x7Fu);
    return s.h ? s.h : 1u;
}

/* the length of pattern p on module m's track: its own, else the track's (pattern 1 has none) */
static __attribute__((noinline)) uint32_t pl_len(uint32_t m, uint32_t p)   /* (one copy: called from 8 places) */
{
    int l = p ? eng_pattern_len(m, p) : 0;
    return l > 0 ? (uint32_t)l : (uint32_t)clampi(round_q16(eng_get_param(m, STEPS_P_LEN)), 1, TRACK_STEPS);
}
/* the rate of pattern p on module m's track (a STEPS_RATES index): its own, else the track's (pattern 1 has none) */
static uint32_t pl_rate(uint32_t m, uint32_t p)
{
    int r = p ? eng_pattern_rate(m, p) : -1;
    return r >= 0 ? (uint32_t)r : (uint32_t)round_q16(eng_get_param(m, STEPS_P_RATE));   /* (a choice row: 0..8) */
}
/* the swing level (engine.h ENG_SWINGS) of pattern p on module m's track: its own, else the track's nearest (pattern 1
 * has none) */
static uint32_t pl_swing(uint32_t m, uint32_t p)
{
    uint32_t s = (uint32_t)eng_pattern_rt(m, p) >> 4;
    return s != 15u ? s : eng_swing_level(eng_get_param(m, STEPS_P_SWING));
}
/* PATTERN_OP_SHAPE's hash for pattern p of module m: its own length (0 the track's) | its own rate << 8 | its own swing
 * level << 12 (15 each: the track's) | its SWING NOTE is 8THS << 16 (#1930: its own with its own swing) */
static uint32_t pl_shape_word(uint32_t m, uint32_t p)
{
    return (uint32_t)eng_pattern_len(m, p) | (uint32_t)eng_pattern_rt(m, p) << 8 | (uint32_t)eng_swing8(m, p) << 16;
}
/* before track m's length, rate, swing or SWING NOTE changes (a double, halve or load of pattern 1, K1..K3 and SEQ + K3 on
 * the SEQ page): its patterns 2..64 on the track's length get L as their own (L 0: not), those on the track's rate get R
 * and those on the track's swing level S (15: not), with the track's SWING NOTE (eng_pattern_shape), so they play as
 * before (D-838, #1892, #1898, #1930). The patterns that got one (bit q) */
static uint64_t pl_pin(uint32_t m, uint32_t L, uint32_t R, uint32_t S)
{
    uint64_t pin = 0;
    uint32_t q, l, b, c;
    for (q = 1; q < ENG_PATTERNS; q++)
        if (eng_pattern_has(m, q)) {
            l = (uint32_t)eng_pattern_len(m, q);
            b = (uint32_t)eng_pattern_rt(m, q);
            c = ((b & 15u) == 15u ? R : b & 15u) | ((b >> 4) == 15u ? S : b >> 4) << 4;
            if ((l || !L) && c == b)
                continue;
            (void)eng_pattern_shape(m, q, l ? l : L, c);
            pin |= (uint64_t)1u << q;
        }
    return pin;
}
/* patterns (bit q of pin) of module m's track got their own length, rate or swing (K1..K3 on the SEQ page, pl_pin): the
 * binary and the editor follow (PATTERN_OP_SHAPE) */
static void pl_shapes_now(uint32_t m, uint64_t pin)
{
    uint32_t q;
    m1_patch_patterns();
    for (q = 1; q < ENG_PATTERNS; q++)
        if (pin >> q & 1u)
            m1_pattern_op_now(PATTERN_OP_SHAPE, q, m, pl_shape_word(m, q));
}

/* a track's entry: n (ENG_COUNT_ESC), len (with the short words bit), rate, the words */
static void pl_words(pl_out_t *s, const uint32_t *w, uint32_t n, uint32_t len, uint32_t rate)
{
    uint32_t j, sh = (uint32_t)eng_notes_short(w, n);
    if (n >= ENG_COUNT_ESC)
        pl_b(s, ENG_COUNT_ESC);
    pl_b(s, n >= ENG_COUNT_ESC ? n - ENG_COUNT_ESC : n);
    pl_b(s, len | (sh ? 0x80u : 0u));
    pl_b(s, rate);
    for (j = 0; j < n; j++)
        if (sh)
            pl_w(s, NW_AT(w[j]) | (NW_LEN(w[j]) - 1u) << 4 | NW_NOTE(w[j]) << 8 | (NW_VEL(w[j]) == ACCENT_VEL ? 0x8000u : 0u), 2);
        else
            pl_w(s, w[j], 4);
}

/* track t's module: mods[t], or with mods 0 the t-th Steps module */
static uint32_t pl_mod(const uint8_t *mods, uint32_t t) { return mods ? mods[t] : (uint32_t)eng_steps_module(t); }
/* a lock's module byte in a payload whose locks name modules by their place in mem[0 .. nm) (a device's members, a
 * preset's pattern: D-1677), mem 0: as it is; 0xFF a module mem has not got (the lock left out) */
static uint32_t pl_lock_mod(uint32_t m, const uint8_t *mem, uint32_t nm)
{
    uint32_t k;
    if (!mem)
        return m;
    for (k = 0; k < nm && mem[k] != m; k++)
        ;
    return k < nm ? k : 0xFFu;
}
/* Map the lock list to the preset's members in place. Only retained points count towards version 5. */
static uint32_t pl_locks_kept(uint32_t m, uint32_t p, uint8_t *lk, const uint8_t *mem, uint32_t nm, uint32_t *flags)
{
    int c = eng_locks_list(m, p, lk, 7u * ENG_PAT_LOCKS);
    uint32_t kept = 0;
    for (; c > 0; c--, lk += 7) {
        lk[1] = (uint8_t)pl_lock_mod(lk[1], mem, nm);
        if (lk[1] != 0xFFu) {
            *flags |= lk[0];
            kept++;
        }
    }
    return kept;
}

/* pattern p of the tracks mods[0 .. nt) (mods 0: the patch's Steps tracks) as a payload, its layout word `layout` when it
 * has locks (pl_encode: pl_layout; a preset's pattern: its instrument's structure), the locks' modules by mem (pl_lock_mod).
 * old: as firmware before 1.43 wrote it (version 1 or 2, len 0 for a pattern on its track's length, pattern 1 always, the
 * rate alone), what an entry stored then hashes to (#1892). Motion never has a legacy encoding. */
static void pl_encode_on(uint32_t p, const uint8_t *mods, uint32_t nt, uint32_t layout, const uint8_t *mem, uint32_t nm,
                         uint32_t old, pl_out_t *s)
{
    uint32_t t, k, T = 1, L = 0, m, v = 1, c, j, m8 = 0, flags = 0;
    int r;
    const uint32_t *w;
    uint8_t lk[7u * ENG_PAT_LOCKS];
    for (t = 0; t < nt; t++) {
        m = pl_mod(mods, t);
        if (eng_pattern_has(m, p)) {
            T = t + 1u;
            v = eng_pattern_notes(m, p, &w) > (int)ENG_NOTES_1_26 ? 2u : v;   /* (version 2 only for a wide one, #1292) */
            m8 |= (uint32_t)eng_swing8(m, p) << t;   /* (version 4: the tracks that play 8THS, #1930) */
        }
        L += pl_locks_kept(m, p, lk, mem, nm, &flags) != 0u;
    }
    if (flags & 0x80u) {
        old = 0;
        v = 5u;
    } else if (!old)
        v = m8 ? 4u : 3u;
    pl_b(s, v);
    pl_w(s, L ? layout : 0u, 4);
    pl_b(s, T);
    if (v >= 4u)
        pl_w(s, m8, 2);
    for (t = 0; t < T; t++) {
        m = t < nt ? pl_mod(mods, t) : 0u;
        if (t >= nt || !eng_pattern_has(m, p)) {
            pl_b(s, 0xFFu);
            continue;
        }
        c = (uint32_t)eng_pattern_notes(m, p, &w);
        r = p ? eng_pattern_rate(m, p) : -1;
        pl_words(s, w, c, old ? (p ? (uint32_t)eng_pattern_len(m, p) : 0u) : pl_len(m, p),
                 old ? (r < 0 ? 0xFFu : (uint32_t)r) : ENG_RT(pl_rate(m, p), pl_swing(m, p)));
    }
    pl_b(s, L);
    for (t = 0; t < nt && L; t++) {
        if (!(c = pl_locks_kept(pl_mod(mods, t), p, lk, mem, nm, &flags)))
            continue;
        L--;
        pl_b(s, t);
        pl_b(s, c);
        for (j = 0; c; j += 7u) {
            if (lk[j + 1u] == 0xFFu)
                continue;
            for (k = 0; k < 7u; k++)
                pl_b(s, lk[j + k]);
            c--;
        }
    }
}
/* pattern p of the running patch as a payload (old: pl_encode_on's) */
static void pl_encode(uint32_t p, pl_out_t *s)
{
    pl_encode_on(p, 0, (uint32_t)eng_steps_count(), pl_layout(), 0, 0, 0, s);
}
static uint32_t pl_hash_of(uint32_t p)
{
    pl_out_t s = { 0, 0, 0, PT_FNV0 };
    pl_encode(p, &s);
    return s.h;
}

/* a slot's patch binary that boot moves into the store (main.c bank_patterns, #1202): it holds patterns 2..64 of its own
 * (format 48's patterns section names a track: a binary of 1.25 or before, or one an older editor wrote) */
static int pl_slot_due(const uint8_t *b, uint32_t len)
{
    uint32_t at = len >= 8u && b[1] >= 48u && (b[7] & ENG_FLAG_PATTERNS) ? eng_section_at(b, len, ENG_SEC_PATTERNS) : 0u;
    return at && at + 2u < len && b[at + 2u] != 0u;
}

/* stored pattern id (a user entry) into buf (cap bytes), its record in *in: 0, -1 none */
static int pl_read(uint32_t id, uint8_t *buf, uint32_t cap, pt_info_t *in)
{
    return id <= PT_ID_MAX && !pt_read(id, buf, cap, in) ? 0 : -1;
}

/* where a payload's first track entry starts: after T, from version 4 after its 8THS mask (#1930) */
#define PL_FIRST(b) ((b)[0] >= 4u ? 8u : 6u)
/* a payload's framing: its tracks' entries and locks in range, its bytes used exactly: 0 ok. Version 1 holds at most
 * ENG_NOTES_1_26 words a track, later ones TRACK_NOTES_MAX. Only version 5 motion (step bit 7) may use the outgoing
 * flag (step bit 6) and eighth-step phase (parameter bits 5..7). */
static int pl_check(const uint8_t *b, uint32_t len)
{
    uint32_t at, T, k, n, c, last = 0, w;
    if (len < 7u || !b[0] || b[0] > 5u || !(T = b[5]))
        return -1;
    at = PL_FIRST(b);
    for (k = 0; k < T; k++) {
        if (at >= len)
            return -1;
        if (b[at] == 0xFFu) {
            at++;
            continue;
        }
        if (at + 1u >= len)
            return -1;
        n = eng_count_at(b, at, &w);
        at += w;
        if (n > (b[0] >= 2u ? TRACK_NOTES_MAX : ENG_NOTES_1_26) || at + 2u > len || (b[at] & 0x7Fu) > TRACK_STEPS || ((b[at + 1u] + 1u) & 15u) > 9u)
            return -1;
        at += 2u + n * ((b[at] & 0x80u) ? 2u : 4u);
    }
    if (at >= len)
        return -1;
    n = b[at++];
    for (k = 0; k < n; k++) {
        if (at + 2u > len || b[at] >= T || (k && b[at] <= last) || !(c = b[at + 1u]) || c > ENG_PAT_LOCKS)
            return -1;
        last = b[at];
        for (at += 2u; c; c--, at += 7u)
            if (at + 7u > len || (b[at] & 0x80u ? b[0] != 5u : b[at] >= TRACK_STEPS || b[at + 2u] >= 32u))
                return -1;
    }
    return at == len ? 0 : -1;
}

/* the extras (ENG_ROW_MORE) of the running patch's first page row on module m's parameter j, 0 none: what a lock on it
 * also sets, as the SEQ page's lock entry takes them (seq_ui.c seq_lock_turn, pages_ui.c row_more) */
static const uint8_t *pl_row_more(uint32_t m, uint32_t j)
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
                if (mod == m && (par & ~ENG_ROW_MORE) == (j & 31u))
                    return b + at;
                at = eng_row_more_end(b, len, at, 0x80u);
            }
        }
    }
    return 0;
}

/* the length a pattern loaded off the store plays on a track of trk steps (pattern-store.ts loadedLength, #1892): the
 * payload's len, else (an entry from before 1.43, len 0: it was on its track's length) the track's, made longer to the
 * end of the last 16-step page a note starts on when one starts past it */
static uint32_t pl_load_len(uint32_t m, uint32_t p, uint32_t len, uint32_t trk)
{
    const uint32_t *w;
    uint32_t j, last = 0, any = 0, n = len ? 0u : (uint32_t)eng_pattern_notes(m, p, &w);
    for (j = 0; j < n; j++)
        if (NW_VEL(w[j]) && NW_AT(w[j]) >= last) {
            last = NW_AT(w[j]);
            any = 1;
        }
    return len ? len : !any || last < trk ? trk : (last / 16u + 1u) * 16u;
}

/* the tracks' entries of a checked payload into pattern p (pl_apply's first half): each track (mods[t], mods 0: the patch's
 * Steps tracks; nt of them) gets its entry's notes (and for p >= 1 its length, rate, swing and SWING NOTE, no own one where
 * it is the track's: a swing with its SWING NOTE, #1930); a track without one no longer has p (pattern 1: no notes). *at:
 * from the first entry to the locks' count; *got: the tracks that had an entry (bit t). shape (a load off the store,
 * pl_load_entry; 0 otherwise): each track's entry's length at 2t (bit 7: it plays 8THS; 0xFF no entry) and rate byte at
 * 2t + 1, for pl_load_shape. 0 done, -2 no room for all the notes */
static int pl_apply_notes(uint32_t p, const uint8_t *mods, uint32_t nt, const uint8_t *b, uint32_t *at, uint32_t *got,
                          uint8_t *shape)
{
    uint32_t w[TRACK_NOTES_MAX];
    uint32_t T = b[5], t, n, j, sh, m, c, L, R, S, N, trk, m8 = b[0] >= 4u ? (uint32_t)b[6] | (uint32_t)b[7] << 8 : 0u;
    int rc = 0;
    *got = 0;
    for (t = 0; t < T || t < nt; t++) {
        m = t < nt ? pl_mod(mods, t) : 0u;
        n = t < T && b[*at] != 0xFFu ? eng_count_at(b, *at, &c) : 0xFFu;
        *at += t < T ? (n == 0xFFu ? 1u : c) : 0u;
        if (shape && t < nt) {
            shape[2u * t] = 0xFFu;
            shape[2u * t + 1u] = 0xFFu;
        }
        if (n == 0xFFu) {
            if (t < nt && p)
                eng_pattern_drop(m, p);
            else if (t < nt)
                (void)eng_pattern_put_notes(m, 0, w, 0);
            continue;
        }
        sh = b[*at] & 0x80u;
        for (j = 0; j < n; j++) {
            const uint8_t *x = b + *at + 2u + j * (sh ? 2u : 4u);
            uint32_t v = sh ? (uint32_t)x[0] | (uint32_t)x[1] << 8 : (uint32_t)rd32(x);
            w[j] = sh ? NW(v & 15u, ((v >> 4) & 15u) + 1u, (v >> 8) & 127u, (v & 0x8000u) ? ACCENT_VEL : STEP_VEL, 0u) : v;
        }
        if (t < nt) {
            trk = pl_len(m, 0);
            L = b[*at] & 0x7Fu;
            R = b[*at + 1u];
            S = ENG_RT_SWING(R);
            N = m8 >> t & 1u;
            if (shape) {
                shape[2u * t] = (uint8_t)(L | N << 7);
                shape[2u * t + 1u] = (uint8_t)R;
            }
            if (!eng_pattern_put_notes(m, p, w, n))
                rc = -2;
            else if (p) {                        /* (a rate, or a swing level with its SWING NOTE, that is the track's:
                                                  * none of its own) */
                S = S != 15u && (S != pl_swing(m, 0) || N != (uint32_t)eng_swing8(m, 0)) ? S : 15u;
                (void)eng_pattern_shape(m, p, L == trk ? 0u : L, ((R & 15u) == pl_rate(m, 0) ? 15u : R & 15u) | S << 4);
                if (S != 15u)
                    (void)eng_swing8_set(m, p, N);
            }
        }
        *got |= t < 32u ? 1u << t : 0u;
        *at += 2u + n * (sh ? 2u : 4u);
    }
    return rc;
}

/* Move whole seven-byte records. Only step comparisons strip the flags, never a call into the engine. */
static void pl_drop_locks(uint32_t m, uint32_t p, uint8_t *lk, uint32_t lo, uint32_t hi)
{
    int c = eng_locks_list(m, p, lk, 7u * ENG_PAT_LOCKS);
    for (; c > 0; c--, lk += 7)
        if (NW_AT(lk[0]) - lo < hi - lo)
            (void)eng_lock_drop(m, p, lk[0], lk[1], lk[2]);
}
/* A payload may need to recreate the row. A copy on the same track already has it. */
static int pl_restore_lock(uint32_t m, uint32_t p, const uint8_t *x, uint32_t mod)
{
    return eng_lock_set(m, p, x[0], mod, x[2], pl_row_more(mod, x[2]), rd32(x + 3), 1);
}
static int pl_copy_lock(uint32_t m, uint32_t p, const uint8_t *x, uint32_t shift)
{
    return eng_lock_set(m, p, x[0] + shift, x[1], x[2], 0, rd32(x + 3), 1) == 0;
}

/* a payload loaded into pattern p of the tracks mods[0 .. nt) (mods 0: the patch's Steps tracks) (pattern-store.ts
 * applyPayload): each track gets the payload's entry for it (pl_apply_notes, shape its). p's locks on those tracks are
 * replaced, by the payload's only when its layout word is `layout`, their modules by mem (pl_lock_mod). 0 done, 1 done
 * with the locks left out (another layout), -1 malformed or incompatible, -2 no room for all of it */
static int pl_apply_on(uint32_t p, const uint8_t *mods, uint32_t nt, uint32_t layout, const uint8_t *mem, uint32_t nm,
                       const uint8_t *b, uint32_t len, uint8_t *shape)
{
    uint32_t at, t, n, j, k, c, m, got, mod;
    int rc;
    /* A store or preset load must be able to save the motion before it replaces anything. A patch's own
     * links (no shape or mods) are resolved without changing the binary under m1_pat_load's cursor. */
    if (pl_check(b, len) || ((shape || mods) && b[0] == 5u && (uint32_t)rd32(b + 1) == layout && !m1_motion_ready()))
        return -1;
    at = PL_FIRST(b);
    rc = pl_apply_notes(p, mods, nt, b, &at, &got, shape);
    if (mods)                                         /* (those tracks' locks of p go, one at a time: the others stay) */
        for (t = 0; t < nt; t++) {
            uint8_t lk[7u * ENG_PAT_LOCKS];
            pl_drop_locks(mods[t], p, lk, 0, TRACK_STEPS);
        }
    else
        eng_locks_clear(p);
    n = b[at++];
    if (n && (uint32_t)rd32(b + 1) != layout)
        return rc ? rc : 1;
    for (k = 0; k < n; k++, at += 2u + 7u * c) {
        t = b[at];
        c = b[at + 1u];
        m = t < nt ? pl_mod(mods, t) : 0u;
        for (j = 0; t < nt && (got >> t & 1u) && j < c; j++) {
            const uint8_t *x = b + at + 2u + 7u * j;
            if (mem && x[1] >= nm)
                continue;
            mod = mem ? mem[x[1]] : x[1];
            if (pl_restore_lock(m, p, x, mod) < 0)
                rc = -2;
        }
    }
    return rc;
}
/* a payload loaded into pattern p of the running patch (pl_apply_on over all its Steps tracks, the locks in its layout) */
static int pl_apply(uint32_t p, const uint8_t *b, uint32_t len)
{
    return pl_apply_on(p, 0, (uint32_t)eng_steps_count(), pl_layout(), 0, 0, b, len, 0);
}

/* ---- the running patch's links */

/* the notes, patterns and locks into the binary after a link changed (the clean ones out, the others in) */
static void pl_rewrite(void)
{
    (void)m1_patch_locks();
    m1_patch_patterns();
    (void)m1_steps_sec(ENG_SEC_NOTES);
    m1_edited = 1;
}

/* pattern p of the running patch has notes or a length of its own on some track; pattern 1 (#1292): notes or P-locks
 * on some track (an empty pattern 1 needs no stored entry) */
static int pl_has(uint32_t p)
{
    uint32_t t, m;
    const uint32_t *w;
    for (t = 0; t < (uint32_t)eng_steps_count(); t++) {
        m = (uint32_t)eng_steps_module(t);
        if (p ? eng_pattern_has(m, p) : eng_pattern_notes(m, 0, &w) > 0 || eng_locks_list(m, 0, 0, 0) > 0)
            return 1;
    }
    return 0;
}

/* proto.c m1_set_current: the links of the patch just loaded (m1_cur, the engine has it). A linked pattern no track has
 * comes from the store (none there, no store, or not a user entry's id: it stays absent, the link stays); one with inline
 * content is an edited copy, dirty unless it equals the stored one. The user entries are found in one walk over the
 * store (pt_find_many) */
static void m1_pat_load(void)
{
    uint16_t ids[ENG_PATTERNS];
    int32_t at[ENG_PATTERNS];
    uint32_t hash[ENG_PATTERNS], n, k, p, id;
    const uint8_t *e = pl_links(&n);
    pt_info_t in;
    int rc;
    for (p = 0; p < ENG_PATTERNS; p++)
        pl_hash[p] = 0;
    pl_priv = 0;
    for (k = 0; k < n && k < ENG_PATTERNS; k++)
        ids[k] = (uint16_t)(((uint32_t)e[3u * k + 1u] | (uint32_t)e[3u * k + 2u] << 8) <= PT_ID_MAX
                            ? (uint32_t)e[3u * k + 1u] | (uint32_t)e[3u * k + 2u] << 8 : 0u);
    pt_find_many(ids, k, at, hash);
    for (k = 0; k < n && k < ENG_PATTERNS; k++, e += 3) {
        p = e[0];
        id = (uint32_t)e[1] | (uint32_t)e[2] << 8;
        if (pl_has(p)) {                              /* (an edited copy) */
            pl_hash[p] = id > PT_ID_MAX || at[k] < 0 ? 0u : hash[k];
            continue;
        }
        rc = id > PT_ID_MAX || at[k] < 0 ? -1 : pt_read_at((uint32_t)at[k], m1_up, sizeof m1_up, &in);
        if (!rc)
            (void)pl_apply(p, m1_up, in.len);
        pl_hash[p] = pl_hash_of(p);                   /* (as this patch has it: clean until it is edited) */
    }
}

/* proto.c: the clean linked patterns (bit p) */
static uint64_t m1_pat_clean(void)
{
    uint64_t c = 0;
    uint32_t n, k;
    const uint8_t *e = pl_links(&n);
    for (k = 0; k < n; k++, e += 3)
        if (pl_hash_of(e[0]) == pl_hash[e[0]])
            c |= (uint64_t)1u << e[0];
    return c;
}
/* proto.c m1_track_back (#1292): an edit the binary had no room for while pattern 1 is a clean link (the binary leaves it
 * out): pattern 1 back from its stored entry (read into m1_up after a marked edit's bytes, pl_mark), which held every
 * track's pattern 1 as it was. 1 done, 0 pattern 1 is not linked or its entry cannot be read */
static int m1_pat_back(uint32_t mod)
{
    uint32_t id = pl_link(0), at = pl_marked ? pl_marked->held : 0u;
    pt_info_t in;
    (void)mod;
    if (!id || pl_read(id, m1_up + at, sizeof m1_up - at, &in) || pl_apply(0, m1_up + at, in.len) < 0)
        return 0;
    pl_hash[0] = pl_hash_of(0);
    return 1;
}

/* ---- every pattern 2..64 in the store (#1202): SAVE, the binary's room (#1199), the entries no patch links */

/* the name a pattern gets in the store: its patch's (in capitals, at most 12 characters) and its number, `909 KIT P03` */
static void pl_name(char *out, const char *patch, uint32_t p)
{
    uint32_t n = 0;
    for (; patch && *patch && n < PT_NAME - 4u; patch++)
        if (*patch >= 32 && *patch < 127 && (*patch != ' ' || n))
            out[n++] = *patch >= 'a' && *patch <= 'z' ? (char)(*patch - ('a' - 'A')) : *patch;
    while (n && out[n - 1u] == ' ')
        n--;
    if (n)
        out[n++] = ' ';
    out[n++] = 'P';
    out[n++] = (char)('0' + (p + 1u) / 10u);
    out[n++] = (char)('0' + (p + 1u) % 10u);
    out[n] = 0;
}

/* the running patch's links become ids (ids[p], pattern p 0..63; 0 none; a link of pattern 1 makes the binary ENG_WIDE,
 * #1292): the notes, patterns and locks sections without the clean ones first (a pattern whose bytes hash to
 * pl_hash[p]), then the links section, only when the binary holds all four (the ones that shrink written first). 1 done;
 * 0 not (nothing changed) */
static int pl_relink_room(const uint16_t *ids, uint32_t reserve)
{
    uint8_t s[1u + 3u * ENG_PATTERNS];
    uint32_t p, o = 0, at, old, fmt = m1_cur[1], k, pass;
    uint64_t omit = 0;
    int32_t d = 0, c[4];
    if (ids[0] && eng_widen(m1_cur, &m1_cur_len, M1_PATCH_MAX))
        return 0;
    if (!(at = eng_links_at(m1_cur, m1_cur_len))) {
        eng_narrow(m1_cur, &m1_cur_len, fmt);
        return 0;
    }
    for (p = 0; p < ENG_PATTERNS; p++) {
        if (!ids[p])
            continue;
        s[1u + 3u * o] = (uint8_t)p;
        s[2u + 3u * o] = (uint8_t)ids[p];
        s[3u + 3u * o++] = (uint8_t)(ids[p] >> 8);
        if (pl_hash_of(p) == pl_hash[p])
            omit |= (uint64_t)1u << p;
    }
    s[0] = (uint8_t)o;
    old = (m1_cur[7] & ENG_FLAG_LINKS) ? eng_links_end(m1_cur, m1_cur_len, at) - at : 0u;
    c[0] = m1_steps_cost(ENG_SEC_NOTES, omit);
    c[1] = m1_steps_cost(ENG_SEC_PATTERNS, omit);
    c[2] = m1_steps_cost(ENG_SEC_LOCKS, omit);
    c[3] = (int32_t)(o ? 1u + 3u * o : 0u) - (int32_t)old;
    for (k = 0; k < 4u; k++)
        d += c[k];
    if ((o && m1_cur[1] < ENG_COUNTED) || (int32_t)(m1_cur_len + reserve) + d > (int32_t)sizeof m1_cur) {
        eng_narrow(m1_cur, &m1_cur_len, fmt);
        return 0;
    }
    for (pass = 0; pass < 2u; pass++)
        for (k = 0; k < 4u; k++)
            if ((c[k] > 0) == (pass == 1u)) {
                if (k < 3u)
                    (void)m1_steps_write(k == 0u ? ENG_SEC_NOTES : k == 1u ? ENG_SEC_PATTERNS : ENG_SEC_LOCKS, omit);
                else
                    (void)m1_patch_links(s, o ? 1u + 3u * o : 0u);
            }
    return 1;
}

static int pl_relink(const uint16_t *ids) { return pl_relink_room(ids, 0); }

/* the running patch's links by pattern into ids (0 none) */
static void pl_ids(uint16_t *ids)
{
    uint32_t n, k;
    const uint8_t *e = pl_links(&n);
    for (k = 0; k < ENG_PATTERNS; k++)
        ids[k] = 0;
    for (k = 0; k < n; k++, e += 3)
        if (e[0] < ENG_PATTERNS)
            ids[e[0]] = (uint16_t)((uint32_t)e[1] | (uint32_t)e[2] << 8);
}

/* bit p: the user entry pattern p links (ids[p]) is linked by another pattern of this patch, or by a saved slot other than
 * self (each slot's bytes read into sl_buf) */
static uint64_t pl_shared(const uint16_t *ids, uint32_t self)
{
    sl_hdr_t h;
    uint64_t m = 0;
    uint32_t s, k, p, q, at, id;
    for (p = 0; p < ENG_PATTERNS; p++)
        for (q = 0; ids[p] && q < ENG_PATTERNS; q++)
            if (q != p && ids[q] == ids[p])
                m |= (uint64_t)1u << p;
    for (s = 0; s < bank_slots; s++) {
        if (s == self || sl_head(s, &h, 1) || !(sl_buf[7] & ENG_FLAG_LINKS) || !(at = eng_links_at(sl_buf, h.len)))
            continue;
        for (k = 0; k < sl_buf[at]; k++) {
            id = (uint32_t)sl_buf[at + 2u + 3u * k] | (uint32_t)sl_buf[at + 3u + 3u * k] << 8;
            for (p = 0; p < ENG_PATTERNS; p++)
                if (ids[p] == id)
                    m |= (uint64_t)1u << p;
        }
    }
    return m;
}

/* pattern p into the store for SAVE: over user entry *id (0 none; one that is gone or a kept copy: a new one instead),
 * else into a new entry named after the patch (`patch`, pl_name); its payload hash in *h. 0 done (*id the entry), else
 * pt_put's error */
static int pl_put(uint32_t p, uint32_t *id, const char *patch, uint32_t *h)
{
    char name[PT_NAME + 1u];
    pl_out_t s = { m1_up, sizeof m1_up, 0, PT_FNV0 };
    pt_info_t in;
    int rc;
    pl_encode(p, &s);
    rc = *id && !pt_stat(*id, &in) ? pt_put(id, in.name, m1_up, s.n, 0) : -4;   /* (-4 too over a kept copy) */
    if (rc == -4) {
        *id = 0;
        pl_name(name, patch, p);
        rc = pt_put(id, name, m1_up, s.n, 0);
    }
    *h = s.h;
    return rc;
}
/* SAVE (main.c m1_store, before the running patch goes into slot self; main.c's boot for each slot that holds patterns
 * 2..64 in its binary, #1202): every pattern 2..64 the running patch has goes to the
 * store and the patch links it, so the slot keeps pattern 1, the songs and the links. A pattern whose link to a user
 * entry is clean keeps it. Any other takes an entry whose bytes are the same (by hash
 * and length: shared), else is written over the user entry it links when no other slot and no other pattern of this
 * patch links that one, else into a new entry named after the patch (`patch`, pl_name): an edited shared pattern splits
 * off its own copy. A link to a pattern no track has goes (one this FM-1 cannot resolve stays). The store full (or a
 * pattern larger than an entry, or the ids used up): that pattern stays in the binary. Pattern 1 linked (#1292, the
 * binary had no room for it) comes back inline when the binary can hold it now (an empty one always); else it keeps a
 * clean link, or goes to the store as a pattern 2..64 does. 0 done, -2 some pattern stayed in the binary, -3 the binary
 * could not take the links (it is as it was) */
static int pl_commit(const char *patch, uint32_t self)
{
    uint16_t ids[ENG_PATTERNS], uids[ENG_PATTERNS];
    int32_t at[ENG_PATTERNS];
    uint32_t hash[ENG_PATTERNS], want[ENG_PATTERNS], len[ENG_PATTERNS], keep[ENG_PATTERNS], p, loc, id, full = 0, h;
    uint64_t need = 0, shared = 0, done = 0, known = 0;
    pt_hdr_t r;
    pl_out_t s;
    int ok;
    if (!pt_on)
        return 0;
    pl_ids(ids);
    for (p = 0; p < ENG_PATTERNS; p++) {
        uids[p] = ids[p] <= PT_ID_MAX ? ids[p] : 0u;
        keep[p] = pl_hash[p];
    }
    pt_find_many(uids, ENG_PATTERNS, at, hash);
    for (p = 1; p < ENG_PATTERNS; p++) {
        if (!pl_has(p)) {                             /* (a link this FM-1 cannot resolve stays, as at load) */
            if (!ids[p] || (ids[p] <= PT_ID_MAX && at[p] >= 0))
                ids[p] = 0;
            continue;
        }
        s = (pl_out_t){ 0, 0, 0, PT_FNV0 };
        pl_encode(p, &s);
        if (ids[p] && ids[p] <= PT_ID_MAX && at[p] >= 0 && (s.h == pl_hash[p] || s.h == hash[p])) {
            pl_hash[p] = s.h;                         /* (clean: the link stays) */
            continue;
        }
        if (s.n > PT_MAX) {
            full = 1;
            continue;
        }
        want[p] = s.h;
        len[p] = s.n;
        need |= (uint64_t)1u << p;
    }
    for (loc = 0; need && !pt_iter(&loc, &r); loc += pt_size(r.len))   /* (an entry with the same bytes: one walk; a kept
                                                                         * copy stays unlinked) */
        for (p = 1; r.magic == PT_MAGIC && p < ENG_PATTERNS; p++)
            if ((need >> p & 1u) && !(done >> p & 1u) && r.hash == want[p] && r.len == len[p]) {
                ids[p] = r.id;
                pl_hash[p] = want[p];
                done |= (uint64_t)1u << p;
            }
    for (p = 1; p < ENG_PATTERNS; p++) {
        uint32_t q;
        if (!(need >> p & 1u) || (done >> p & 1u))
            continue;
        for (q = 1; q < p && !((done >> q & 1u) && want[q] == want[p] && len[q] == len[p] && (need >> q & 1u)); q++)
            ;
        if (q < p) {                                  /* (alike a pattern this SAVE stored: the same entry) */
            ids[p] = ids[q];
            pl_hash[p] = want[p];
            done |= (uint64_t)1u << p;
            continue;
        }
        id = ids[p] <= PT_ID_MAX && at[p] >= 0 ? ids[p] : 0u;
        if (id && !known) {
            shared = pl_shared(ids, self);
            known = 1;
        }
        if (id && (shared >> p & 1u))
            id = 0;
        if (pl_put(p, &id, patch, &h)) {
            full = 1;                                 /* (it stays in the binary, as an edited copy of its link if any) */
            continue;
        }
        ids[p] = (uint16_t)id;
        pl_hash[p] = h;
        done |= (uint64_t)1u << p;
    }
    ok = 0;
    if ((id = ids[0]) != 0) {                         /* pattern 1 (#1292): inline again when the binary holds it */
        ids[0] = 0;
        if (!(ok = pl_relink(ids)) && pl_has(0)) {
            ids[0] = (uint16_t)id;
            s = (pl_out_t){ 0, 0, 0, PT_FNV0 };
            pl_encode(0, &s);
            if (id <= PT_ID_MAX && at[0] >= 0 && (s.h == pl_hash[0] || s.h == hash[0])) {
                pl_hash[0] = s.h;                     /* (clean: the link stays) */
            } else {
                id = id <= PT_ID_MAX && at[0] >= 0 && !((known ? shared : pl_shared(ids, self)) & 1u) ? id : 0u;
                if (s.n > PT_MAX || pl_put(0, &id, patch, &h)) {
                    full = 1;                         /* (inline, as an edited copy of its link) */
                } else {
                    ids[0] = (uint16_t)id;
                    pl_hash[0] = h;
                    done |= 1u;
                }
            }
        } else if (ok) {
            done |= 1u;                               /* (the editor hears that it is inline: no link) */
        }
    }
    if (!ok && !pl_relink(ids)) {                     /* (the entries it wrote go at the next tidy-up, pl_gc) */
        for (p = 0; p < ENG_PATTERNS; p++)
            pl_hash[p] = keep[p];
        return -3;
    }
    for (p = 0; p < ENG_PATTERNS; p++)
        if (done >> p & 1u)
            m1_pat_link_now(p, ids[p], ids[p] ? pl_hash[p] : 0u);
    pl_priv = 0;
    return full ? -2 : 0;
}

/* proto.c m1_steps_sec (#1199): the binary cannot hold its patterns and P-locks. Each pattern from..64 it holds (from 1:
 * 2..64; 0: pattern 1 too, which the binary must be able to be ENG_WIDE for, #1292) goes to the store, in an entry of its
 * own that only the running patch links (pl_priv: written over at the next spill), named after the patch, so the slot's
 * links and the other patches' patterns stay as they are until SAVE (pl_commit takes these entries as they are). Then the
 * sections without them and the links (pl_relink). Each payload is made in m1_up after the bytes a marked edit keeps
 * there (pl_mark; one that does not fit after them stays, as one past PT_MAX does), and the editor hears the new links at
 * once, or a marked edit's at its end (pl_unmark). 1 some went, 0 none (no store, the store full, or the binary still
 * cannot hold the links) */
static int pl_spill(uint32_t from, uint32_t at, uint32_t replace, uint32_t reserve)
{
    uint16_t ids[ENG_PATTERNS];
    uint32_t keep[ENG_PATTERNS], p, id;
    uint64_t moved = 0;
    char name[PT_NAME + 1u];
    pl_out_t s;
    int rc;
    if (!pt_on)
        return 0;
    pl_ids(ids);
    if (replace < ENG_PATTERNS)
        ids[replace] = 0;                             /* (a copy gets no old link, even when its new content is identical) */
    for (p = from; p < ENG_PATTERNS; p++) {
        keep[p] = pl_hash[p];
        if (!pl_has(p) || (!p && !m1_can_wide()))
            continue;
        s = (pl_out_t){ m1_up + at, sizeof m1_up - at, 0, PT_FNV0 };
        pl_encode(p, &s);
        if ((ids[p] && s.h == pl_hash[p]) || s.n > PT_MAX || s.n > s.cap)
            continue;
        id = replace == ENG_PATTERNS && (pl_priv >> p & 1u) && ids[p] <= PT_ID_MAX ? ids[p] : 0u;
        pl_name(name, m1_patch_name(), p);
        rc = pt_put(&id, name, m1_up + at, s.n, 0);
        if (rc == -4) {
            id = 0;
            rc = pt_put(&id, name, m1_up + at, s.n, 0);
        }
        if (rc)
            continue;
        ids[p] = (uint16_t)id;
        pl_hash[p] = s.h;
        moved |= (uint64_t)1u << p;
    }
    if (!moved)
        return 0;
    if (!pl_relink_room(ids, reserve)) {              /* (the entries it wrote go at the next tidy-up, pl_gc) */
        for (p = from; p < ENG_PATTERNS; p++)
            pl_hash[p] = keep[p];
        return 0;
    }
    pl_priv |= moved;
    m1_edited = 1;
    if (pl_marked)
        pl_marked->moved |= moved;
    else
        for (p = from; p < ENG_PATTERNS; p++)
            if (p != replace && (moved >> p & 1u))     /* (seq_copy_to sends the new destination link after PATTERN_OP) */
                m1_pat_link_now(p, ids[p], pl_hash[p]);
    return 1;
}

static int m1_pat_spill(uint32_t from)
{
    return pl_spill(from, pl_marked ? pl_marked->held : 0u, ENG_PATTERNS, 0);
}

/* an edit the binary may refuse after m1_pat_spill ran (pl_double, pl_halve) begins: the links, their hashes,
 * pl_priv, m1_edited and the binary's format byte kept in k; held: the bytes at m1_up's start the edit needs until it ends
 * (its undo), which the spill leaves alone. Until pl_unmark the spill tells the editor nothing */
static void pl_mark(pl_mark_t *k, uint32_t held)
{
    uint32_t p;
    pl_ids(k->ids);
    for (p = 0; p < ENG_PATTERNS; p++)
        k->hash[p] = pl_hash[p];
    k->priv = pl_priv;
    k->moved = 0;
    k->held = held;
    k->edited = m1_edited;
    k->fmt = m1_cur[1];
    pl_marked = k;
}
/* the edit pl_mark began ends, done or refused (refused: once the engine and the binary's other sections are as they
 * were). Done, the editor hears the links the spill made. Refused, the links go back to what they were, with their hashes,
 * pl_priv, m1_edited and the format byte: the binary byte for byte as before (the entries the spill wrote stay in the
 * store until pl_gc), the editor told nothing. Should the binary not take the links back (it held them before), the
 * spill's stay and the editor hears them */
static void pl_unmark(pl_mark_t *k, int done)
{
    uint32_t p, h;
    pl_marked = 0;
    if (!done && k->moved) {
        for (p = 0; p < ENG_PATTERNS; p++) {        /* (swapped: pl_relink sees the hashes before, k keeps the spill's) */
            h = pl_hash[p];
            pl_hash[p] = k->hash[p];
            k->hash[p] = h;
        }
        if (pl_relink(k->ids)) {
            pl_priv = k->priv;
            if (m1_cur[1] >= ENG_WIDE && k->fmt < ENG_WIDE)   /* (made ENG_WIDE for the spill's links, #1292) */
                eng_narrow(m1_cur, &m1_cur_len, k->fmt);
            m1_cur[1] = k->fmt;                       /* (m1_patch_links may have raised it for the spill's links) */
            k->moved = 0;
        } else {
            for (p = 0; p < ENG_PATTERNS; p++)
                pl_hash[p] = k->hash[p];
        }
    }
    if (!done && !k->moved) {
        m1_edited = k->edited;
        if (m1_cur[1] >= ENG_WIDE && k->fmt < ENG_WIDE)   /* (a wide pattern the edit made widened it, #1292) */
            eng_narrow(m1_cur, &m1_cur_len, k->fmt);
    }
    for (p = 0; p < ENG_PATTERNS; p++)
        if (k->moved >> p & 1u)
            m1_pat_link_now(p, pl_link(p), pl_hash[p]);
}

/* the ids presets point at (presetstore.c, after this file: each id a live record's PATTERN or SONG section names, once
 * per mention; D-1677) */
static void ps_pointer_ids(void (*each)(uint32_t id, void *ctx), void *ctx);
static uint32_t pl_gc_n;                   /* pl_gc: the ids gathered at m1_up's start */
static void pl_gc_mark(uint32_t id, void *ctx)
{
    uint8_t *mk = m1_up + 2u * PT_TAB;
    uint32_t k;
    (void)ctx;
    for (k = 0; k < pl_gc_n; k++)
        if (((uint32_t)m1_up[2u * k] | (uint32_t)m1_up[2u * k + 1u] << 8) == id)
            mk[k / 8u] |= (uint8_t)(1u << (k % 8u));
}

/* a stored pattern is deleted once no patch links it and no preset points at it (#1202, D-1677): after a slot is written
 * or erased, and at boot. Every user entry a saved slot or the running patch links stays, every one a preset's pattern or
 * song pointer names, and every kept copy (PT_KMAGIC: neither walk below counts it). The entries' ids go into m1_up (with
 * a mark each after them), each slot's bytes into sl_buf. A slot that holds a patch but cannot be read leaves every entry
 * as it is */
static void pl_gc(void)
{
    uint8_t *mk = m1_up + 2u * PT_TAB;
    uint32_t n = 0, loc, k, s, j, at, id, c;
    const uint8_t *e;
    sl_hdr_t h;
    pt_hdr_t r;
    if (!pt_on)
        return;
    pt_ensure();
    for (loc = 0; !pt_iter(&loc, &r); loc += pt_size(r.len))
        if (r.magic == PT_MAGIC && n < PT_TAB) {
            m1_up[2u * n] = (uint8_t)r.id;
            m1_up[2u * n++ + 1u] = (uint8_t)(r.id >> 8);
        }
    for (k = 0; k < (n + 7u) / 8u; k++)
        mk[k] = 0;
    for (s = 0; s <= bank_slots; s++) {              /* (s == bank_slots: the running patch) */
        if (s < bank_slots) {
            if (!(bank_mask >> s & 1u))
                continue;
            if (sl_head(s, &h, 1))
                return;
            e = (sl_buf[7] & ENG_FLAG_LINKS) && (at = eng_links_at(sl_buf, h.len)) ? sl_buf + at : 0;
        } else {
            e = m1_cur_len && (m1_cur[7] & ENG_FLAG_LINKS) && (at = eng_links_at(m1_cur, m1_cur_len)) ? m1_cur + at : 0;
        }
        for (c = e ? e[0] : 0u, j = 0; j < c; j++) {
            id = (uint32_t)e[2u + 3u * j] | (uint32_t)e[3u + 3u * j] << 8;
            for (k = 0; k < n; k++)
                if (((uint32_t)m1_up[2u * k] | (uint32_t)m1_up[2u * k + 1u] << 8) == id)
                    mk[k / 8u] |= (uint8_t)(1u << (k % 8u));
        }
        fm1_wdt_feed();
    }
    pl_gc_n = n;
    ps_pointer_ids(pl_gc_mark, 0);
    /* SAVE may replace the last saved reference while the running patch can still undo the copy. */
    if (undo.state == ENG_UNDO_UNDO || undo.state == ENG_UNDO_REDO)
        for (k = UNDO_WORDS - undo.extra; k < UNDO_WORDS; k += 2u)
            if ((undo.w[k] >> 8 & 255u) == PL_LINK)
                pl_gc_mark(undo.w[k] >> 16, 0);
    for (k = 0, loc = 0; k < n && !pt_iter(&loc, &r); loc += pt_size(r.len)) {
        if (r.magic != PT_MAGIC)
            continue;
        if (!(mk[k / 8u] >> (k % 8u) & 1u))
            (void)pt_kill(loc);
        k++;
    }
}

/* ---- the SEQ page (seq_ui.c) */

/* FX+SAVE (#1202 P1): pattern p into the store as a new kept copy (PT_KMAGIC: never freed, never written over by SAVE),
 * named as SAVE names its entries (pl_name), linked to nothing: p's link stays. got: its name (PT_NAME + 1 bytes).
 * 1 stored, -1 no store or a flash error, -2 full (or too big) */
static int pl_keep(uint32_t p, char *got)
{
    pl_out_t s = { m1_up, sizeof m1_up, 0, PT_FNV0 };
    uint32_t id = 0;
    int rc;
    if (!pt_on)
        return -1;
    pl_encode(p, &s);
    pl_name(got, m1_patch_name(), p);
    rc = s.n > s.cap ? -3 : pt_put(&id, got, m1_up, s.n, 1);
    return !rc ? 1 : rc == -1 ? -1 : -2;
}

/* after a load off the store into pattern p (pl_load_entry, #1892): each track with an entry (shape, as pl_apply_notes
 * fills it) plays it at the entry's length (pl_load_len: an entry from before 1.43, the length its notes need), rate and
 * swing level with its SWING NOTE (#1898, #1930; an entry from before 1.43: the track's; one from before 1.44: 16THS).
 * Pattern p >= 1 takes them as its own where they are not the track's (pl_apply_notes). Pattern 1 makes them the track's,
 * the track's other patterns on the old ones keeping them as their own (pl_pin; a new swing goes into the binary here).
 * The tracks whose length, rate, swing or SWING NOTE changed (bit t); bit 31: a track the binary had no room for stays as
 * it was (its record grows by at most its two rows, three with the swing, and its 8THS mask) */
static __attribute__((noinline)) uint32_t pl_load_shape(uint32_t p, const uint8_t *shape)   /* (its frame not pl_apply_notes') */
{
    uint32_t nt = (uint32_t)eng_steps_count(), t, m, L, R, S, N, nl, nr, ns, nn, set = 0;
    for (t = 0; t < nt; t++) {
        if (shape[2u * t] == 0xFFu)
            continue;
        m = (uint32_t)eng_steps_module(t);
        L = pl_len(m, 0);
        R = pl_rate(m, 0);
        S = pl_swing(m, 0);
        N = (uint32_t)eng_swing8(m, 0);
        nl = pl_load_len(m, p, shape[2u * t] & 0x7Fu, L);
        nr = (shape[2u * t + 1u] & 15u) <= 8u ? shape[2u * t + 1u] & 15u : R;
        ns = ENG_RT_SWING(shape[2u * t + 1u]) != 15u ? ENG_RT_SWING(shape[2u * t + 1u]) : S;
        nn = ENG_RT_SWING(shape[2u * t + 1u]) != 15u ? (uint32_t)shape[2u * t] >> 7 : N;
        if (p) {
            (void)eng_pattern_shape(m, p, nl == L ? 0u : nl, ((uint32_t)eng_pattern_rt(m, p) & 0xF0u) | (nr == R ? 15u : nr));
            continue;
        }
        if (nl == L && nr == R && ns == S && nn == N)
            continue;
        if (m1_cur_len + (ns != S ? 12u : 8u) + (nn != N ? 10u : 0u) > M1_PATCH_MAX) {
            set |= 1u << 31;
            continue;
        }
        (void)pl_pin(m, nl != L ? L : 0u, nr != R ? R : 15u, ns != S || nn != N ? S : 15u);
        (void)eng_swing8_set(m, 0, nn);
        eng_set_param(m, STEPS_P_LEN, (int32_t)nl << 16);
        eng_set_param(m, STEPS_P_RATE, (int32_t)nr << 16);
        if (ns != S) {                           /* (its record holds the swing then: m1_track_rate) */
            eng_set_param(m, STEPS_P_SWING, (int32_t)ENG_SWING_PCT(ns) << 16);
            m1_patch_param(m, STEPS_P_SWING, (int32_t)ENG_SWING_PCT(ns) << 16);
        }
        set |= 1u << t;
    }
    return set;
}

/* stored entry id (a user entry: an id past PT_ID_MAX is never loaded) loaded into pattern p: p >= 1 links
 * it, p 0 is a copy (an older link of p goes). Either plays at the length, rate and swing it was stored with (#1892,
 * #1898): p >= 1 gets them as its own, p 0 sets the track's (pl_load_shape). got: its name. 0 done, 1 done with the
 * locks left out (another layout), -1 none, -2 no room */
static int pl_load_entry(uint32_t p, uint32_t id, char *got)
{
    pt_info_t in;
    uint8_t shape[2u * ENG_MAX_TRACKS];
    uint32_t t, i, m, set;
    int rc;
    if (id > PT_ID_MAX || pl_read(id, m1_up, sizeof m1_up, &in)
        || (rc = pl_apply_on(p, 0, (uint32_t)eng_steps_count(), pl_layout(), 0, 0, m1_up, in.len, shape)) == -1)
        return -1;
    for (i = 0; i <= PT_NAME; i++)
        got[i] = in.name[i];
    set = pl_load_shape(p, shape);
    if (p) {
        pl_hash[p] = pl_hash_of(p);
        (void)pl_set_link(p, id);
    } else if (pl_link(0)) {                          /* (a copy: pattern 1's own link goes, #1292) */
        pl_hash[0] = 0;
        (void)pl_set_link(0, 0);
    }
    pl_rewrite();
    rc = set >> 31 ? -2 : rc;
    for (t = 0; t < 16u; t++)                         /* (pattern 1's tracks that changed: their records, the editor told) */
        if (set >> t & 1u) {
            m = (uint32_t)eng_steps_module(t);
            m1_track_rate(m);
            if (!m1_track_fit(m, -1))
                rc = -2;
            m1_pattern_op_now(PATTERN_OP_TRACK, 0, m, pl_len(m, 0) | (pl_rate(m, 0) + 1u) << 8 | (pl_swing(m, 0) + 1u) << 16
                              | (eng_swing8(m, 0) ? 8u : 16u) << 24);
        }
    for (t = 0; t < (uint32_t)eng_steps_count(); t++)   /* (the editor follows the tracks that have it) */
        if (eng_pattern_has(m = (uint32_t)eng_steps_module(t), p)) {
            m1_track_pattern_now(m, p);
            m1_locks_now(m, p);
        }
    m1_pat_link_now(p, pl_link(p), pl_hash[p]);
    return rc;
}

/* ---- the SEQ page's pattern commands (#1177, #1178): what the editor's copy and clear all do, on the running patch */

/* pattern p is empty: no track holds it and it has no link (a link whose stored entry this FM-1 lacks holds the number) */
static int pl_free(uint32_t p)
{
    uint32_t t;
    for (t = 0; t < (uint32_t)eng_steps_count(); t++)
        if (eng_pattern_has((uint32_t)eng_steps_module(t), p))
            return 0;
    return !pl_link(p);
}
/* pattern p has a note on some track */
static int pl_has_notes(uint32_t p)
{
    const uint32_t *w;
    uint32_t t, m;
    for (t = 0; t < (uint32_t)eng_steps_count(); t++) {
        m = (uint32_t)eng_steps_module(t);
        if ((!p || eng_pattern_has(m, p)) && eng_pattern_notes(m, p, &w) > 0)
            return 1;
    }
    return 0;
}
/* Empty all q's slices before applying: a first track that grows can use the last track's space.
 * pat_put bypasses undo and leaves the shape and locks alone. */
static void pl_empty_slices(uint32_t q)
{
    uint32_t t;
    for (t = 0; t < E.ntrk; t++)
        if (PAT_N(t, q))
            (void)pat_put(t, q, 0, 0);
}

/* Copy p over q on every track. The source passes through sl_buf before the store uses it. Keep q's exact slices,
 * shapes and lock rows in m1_up, independent of the much smaller user undo. pl_relink sizes the notes (P01),
 * patterns, locks and links together before writing any of them. A spill also goes through pl_relink and writes
 * fresh entries, never over the previous links. Only a successful copy joins the undo. */
static __attribute__((noinline)) int pl_copy(uint32_t p, uint32_t q, int select)
{
    pl_out_t s = { sl_buf, sizeof sl_buf, 0, PT_FNV0 };
    uint32_t *before = (uint32_t *)(void *)m1_up, used = 0, t, n;
    uint16_t ids[ENG_PATTERNS];
    uint8_t src[ENG_MAX_TRACKS], open = undo.open, state = undo.state, sel = E.pat_sel;
    int ok;
    if (pt_on)
        pt_ensure();                                  /* (the first scan uses both scratch buffers) */
    pl_encode(p, &s);
    if (s.n > s.cap || !m1_can_copy())
        return -2;
    for (t = 0; t < E.ntrk; t++) {
        src[t] = E.trk_src[t];
        n = undo_capture(before + used, sizeof m1_up / 4u - used, t, q);
        if (!n)
            return -2;
        used += n;
    }
    undo.open = undo.state = 0;
    pl_empty_slices(q);
    ok = pl_apply(q, sl_buf, s.n) == 0;
    undo.state = state;
    undo.open = open;
    if (select)
        E.pat_sel = (uint8_t)q;                       /* (a first selection can itself add a patterns section) */
    pl_ids(ids);
    ids[q] = 0;
    if (ok && (pl_relink(ids) || pl_spill(1, used * 4u, q, 0) || pl_spill(0, used * 4u, q, 0))) {
        if (!pl_link(q)) {
            pl_hash[q] = 0;
            pl_priv &= ~((uint64_t)1u << q);
        }
        for (n = 0; n < used; n += undo_size(before + n))
            undo_keep(before[n] & 255u, q, before + n);
        return 0;
    }
    E.pat_sel = sel;
    undo_restore(before, used);
    for (t = 0; t < E.ntrk; t++)
        E.trk_src[t] = src[t];
    return -2;
}
/* SAVE + black (MODERN). Undo's entries already hold the exact words, lock rows and timing of every
 * part. Use the same format to stage the source: no store round trip, no fallback to another pattern.
 * At the other end of undo.w keep what belongs outside those parts: pairs of key and value. Keys:
 *   module | pattern << 8: a pattern pinned when P01's track defaults change (raw length and rate);
 *   module | (64 + parameter) << 8: a track default (Q16);
 *   pattern | 67 << 8 | link << 16: that link's hash (bit 7 of the pattern byte: private). */
#define PL_PARAM 64u
#define PL_ASK 1
#define PL_NO_UNDO (-1)
#define PL_FULL (-2)
#define PL_EMPTY (-3)
#define PL_PLAYING (-4)

/* Prepare a P01 copy. Its timing lives in the track's parameters. As in pl_pin, other patterns
 * inheriting a changed value keep the old value; undo restores the inheritance as well. */
static int pl_copy_timing(uint32_t m, uint32_t p, uint32_t *x, uint32_t *size, uint32_t *reserve)
{
    uint32_t len = pl_len(m, 0), rate = pl_rate(m, 0), swing = pl_swing(m, 0), note = (uint32_t)eng_swing8(m, 0);
    uint32_t l = pl_len(m, p), r = pl_rate(m, p), s = pl_swing(m, p), n = (uint32_t)eng_swing8(m, p);
    uint32_t k, q, at = *size, count = m1_track_npar(m);
    if (l == len && r == rate && s == swing && n == note)
        return 1;
    for (k = 0; k <= STEPS_P_SWING; k++) {
        if (k == STEPS_P_LEN ? l == len : k == STEPS_P_RATE ? r == rate : s == swing)
            continue;
        if (at + 2u > UNDO_WORDS)
            return 0;
        x[at++] = m | (PL_PARAM + k) << 8;
        x[at++] = (k == STEPS_P_LEN ? l : k == STEPS_P_RATE ? r : ENG_SWING_PCT(s)) << 16;
        if (count <= k) {
            *reserve += 4u * (k + 1u - count);
            count = k + 1u;
        }
        if (m1_cur[6] & 1u)                         /* eng_b_keep, and a possible first bitmap byte */
            *reserve += 5u;
    }
    for (q = 1; q < ENG_PATTERNS; q++) {
        uint32_t a, b, was;
        if (!eng_pattern_has(m, q))
            continue;
        a = E.pat_len[E.node[m].trk][q];
        b = E.pat_rate[E.node[m].trk][q];
        was = a | b << 8;
        if (l != len && !(a & 127u))
            a |= len;
        if (r != rate && (b & 15u) == 15u)
            b = (b & 240u) | rate;
        if ((s != swing || n != note) && (b >> 4) == 15u) {
            b = (b & 15u) | swing << 4;
            a = (a & 127u) | note << 7;
        }
        if ((a | b << 8) == was)
            continue;
        if (at + 2u > UNDO_WORDS)
            return 0;
        x[at++] = m | q << 8;
        x[at++] = a | b << 8;
    }
    *size = at;
    return 1;
}

/* Exchange the staged settings with the engine. Repeating the exchange rolls back a refused write. */
static void pl_swap_settings(uint32_t *x, uint32_t size, uint16_t *ids)
{
    for (; size; x += 2, size -= 2u) {
        uint32_t m = x[0] & 255u, k = x[0] >> 8 & 255u, v = x[1];
        if (k == PL_LINK) {
            uint32_t p = m & 63u, id = x[0] >> 16;
            x[0] = p | (uint32_t)(pl_priv >> p & 1u) << 7 | PL_LINK << 8 | (uint32_t)ids[p] << 16;
            x[1] = pl_hash[p];
            ids[p] = (uint16_t)id;
            pl_hash[p] = v;
            pl_priv = (pl_priv & ~((uint64_t)1u << p)) | (uint64_t)(m >> 7) << p;
        } else if (k >= PL_PARAM) {
            x[1] = (uint32_t)eng_get_param(m, k - PL_PARAM);
            eng_set_param(m, k - PL_PARAM, (int32_t)v);
        } else {
            uint32_t t = E.node[m].trk;
            x[1] = E.pat_len[t][k] | (uint32_t)E.pat_rate[t][k] << 8;
            E.pat_len[t][k] = (uint8_t)v;
            E.pat_rate[t][k] = (uint8_t)(v >> 8);
        }
    }
}

/* Only after pl_relink accepts the entire edit. A restored link may be dirty: bit 7 tells the
 * editor to set the reference, never fetch the stored entry over the notes we are restoring. */
static void pl_settings_now(const uint32_t *x, uint32_t size, int history)
{
    for (; size; x += 2, size -= 2u) {
        uint32_t m = x[0] & 255u, k = x[0] >> 8 & 255u;
        if (k == PL_LINK) {
            uint32_t p = m & 63u, id = pl_link(p);
            if (id || (history && x[0] >> 16))
                m1_pat_link_now(p | (history ? 128u : 0u), id, pl_hash[p]);
        } else if (k >= PL_PARAM) {
            int32_t v = eng_get_param(m, k - PL_PARAM);
            m1_patch_param(m, k - PL_PARAM, v);
            if (history)
                m1_param_now(m, k - PL_PARAM, v);
        } else if (history)
            m1_pattern_op_now(PATTERN_OP_SHAPE, k, m, pl_shape_word(m, k));
    }
}

static __attribute__((noinline)) int pl_undo_swap(void)
{
    uint16_t ids[ENG_PATTERNS];
    uint32_t *x = undo.w + UNDO_WORDS - undo.extra, i, m, p;
    int rc = eng_undo_swap();
    if (rc <= 0 || !undo.extra)
        return rc;
    pl_ids(ids);
    pl_swap_settings(x, undo.extra, ids);
    if (!pl_relink(ids)) {
        pl_swap_settings(x, undo.extra, ids);
        (void)eng_undo_swap();
        return -1;
    }
    for (i = 0; eng_undo_entry(i, &m, &p) >= 0; i++)
        if (!p)
            m1_pattern_op_now(PATTERN_OP_SHAPE, 0, m, pl_shape_word(m, 0));
    pl_settings_now(x, undo.extra, 1);
    return rc;
}

/* track = -1: every track. Nothing is written, even to undo, until both directions fit.
 * A step record run or a live take already under way keeps its original undo entries. */
static __attribute__((noinline)) int pl_copy_scope(uint32_t p, uint32_t q, int track, int confirmed)
{
    uint32_t first = track < 0 ? 0u : (uint32_t)track, end = track < 0 ? E.ntrk : first + 1u;
    uint32_t *x = (uint32_t *)(void *)m1_up, *after = x + UNDO_WORDS, *before;
    uint32_t t, j, n, m, size = 2, used = 0, next = 0, reserve = 0, source = 0, occupied = 0;
    uint32_t notes = E.nnotes, locks = E.nlk, join = undo.open == 2u, need = 0;
    uint16_t ids[ENG_PATTERNS];
    uint8_t src[ENG_MAX_TRACKS];
    if (pt_on)
        pt_ensure();                                  /* (the first scan uses m1_up) */
    pl_ids(ids);
    x[0] = q | PL_LINK << 8;
    x[1] = 0;
    for (t = first; t < end; t++) {
        m = (uint32_t)eng_steps_module(t);
        source |= p ? (uint32_t)undo_had(t, p) : PAT_N(t, 0) || undo_locks(t, 0);
        occupied |= q ? (uint32_t)undo_had(t, q) : PAT_N(t, 0) || undo_locks(t, 0);
        if (eng_transport_running() && (E.trk_pat[t] == q || TRK_P(t) == q))
            return PL_PLAYING;
        if (!q && undo_had(t, p) && !pl_copy_timing(m, p, x, &size, &reserve))
            return PL_NO_UNDO;
    }
    if (!source)
        return PL_EMPTY;
    if (join) {
        if (undo.state != ENG_UNDO_UNDO)
            return PL_NO_UNDO;
        need = undo.n + undo.extra;
        for (j = 0; j < undo.n; j += undo_size(undo.w + j)) {
            uint32_t u = undo.w[j] & 255u, r = undo.w[j] >> 8 & 63u;
            if (r != q || u < first || u >= end)
                need += undo_capture(0, ~0u, u, r);
        }
    }
    before = x + size;
    for (t = first; t < end; t++) {
        src[t] = E.trk_src[t];
        n = undo_capture(before + used, UNDO_WORDS - size - used, t, q);
        if (!n)
            return PL_NO_UNDO;
        if (!join || !undo_find(t, q))
            need += n;
        used += n;
        n = undo_capture(after + next, UNDO_WORDS - next, t, p);
        if (!n)
            return PL_NO_UNDO;
        after[next] = (after[next] & ~0x3F00u) | q << 8;
        if (!q)                                      /* P01 always exists and takes its timing from the track */
            after[next] = t | 1u << 14 | (uint32_t)eng_swing8((uint32_t)eng_steps_module(t), p) << 23 | 255u << 24;
        else if (!p)
            after[next] &= ~(1u << 23);              /* SWING NOTE inherited along with the track's swing */
        next += n;
        notes += PAT_N(t, p) - PAT_N(t, q);
        locks += undo_locks(t, p) - undo_locks(t, q);
    }
    if (need + size + next > UNDO_WORDS)
        return PL_NO_UNDO;
    if (!confirmed && (occupied || (ids[q] && (track < 0 || !pl_has(q)))))
        return PL_ASK;
    if (!m1_can_copy() || notes > ENG_MAX_NOTES || locks > ENG_MAX_LOCKS)
        return PL_FULL;
    undo_restore(after, next);
    pl_swap_settings(x, size, ids);
    n = (size + used) * 4u;
    if (!pl_relink_room(ids, reserve) && !pl_spill(1, n, q, reserve) && !pl_spill(0, n, q, reserve)) {
        pl_swap_settings(x, size, ids);
        undo_restore(before, used);
        for (t = first; t < end; t++)
            E.trk_src[t] = src[t];
        return PL_FULL;
    }
    for (j = 0; j < used; j += undo_size(before + j))
        undo_keep(before[j] & 255u, q, before + j);
    /* Keep the first value for a setting changed twice during one take. */
    for (j = 0; j < size; j += 2u) {
        uint32_t mask = j ? 0xFFFFu : 0xFF3Fu;       /* a link's identity excludes its private flag */
        for (n = UNDO_WORDS - undo.extra; n < UNDO_WORDS && ((undo.w[n] ^ x[j]) & mask); n += 2u)
            ;
        if (n == UNDO_WORDS) {
            undo.extra += 2u;
            undo.w[UNDO_WORDS - undo.extra] = x[j];
            undo.w[UNDO_WORDS - undo.extra + 1u] = x[j + 1u];
        }
    }
    m1_pattern_op_now(PATTERN_OP_COPY_SCOPE, p, q, track < 0 ? 0u : (uint32_t)eng_steps_module(first) + 1u);
    pl_settings_now(x, size, 0);
    m1_edited = 1;
    return 0;
}

/* A step can grow both the notes and the locks. Fit them together, as in pl_copy, before
 * accepting either change. A refused copy must not consume an earlier gesture's undo. */
static __attribute__((noinline)) int pl_step_transfer(uint32_t m, uint32_t from, uint32_t to, int copy)
{
    uint16_t ids[ENG_PATTERNS];
    uint32_t t = E.node[m].trk, p = E.trk_pat[t], src = E.trk_src[t], n;
    uint32_t *before = (uint32_t *)(void *)m1_up;
    uint8_t open = undo.open, state = undo.state;
    int rc;
    if (pt_on)
        pt_ensure();
    n = undo_capture(before, sizeof m1_up / 4u, t, p);
    if (!n)
        return -4;
    undo.open = undo.state = 0;
    rc = eng_step_transfer(m, from, to, copy);
    undo.open = open;
    undo.state = state;
    if (rc <= 0)
        return rc;
    pl_ids(ids);
    if (!pl_relink(ids) && !pl_spill(1, n * 4u, ENG_PATTERNS, 0) && !pl_spill(0, n * 4u, ENG_PATTERNS, 0)) {
        undo_restore(before, n);
        E.trk_src[t] = (uint8_t)src;
        return -4;
    }
    undo_keep(t, p, before);
    m1_edited = 1;
    if (rc & 1)
        m1_track_pattern_now(m, p);
    if (rc & 2)
        m1_locks_now(m, p);
    if (p && !(before[0] & (1u << 14)))
        m1_pattern_op_now(PATTERN_OP_SHAPE, p, m, pl_shape_word(m, p));
    return rc;
}

/* the patch has nothing clear all would clear: no notes in pattern 1, no other pattern, no link, no P-lock, no song */
static int pl_all_empty(void)
{
    uint32_t p, n;
    (void)pl_links(&n);
    if (n || eng_locks_count() || pl_has_notes(0))
        return 0;
    for (p = 1; p < ENG_PATTERNS; p++)
        if (!pl_free(p))
            return 0;
    for (p = 0; p < ENG_SONGS; p++)
        if (eng_song_len(p))
            return 0;
    return 1;
}
/* every pattern of every track and every song cleared (#1178): pattern 1 empty and selected, no other pattern, no link,
 * no P-lock, no pattern origin, no song entry and none playing. The stored patterns stay in the store */
static void pl_clear_all(void)
{
    static const uint32_t none[1];
    uint32_t t, p, m;
    for (t = 0; t < (uint32_t)eng_steps_count(); t++) {
        m = (uint32_t)eng_steps_module(t);
        (void)eng_pattern_set_notes(m, 0, none, 0);
        for (p = 1; p < ENG_PATTERNS; p++)
            eng_pattern_drop(m, p);
    }
    for (p = 0; p < ENG_PATTERNS; p++) {
        eng_locks_clear(p);
        pl_hash[p] = 0;
    }
    for (p = 0; p < ENG_SONGS; p++)
        while (eng_song_len(p))
            (void)eng_song_delete(p, 0);
    eng_song_set(0);
    eng_pattern_set(0);
    (void)m1_patch_links(0, 0);
    for (t = 0; t < (uint32_t)eng_steps_count(); t++)
        m1_patch_notes((uint32_t)eng_steps_module(t));
    (void)m1_patterns_fit();
    m1_origins_drop();
    m1_edited = 1;
}

/* ---- the SEQ page's double (D-838) and halve (D-841): web/src/pattern-ops.ts doublePattern, halvePattern on the running
 * patch */

/* a pattern's n words on len steps doubled (pattern-ops.ts doubled) into out (0: only counted), their count: steps
 * len..2len-1 become a copy of steps 0..len-1, the words from step 2len on stay. A note that ran past the end keeps the
 * length it sounded for (the first copy without its tie, the second with it); a drone stays one. A note's condition and
 * timing words go with it */
static uint32_t pl_doubled(const uint32_t *w, uint32_t n, uint32_t len, uint32_t *out)
{
    uint32_t i, g, k, o = 0, at, x, e, a, b;
    for (i = 0; i < n; i += g) {
        for (g = 1; i + g < n && !NW_VEL(w[i + g]); g++)
            ;
        at = NW_AT(w[i]);
        if (at >= 2u * len || (at < len && eng_note_drone(w[i]))) {
            for (k = 0; k < g; k++, o++)
                if (out)
                    out[o] = w[i + k];
            continue;
        }
        if (at >= len)
            continue;
        x = w[i];
        a = x;
        b = x + len;                             /* (the start is the low six bits of every word: 2len <= 64) */
        if (at + NW_LEN(x) > len) {
            e = (x & ENG_NOTE_WRAP) ? (NW_LEN(x) < len ? NW_LEN(x) : len) : len - at;
            a = (x & ~(ENG_NOTE_WRAP | 63u << 6)) | (e - 1u) << 6;
            b = ((x & ~(63u << 6)) | (e - 1u) << 6) + len;
        }
        if (out) {
            out[o] = a;
            out[o + g] = b;
            for (k = 1; k < g; k++) {
                out[o + k] = w[i + k];
                out[o + g + k] = w[i + k] + len;
            }
        }
        o += 2u * g;
    }
    return o;
}
/* a double's undoing from the payload b (n bytes) pl_double took before it: each track's notes, length and rate of p
 * (a track that had not got p loses it), and p's locks on the steps the double wrote (all of them on such a track) gone,
 * the payload's there back. len[t]: track t's length before, has[t]: it had p, was[t]: its length parameter before,
 * pin[t]: its patterns that took the track's length as their own (p 0) */
static __attribute__((noinline)) void pl_undouble(uint32_t p, const uint8_t *b, const uint8_t *len, const uint8_t *has,
                                                  const int32_t *was, const uint64_t *pin, uint32_t t0, uint32_t t1)   /* (#1452) */
{
    uint8_t lk[7u * ENG_PAT_LOCKS];
    uint32_t nt = (uint32_t)eng_steps_count(), at = PL_FIRST(b), got, t, m, q, j, k, nl, lo, hi;
    (void)pl_apply_notes(p, 0, nt, b, &at, &got, 0);
    nl = b[at++];
    for (t = t0; t < t1; t++) {
        m = (uint32_t)eng_steps_module(t);
        if (!p) {
            eng_set_param(m, STEPS_P_LEN, was[t]);
            for (q = 1; q < ENG_PATTERNS; q++)
                if (pin[t] >> q & 1u)
                    (void)eng_pattern_shape(m, q, 0, (uint32_t)eng_pattern_rt(m, q));
        }
        lo = has[t] ? len[t] : 0u;
        hi = has[t] ? 2u * len[t] : TRACK_STEPS;
        pl_drop_locks(m, p, lk, lo, hi);
        for (k = 0, q = at; k < nl; k++, q += 2u + 7u * b[q + 1u])   /* (a lock the double dropped comes back last) */
            for (j = 0; b[q] == t && j < b[q + 1u]; j++) {
                const uint8_t *x = b + q + 2u + 7u * j;
                if (NW_AT(x[0]) - lo < hi - lo)
                    (void)pl_restore_lock(m, p, x, x[1]);
            }
    }
}
/* pattern p of tracks t0 .. t1 - 1 (every track; MODERN's SIZE the track in view alone, its others untouched) doubled
 * (pattern-ops.ts doublePattern, D-838) in the engine and the running binary: 0 done
 * (*longest: the longest new length), -1 a track would pass TRACK_STEPS, -2 a pattern TRACK_NOTES_MAX words or the patch
 * ENG_MAX_NOTES, -3 a pattern ENG_PAT_LOCKS locks or the patch ENG_MAX_LOCKS, -4 the binary has no room. Refused,
 * nothing changes: the undo is p's payload at m1_up's start, where m1_pat_spill leaves it, and the patterns the spill sent
 * to the store meanwhile are linked as before (pl_mark). Pattern 1 doubles the track's length, and the track's other
 * patterns on the track's length get it as their own; a track without p gets it first from its pattern 1 (D-542). Links
 * and origins stay: a linked pattern is no longer clean (pl_hash), as after an edit. The playhead goes on where it is */
static __attribute__((noinline)) int pl_double(uint32_t p, uint32_t *longest, uint32_t t0, uint32_t t1)   /* (one at a time, #1452) */
{
    uint32_t w[TRACK_NOTES_MAX];
    uint8_t lk[7u * ENG_PAT_LOCKS], len[ENG_MAX_TRACKS], has[ENG_MAX_TRACKS];
    int32_t was[ENG_MAX_TRACKS];
    uint8_t rn[ENG_MAX_TRACKS];                  /* (each track's record's parameters before: m1_track_fit's undoing) */
    uint64_t pin[ENG_MAX_TRACKS];
    uint32_t nt = (uint32_t)eng_steps_count(), t, m, q, j, n, c, k, L, sp, words = 0, locks = (uint32_t)eng_locks_count(), most = 0;
    uint32_t bad = 0;                            /* (bit 1 notes, bit 2 locks) */
    const uint32_t *src;
    pl_out_t s = { m1_up, sizeof m1_up, 0, PT_FNV0 };
    pl_mark_t mk;
    int ok = 1;
    for (t = 0; t < nt; t++) {
        m = (uint32_t)eng_steps_module(t);
        for (q = 0; q < ENG_PATTERNS; q++)
            if (!q || eng_pattern_has(m, q))
                words += (uint32_t)eng_pattern_notes(m, q, &src);
        if (t - t0 >= t1 - t0)                   /* (a track it leaves: its words still count) */
            continue;
        has[t] = (uint8_t)(!p || eng_pattern_has(m, p));
        len[t] = (uint8_t)pl_len(m, has[t] ? p : 0u);
        if (2u * len[t] > TRACK_STEPS)
            return -1;
    }
    for (t = t0; t < t1; t++) {
        m = (uint32_t)eng_steps_module(t);
        sp = has[t] ? p : 0u;
        n = (uint32_t)eng_pattern_notes(m, sp, &src);
        k = pl_doubled(src, n, len[t], 0);
        bad |= k > TRACK_NOTES_MAX ? 2u : 0u;
        words += k - (has[t] ? n : 0u);
        c = (uint32_t)eng_locks_list(m, sp, lk, sizeof lk);
        for (j = k = 0; j < c; j++)
            k += NW_AT(lk[7u * j]) >= 2u * len[t] ? 1u : NW_AT(lk[7u * j]) < len[t] ? 2u : 0u;
        bad |= k > ENG_PAT_LOCKS ? 4u : 0u;
        locks += k - (has[t] ? c : 0u);
    }
    if ((bad & 2u) || words > ENG_MAX_NOTES)
        return -2;
    if ((bad & 4u) || locks > ENG_MAX_LOCKS)
        return -3;
    pl_encode(p, &s);                            /* (what undoes it) */
    if (s.n > s.cap)
        return -4;
    pl_mark(&mk, s.n);
    for (t = t0; t < t1; t++) {
        m = (uint32_t)eng_steps_module(t);
        L = len[t];
        sp = has[t] ? p : 0u;
        pin[t] = 0;
        was[t] = eng_get_param(m, STEPS_P_LEN);
        rn[t] = (uint8_t)m1_track_npar(m);
        c = (uint32_t)eng_locks_list(m, sp, lk, sizeof lk);
        n = (uint32_t)eng_pattern_notes(m, sp, &src);
        n = pl_doubled(src, n, L, w);
        ok &= eng_pattern_put_notes(m, p, w, n) != 0;
        if (p)
            (void)eng_pattern_shape(m, p, 2u * L, (uint32_t)eng_pattern_rt(m, p));   /* (its rate and swing kept) */
        else {
            pin[t] = pl_pin(m, L, 15u, 15u);
            eng_set_param(m, STEPS_P_LEN, (int32_t)(2u * L) << 16);
        }
        for (j = 0; j < c; j++) {                /* the locks: those on L..2L-1 go, those on 0..L-1 copied L steps on */
            const uint8_t *x = lk + 7u * j;
            if (NW_AT(x[0]) - L < L) {
                if (has[t])
                    (void)eng_lock_drop(m, p, x[0], x[1], x[2]);
            } else if (!has[t])
                ok &= pl_copy_lock(m, p, x, 0);
        }
        for (j = 0; j < c; j++)
            if (NW_AT(lk[7u * j]) < L)
                ok &= pl_copy_lock(m, p, lk + 7u * j, L);
        most = 2u * L > most ? 2u * L : most;
    }
    ok = ok && m1_patterns_fit();
    for (t = t0; ok && !p && t < t1; t++)
        ok = m1_track_fit((uint32_t)eng_steps_module(t), -1);
    if (ok) {
        m1_edited = 1;
        pl_unmark(&mk, 1);
        *longest = most;
        return 0;
    }
    pl_undouble(p, m1_up, len, has, was, pin, t0, t1);
    (void)m1_patterns_fit();
    for (t = t0; !p && t < t1; t++)
        (void)m1_track_fit((uint32_t)eng_steps_module(t), (int)rn[t]);
    pl_unmark(&mk, 0);
    return -4;
}
/* pattern p of tracks t0 .. t1 - 1 (as pl_double's) halved (pattern-ops.ts halvePattern, D-841) in the engine and the running binary: its length
 * halved, rounded down, its notes and P-locks as they were (as LAST STEP shortens it). 0 done (*longest: the longest new
 * length), -1 a track of 1 step, -2 the patch would pass ENG_MAX_NOTES, -3 ENG_MAX_LOCKS (a track without p gets it first
 * from its pattern 1, D-542), -4 the binary has no room. Refused, nothing changes (the patterns m1_pat_spill sent to the
 * store meanwhile linked as before, pl_unmark). Which length is pl_double's: pattern 1 halves the track's length, and the
 * track's other patterns on the track's length get it as their own. The playhead goes on as after LAST STEP */
static __attribute__((noinline)) int pl_halve(uint32_t p, uint32_t *longest, uint32_t t0, uint32_t t1)   /* (one at a time, #1452) */
{
    uint32_t w[TRACK_NOTES_MAX];
    uint8_t lk[7u * ENG_PAT_LOCKS], len[ENG_MAX_TRACKS], has[ENG_MAX_TRACKS], own[ENG_MAX_TRACKS], rn[ENG_MAX_TRACKS];
    int32_t was[ENG_MAX_TRACKS];
    uint64_t pin[ENG_MAX_TRACKS];
    uint32_t nt = (uint32_t)eng_steps_count(), t, m, q, j, n, c, words = 0, locks = (uint32_t)eng_locks_count(), most = 0;
    const uint32_t *src;
    pl_mark_t mk;
    int ok = 1;
    for (t = 0; t < nt; t++) {
        m = (uint32_t)eng_steps_module(t);
        for (q = 0; q < ENG_PATTERNS; q++)
            if (!q || eng_pattern_has(m, q))
                words += (uint32_t)eng_pattern_notes(m, q, &src);
        if (t - t0 >= t1 - t0)                   /* (a track it leaves: its words still count) */
            continue;
        has[t] = (uint8_t)(!p || eng_pattern_has(m, p));
        len[t] = (uint8_t)pl_len(m, has[t] ? p : 0u);
        if (len[t] < 2u)
            return -1;
        if (!has[t]) {                           /* (the copy of its pattern 1 it gets) */
            words += (uint32_t)eng_pattern_notes(m, 0, &src);
            locks += (uint32_t)eng_locks_list(m, 0, lk, sizeof lk);
        }
    }
    if (words > ENG_MAX_NOTES)
        return -2;
    if (locks > ENG_MAX_LOCKS)
        return -3;
    pl_mark(&mk, 0);
    for (t = t0; t < t1; t++) {
        m = (uint32_t)eng_steps_module(t);
        pin[t] = 0;
        was[t] = eng_get_param(m, STEPS_P_LEN);
        rn[t] = (uint8_t)m1_track_npar(m);
        own[t] = (uint8_t)(p && has[t] ? eng_pattern_len(m, p) : 0);
        if (!p) {
            pin[t] = pl_pin(m, len[t], 15u, 15u);
            eng_set_param(m, STEPS_P_LEN, (int32_t)(len[t] / 2u) << 16);
        } else {
            if (!has[t]) {
                n = (uint32_t)eng_pattern_notes(m, 0, &src);
                for (j = 0; j < n; j++)          /* (a copy: setting p moves the engine's slices) */
                    w[j] = src[j];
                ok &= eng_pattern_put_notes(m, p, w, n) != 0;
                c = (uint32_t)eng_locks_list(m, 0, lk, sizeof lk);
                for (j = 0; j < c; j++)
                    ok &= pl_copy_lock(m, p, lk + 7u * j, 0);
            }
            (void)eng_pattern_shape(m, p, len[t] / 2u, (uint32_t)eng_pattern_rt(m, p));
        }
        most = len[t] / 2u > most ? len[t] / 2u : most;
    }
    ok = ok && m1_patterns_fit();
    for (t = t0; ok && !p && t < t1; t++)
        ok = m1_track_fit((uint32_t)eng_steps_module(t), -1);
    if (ok) {
        m1_edited = 1;
        pl_unmark(&mk, 1);
        *longest = most;
        return 0;
    }
    for (t = t0; t < t1; t++) {                   /* (undone) */
        m = (uint32_t)eng_steps_module(t);
        if (!p) {
            eng_set_param(m, STEPS_P_LEN, was[t]);
            for (q = 1; q < ENG_PATTERNS; q++)
                if (pin[t] >> q & 1u)
                    (void)eng_pattern_shape(m, q, 0, (uint32_t)eng_pattern_rt(m, q));
        } else if (has[t]) {
            (void)eng_pattern_shape(m, p, own[t], (uint32_t)eng_pattern_rt(m, p));
        } else {
            pl_drop_locks(m, p, lk, 0, TRACK_STEPS);
            eng_pattern_drop(m, p);
        }
    }
    (void)m1_patterns_fit();
    for (t = t0; !p && t < t1; t++)
        (void)m1_track_fit((uint32_t)eng_steps_module(t), (int)rn[t]);
    pl_unmark(&mk, 0);
    return -4;
}

/* ---- the SEQ page's shift (D-848): web/src/pattern-ops.ts rotatePattern on the running patch */

/* a pattern's n words on len steps shifted d steps round them (track.ts rotateNotes) into out, in place of each note
 * group (a note, then its condition and timing words): only the notes of key `note` when it is 0..127, else all. A note
 * keeps its length as it sounded, tied across the loop point when it now runs past the end; a drone stays one; notes
 * from step len on stay. The engine sorts them as they go in */
static void pl_rotated(const uint32_t *w, uint32_t n, uint32_t len, int note, int32_t d, uint32_t *out)
{
    uint32_t i, g, k, x, at, e;
    for (i = 0; i < n; i += g) {
        for (g = 1; i + g < n && !NW_VEL(w[i + g]); g++)
            ;
        x = w[i];
        if (NW_AT(x) >= len || (note >= 0 && NW_NOTE(x) != (uint32_t)note)) {
            for (k = 0; k < g; k++)
                out[i + k] = w[i + k];
            continue;
        }
        at = (uint32_t)((((int32_t)NW_AT(x) + d) % (int32_t)len + (int32_t)len) % (int32_t)len);
        for (k = 1; k < g; k++)                  /* (a condition or timing word carries its note's start) */
            out[i + k] = (w[i + k] & ~63u) | at;
        if (eng_note_drone(x)) {
            out[i] = (x & ~63u) | at;
            continue;
        }
        e = NW_AT(x) + NW_LEN(x) > len ? ((x & ENG_NOTE_WRAP) ? (NW_LEN(x) < len ? NW_LEN(x) : len) : len - NW_AT(x)) : NW_LEN(x);
        out[i] = (x & ~(ENG_NOTE_WRAP | 63u << 6 | 63u)) | (e - 1u) << 6 | at | (at + e > len ? ENG_NOTE_WRAP : 0u);
    }
}
/* pattern p of Steps module m shifted d steps round its length (pattern-ops.ts rotatePattern, D-848) in the engine and the
 * running binary: with note 0..127 only that drum row's notes (the P-locks stay on their steps), else every note and
 * the P-locks. A track without p gets it first from its pattern 1 (D-542), or from the one it plays when it plays p picked
 * from that one (D-1990; the engine's first edit brings that one's locks). 0 done (*len: the pattern's length), -2 that
 * copy would pass ENG_MAX_NOTES, -3 ENG_MAX_LOCKS, -4 the binary has no room. Refused, nothing changes: the notes before
 * wait at m1_up's start, which the spill leaves alone (pl_mark) */
static __attribute__((noinline)) int pl_rotate(uint32_t m, uint32_t p, int note, int32_t d, uint32_t *len)   /* (not inlined: #1452) */
{
    uint32_t w[TRACK_NOTES_MAX];
    uint8_t lk[7u * ENG_PAT_LOCKS];
    uint32_t nt = (uint32_t)eng_steps_count(), t, q, j, n, c = 0, L, words = 0, locks = (uint32_t)eng_locks_count();
    const uint32_t *src;
    pl_mark_t mk;
    int made, ok = 1;
    uint32_t s;
    if (eng_pattern_notes(m, 0, &src) < 0 || p >= ENG_PATTERNS)
        return -1;
    made = p && !eng_pattern_has(m, p);
    s = !made ? p : (int)p == eng_pattern_playing(m) ? (uint32_t)eng_pattern_slice(m) : 0u;
    L = pl_len(m, s);
    n = (uint32_t)eng_pattern_notes(m, s, &src);
    if (made) {
        for (t = 0; t < nt; t++)
            for (q = 0; q < ENG_PATTERNS; q++)
                if (!q || eng_pattern_has((uint32_t)eng_steps_module(t), q))
                    words += (uint32_t)eng_pattern_notes((uint32_t)eng_steps_module(t), q, &src);
        n = (uint32_t)eng_pattern_notes(m, s, &src);
        c = (uint32_t)eng_locks_list(m, s, lk, sizeof lk);
        if (words + n > ENG_MAX_NOTES)
            return -2;
        if (locks + c > ENG_MAX_LOCKS)
            return -3;
    }
    for (j = 0; j < n; j++)                      /* (the notes before: the undo) */
        for (q = 0; q < 4u; q++)
            m1_up[4u * j + q] = (uint8_t)(src[j] >> (8u * q));
    pl_mark(&mk, 4u * n);
    pl_rotated(src, n, L, note, d, w);
    ok &= eng_pattern_put_notes(m, p, w, n) != 0;
    for (j = 0; made && !s && j < c; j++)
        ok &= pl_copy_lock(m, p, lk + 7u * j, 0);
    if (note < 0)
        eng_locks_shift(m, p, L, d);
    ok = ok && m1_patterns_fit();
    if (ok && !p)
        ok = m1_track_fit(m, -1);
    if (ok) {
        m1_edited = 1;
        pl_unmark(&mk, 1);
        *len = L;
        return 0;
    }
    if (made) {                                  /* (undone) */
        pl_drop_locks(m, p, lk, 0, TRACK_STEPS);
        eng_pattern_drop(m, p);
    } else {
        if (note < 0)
            eng_locks_shift(m, p, L, -d);
        for (j = 0; j < n; j++)
            w[j] = (uint32_t)rd32(m1_up + 4u * j);
        (void)eng_pattern_put_notes(m, p, w, n);
    }
    (void)m1_patterns_fit();
    if (!p)
        (void)m1_track_fit(m, -1);
    pl_unmark(&mk, 0);
    return -4;
}

/* the entry after stored id `from` in the store's order (by id), 0 none */
static uint32_t pl_after(uint32_t from)
{
    pt_info_t in;
    return pt_next(from, &in) ? 0u : in.id;
}
/* the entry before stored id `from` (at most PL_KIT) in the store's order, 0 none */
static uint32_t pl_before(uint32_t from)
{
    pt_info_t in;
    return pt_prev(from, &in) ? 0u : in.id;
}

/* the entry after (dir > 0) or before stored id `from` in the store's order, round; from 0: the first or the last */
static uint32_t pl_step(uint32_t from, int dir)
{
    uint32_t id = dir > 0 ? pl_after(from) : pl_before(from ? from : PL_KIT);
    return id ? id : dir > 0 ? pl_after(0) : pl_before(PL_KIT);
}

/* ---- the editor link (proto.c) */

static void m1_pat_info(uint8_t *p)
{
    uint32_t f = pt_free_bytes(), t = pt_total_bytes();
    f = f > 0xFFFFu ? 0xFFFFu : f;
    t = t > 0xFFFFu ? 0xFFFFu : t;
    p[0] = (uint8_t)(p[0] | (pt_on ? 2u : 0u));
    p[1] = (uint8_t)bank_slots;
    p[2] = (uint8_t)f;
    p[3] = (uint8_t)(f >> 8);
    p[4] = (uint8_t)t;
    p[5] = (uint8_t)(t >> 8);
    p[11] = (uint8_t)(p[11] | (pt_on ? 2u : 0u));    /* (byte 25 bit 1: SAVE puts every pattern 2..64 into the store, #1202) */
}

/* the entries (e 0: how many); else the one after cursor `after` (0: the first) as PAT's bytes from its id on, and the
 * next cursor (0: none after): the user entries, kept copies among them, in the store's order (cursor PL_CUR_USER | the
 * store offset past the entry: one walk over the store lists them all). PAT's flags byte: bit 1 a kept copy */
#define PL_CUR_USER 0x100000u
static uint32_t m1_pat_list(uint32_t after, uint8_t *e)
{
    pt_info_t in;
    pt_hdr_t r;
    uint8_t b[6];
    uint32_t i, k, loc, next = 0;
    if (!e)
        return pt_count();
    if (!pt_on)
        return 0;
    pt_ensure();
    for (loc = after & 0xFFFFFu; !pt_iter(&loc, &r); loc += pt_size(r.len))
        if (PT_LIVE(r.magic) && !st_read(PT_BASE + loc + PT_HDR, b, sizeof b)) {
            pt_fill(&r, &in);
            next = PL_CUR_USER | (loc + pt_size(r.len));
            break;
        }
    if (!next)
        return 0;
    for (k = 0; k < 30u; k++)
        e[k] = 0;
    e[0] = (uint8_t)in.id;
    e[1] = (uint8_t)(in.id >> 8);
    e[2] = (uint8_t)in.len;
    e[3] = (uint8_t)(in.len >> 8);
    for (k = 0; k < 4u; k++) {
        e[4u + k] = (uint8_t)(in.hash >> (8u * k));
        e[8u + k] = b[1u + k];                        /* (the layout) */
    }
    e[12] = b[5];
    e[13] = in.kept ? 2u : 0u;
    for (i = 0; i < PT_NAME && in.name[i]; i++)
        e[14u + i] = (uint8_t)in.name[i];
    return next;
}

static const uint8_t *m1_pat_get(uint32_t id, uint32_t *len)
{
    pt_info_t in;
    if (id > PT_ID_MAX || pl_read(id, m1_up, sizeof m1_up, &in))
        return 0;
    *len = in.len;
    return m1_up;
}

/* len's bit 15 (proto.c PAT_PUT's PAT_KEPT): stored as a kept copy */
static uint32_t m1_pat_put(uint32_t *id, const char *name, const uint8_t *p, uint32_t len)
{
    uint32_t kept = len >> 15 & 1u;
    int rc;
    len &= 0x7FFFu;
    if (*id > PT_ID_MAX || pl_check(p, len))
        return S_RANGE;
    rc = pt_put(id, name, p, len, (int)kept);
    return rc == 0 ? S_OK : rc == -2 ? S_FULL : rc == -3 ? S_RANGE : rc == -4 ? S_MISSING : S_FLASH;
}

/* the bank's slots whose patches link stored id */
static uint32_t pl_used(uint32_t id)
{
    sl_hdr_t h;
    uint32_t s, k, at, n = 0;
    for (s = 0; s < bank_slots; s++) {
        if (sl_head(s, &h, 1) || !(sl_buf[7] & ENG_FLAG_LINKS) || !(at = eng_links_at(sl_buf, h.len)))
            continue;
        for (k = 0; k < sl_buf[at] && ((uint32_t)sl_buf[at + 2u + 3u * k] | (uint32_t)sl_buf[at + 3u + 3u * k] << 8) != id; k++)
            ;
        n += k < sl_buf[at];
    }
    return n;
}
/* the presets whose pattern or song pointers name stored id (ps_pointer_ids; a record naming it twice counts twice) */
static void pl_count_mark(uint32_t id, void *ctx)
{
    uint32_t *c = ctx;
    c[1] += id == c[0];
}
static uint32_t pl_preset_uses(uint32_t id)
{
    uint32_t c[2] = { id, 0 };
    ps_pointer_ids(pl_count_mark, c);
    return c[1];
}

static __attribute__((noinline)) uint32_t m1_pat_del(uint32_t id, uint32_t force, uint32_t *count)   /* (not inlined: off m1_handle's frame, #1745) */
{
    pt_info_t in;
    uint32_t n, k, live = 0;
    const uint8_t *e;
    int rc;
    if (id > PT_ID_MAX)
        return S_RANGE;
    if (!id || pt_stat(id, &in))
        return S_MISSING;
    if (!force && (*count = pl_used(id) + pl_preset_uses(id)) != 0)   /* (slots that link it and presets that point at it) */
        return S_USED;
    if ((rc = pt_del(id)) != 0)
        return rc == -4 ? S_MISSING : S_FLASH;
    for (e = pl_links(&n), k = 0; k < n; k++, e += 3)  /* (the running patch's links to it: inline from now on, SAVE drops
                                                        * the link) */
        if (((uint32_t)e[1] | (uint32_t)e[2] << 8) == id) {
            pl_hash[e[0]] = 0;
            live = 1;
        }
    if (live)
        pl_rewrite();
    return S_OK;
}

/* ---- presets' patterns (1.34, Q11c / Q11d, D-1677, D-1678): pattern p of a device's driving tracks mods[0 .. nt) as a
 * stored entry's payload, its locks' modules by the device's members mem[0 .. nm) and its layout word the device's
 * structure (pages_ui.c dp_pattern_payload, dp_pointers_apply; build/design/v134/fw-contract.md (a)) */

/* that payload into out (cap bytes; out 0: only counted and hashed): its length (more than cap: not all written), its
 * FNV-1a hash into *hash (as the store keeps an entry's); old: as firmware before 1.43 wrote it (pl_encode_on) */
static uint32_t pl_preset_payload(uint32_t p, const uint8_t *mods, uint32_t nt, uint32_t layout, const uint8_t *mem,
                                  uint32_t nm, uint32_t old, uint8_t *out, uint32_t cap, uint32_t *hash)
{
    pl_out_t s = { out, cap, 0, PT_FNV0 };
    pl_encode_on(p, mods, nt, layout, mem, nm, old, &s);
    *hash = s.h;
    return s.n;
}
/* stored entry id's length and hash: 0, -1 none */
static int pl_entry_stat(uint32_t id, uint32_t *len, uint32_t *hash)
{
    pt_info_t in;
    if (!pt_on || !id || id > PT_ID_MAX || pt_stat(id, &in))
        return -1;
    *len = in.len;
    *hash = in.hash;
    return 0;
}
/* stored entry id loaded into pattern p of those tracks (pl_apply_on, through m1_up; no link: the entry stays the
 * preset's, the patch holds the pattern inline until SAVE), the binary and the editor following. 0 done, 1 done with the
 * locks left out (another structure), -1 none or malformed, -2 no room */
static int pl_preset_load(uint32_t p, uint32_t id, const uint8_t *mods, uint32_t nt, uint32_t layout, const uint8_t *mem,
                          uint32_t nm)
{
    pt_info_t in;
    uint32_t t;
    int rc;
    if (!pt_on || !id || id > PT_ID_MAX || pl_read(id, m1_up, sizeof m1_up, &in)
        || (rc = pl_apply_on(p, mods, nt, layout, mem, nm, m1_up, in.len, 0)) == -1)
        return -1;
    pl_rewrite();
    for (t = 0; t < nt; t++) {
        m1_track_pattern_now(mods[t], p);
        m1_locks_now(mods[t], p);
    }
    return rc;
}
