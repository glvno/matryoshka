/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
/* Never probe a writable slot by loading it into the running engine. Check
 * all counted sections before the assignment planner walks any of them. */
static int mt_source_valid(const uint8_t *p, unsigned len)
{
    if (len < 8 || len > M1_PATCH_MAX || p[0] != 0xA1 || p[1] < ENG_WIDE || p[1] > ENG_PATCH_VERSION
        || !eng_flags_ok(p) || eng_ngrp(p) > ENG_MAX_GROUPS || eng_nmod(p) > ENG_MAX_MODULES
        || drw_ncab(p) > ENG_MAX_CABLES || (p[6] & 16u)
        || (p[7] & (ENG_FLAG_LINKS | ENG_FLAG_PATTERNS | ENG_FLAG_LOCKS | ENG_FLAG_ORIGINS))) return 0;
    unsigned maps = eng_maps_at(p, len);
    if (!maps || maps != len || !(p[6] & 32u) || !(p[7] & ENG_FLAG_EXTRAS)) return 0;
    uint8_t types[ENG_MAX_MODULES];
    eng_mset_t reaches = mset_none();
    unsigned at = eng_records_at(p, len), steps = MT_NONE, voices = 0, maps_found = 0, arp = 0, harm = 0;
    for (unsigned m = 0; m < eng_nmod(p); m++, at += eng_rec_size(p, at)) {
        unsigned type = p[at] & 127u;
        types[m] = type;
        if ((type == T_ARP && arp++) || (type == T_HARM && harm++)) return 0;
        if (type == T_PART && eng_member(p, len, m)) mset_put(&reaches, m);
        if (type == T_STEPS) steps = m;
        if (type == T_DRUMMAP) {
            unsigned src = p[at + eng_rec_size(p, at) - 1u];
            if (src < 2 || src - 2u >= eng_nmod(p)) return 0;
            int from = eng_type_at(p, len, src - 2u);
            if (from != T_STEPS && from != T_ARP) return 0;
            mset_put(&reaches, m);
            maps_found++;
        }
    }
    if (steps == MT_NONE || (!maps_found && !eng_ngrp(p))) return 0;
    for (unsigned g = 0; g < eng_ngrp(p); g++) {
        const uint8_t *r = p + eng_group_at(p, len, g);
        unsigned src = r[eng_packed(p) ? 4u : ENG_GROUP_REC - 4u];
        voices += r[0] & 15u;
        if (!eng_group_valid(r, p[1]) || voices > POLY_MAX_VOICES || src > eng_nmod(p)) return 0;
        if (!src && maps_found) continue;
        if (!src) return 0;
        int type = types[src - 1u];
        if (type != T_STEPS && type != T_ARP && type != T_HARM) return 0;
    }
    cab_t it;
    cab_open(&it, p, at);
    unsigned audio = 0, keys = 0;
    for (unsigned i = drw_ncab(p); i; i--) {
        uint16_t c[4];
        cab_next(&it, c);
        if (c[0] >= eng_nmod(p) || c[2] >= eng_nmod(p) || c[0] == c[2]) return 0;
        int from = types[c[0]], to = types[c[2]];
        if (from == T_FM1 && c[1] <= FM1_O_VEL) return 0;
        if (c[1] >= DEFS[from].nout || c[3] >= DEFS[to].nin) return 0;
        if (to == T_OUTPUT && c[3] <= OUTPUT_I_R && from != T_FM1) audio++;
        if (to == T_STEPS && c[3] == STEPS_I_KEYS) {
            if (!((from == T_FM1 && c[1] == FM1_O_KEYS) || (from == T_HARM && c[1] == HARM_O_KEYS))) return 0;
            keys++;
        }
    }
    if (!audio || keys != 1) return 0;
    /* Device membership is not evidence that the player reaches Output.
     * Follow the signal edges too, independently of cable record order. */
    int changed;
    do {
        changed = 0;
        cab_open(&it, p, at);
        for (unsigned i = drw_ncab(p); i; i--) {
            uint16_t c[4];
            cab_next(&it, c);
            if (!mset_has(reaches, c[0]) || mset_has(reaches, c[2])) continue;
            mset_put(&reaches, c[2]);
            changed = 1;
        }
    } while (changed);
    for (unsigned m = 0; m < eng_nmod(p); m++)
        if (types[m] == T_OUTPUT && !mset_has(reaches, m)) return 0;
    mt_plan_t q = {.add = {.p = p, .len = len}, .steps = MT_NONE};
    unsigned main = 0, output = 0;
    if (mt_map_part(&q, &q.add, &main, &output)) return 0;
    eng_mset_t refs = mset_none();
    return !mt_card_refs(&q.add, &refs);
}
