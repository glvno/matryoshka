/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
/* On validated binaries only. Use the eventual module map as a disjoint-set
 * forest. Nothing about a track's members, players, or rack has to be in
 * record order. A track being replaced may share only Main and Output. */
static unsigned mt_root(uint16_t *mm, unsigned m)
{
    while (mm[m] != m) {
        mm[m] = mm[mm[m]];
        m = mm[m];
    }
    return m;
}

static void mt_join(uint16_t *mm, unsigned a, unsigned b)
{
    mm[mt_root(mm, b)] = (uint16_t)mt_root(mm, a);
}

static unsigned mt_device_members(const uint8_t *p, unsigned at, unsigned *n, unsigned *run, unsigned *from)
{
    at += 6u + p[at + 5u];
    at += 1u + 2u * p[at];
    return at + eng_members(p, at, n, run, from);
}

/* A device can own disconnected members, including other assemblies. An
 * effect belongs to its drawer even if no cable reaches its jacks. */
static int mt_devices(mt_input_t *s, uint16_t *member)
{
    const uint8_t *p = s->p;
    unsigned at = eng_section_at(p, s->len, ENG_SEC_EXTRAS);
    if (!at || at >= s->len || !(p[6] & 32u) || !(p[7] & ENG_FLAG_EXTRAS))
        return -1;
    unsigned nd = p[at++];
    if (nd > DRW_DEVS)
        return -MT_DEVICES;
    uint8_t track[DRW_DEVS];
    _Static_assert(ENG_FX_EFFECTS <= DRW_DEVS, "rack indices fit the device scratch");
    for (unsigned d = 0; d < nd; d++) {
        unsigned n, run, first;
        track[d] = p[at];
        at = mt_device_members(p, at, &n, &run, &first);
        if (!n)
            return -1;
        for (unsigned i = 0; i < n; i++) {
            unsigned m = eng_member_id(p, first, run, i);
            if (m >= eng_nmod(p))
                return -1;
            if (i)
                mt_join(s->mm, member[d], m);
            else
                member[d] = (uint16_t)m;
        }
    }
    for (unsigned d = 0; d < nd; d++) {
        if (track[d] >= ENG_KEYS_UNREACHED)
            continue;
        unsigned t = track[d] & ~ENG_KEYS_UNREACHED_TRACK;
        if (t >= nd)
            return -1;
        mt_join(s->mm, member[d], member[t]);
    }
    if (p[7] & (ENG_FLAG_FX_BUS >> 8)) {
        at = eng_section_at(p, s->len, ENG_SEC_FX);
        if (p[1] < 66u || !at)
            return -1;
        unsigned ne = p[at++];
        for (unsigned i = 0; i < ne; i++) {
            if (p[at] >= nd)
                return -1;
            track[i] = p[at];
            at += 2u + p[at + 1u];
        }
        for (unsigned d = p[at++]; d; d--, at += 3u) {
            unsigned first = p[at + 1u], end = first + p[at + 2u];
            if (end > ne) return -1;
            if (p[at] == ENG_RACK_OUTPUT) continue;
            if (p[at] >= nd) return -1;
            for (unsigned i = first; i < end; i++)
                mt_join(s->mm, member[p[at]], member[track[i]]);
        }
    }
    return (int)nd;
}

static int mt_map_part(mt_plan_t *q, mt_input_t *s, unsigned *main, unsigned *output)
{
    const uint8_t *p = s->p;
    uint16_t *mm = s->mm, steps[ENG_MAX_TRACKS], member[DRW_DEVS];
    unsigned panel = MT_NONE, out = MT_NONE, nt = 0;
    int add = s == &q->add;
    if (s->len < 8u || p[1] < ENG_COUNTED || !eng_flags_ok(p) || eng_nmod(p) > ENG_MAX_MODULES)
        return -1;
    unsigned nm = eng_nmod(p);
    for (unsigned m = 0; m < nm; m++)
        mm[m] = (uint16_t)m;
    unsigned at = eng_records_at(p, s->len);
    for (unsigned m = 0; m < nm; m++) {
        unsigned type = p[at] & 127u, g = eng_member(p, s->len, m);
        at += eng_rec_size(p, at);
        if (type == T_FM1 || type == T_OUTPUT) {
            unsigned *id = type == T_FM1 ? &panel : &out;
            if (*id != MT_NONE)
                return -1;
            *id = m;
        } else if (type == T_STEPS) {
            if (nt == ENG_MAX_TRACKS)
                return -MT_TRACKS;
            steps[nt++] = (uint16_t)m;
        } else if (type == T_DRUMMAP && p[at - 1u] >= 2u) {
            if (p[at - 1u] - 2u >= nm) return -1;
            mt_join(mm, m, p[at - 1u] - 2u);
        }
        if (g) {
            if (g > eng_ngrp(p)) return -1;
            unsigned src = eng_group_at(p, s->len, g - 1u) + (eng_packed(p) ? 4u : ENG_GROUP_REC - 4u);
            if (p[src] > nm) return -1;
            if (p[src])
                mt_join(mm, m, p[src] - 1u);
        }
    }
    if (panel == MT_NONE || out == MT_NONE || (add ? nt != 1 : q->target > nt || (q->remove && q->target == nt)))
        return -1;
    if (!add && q->target == nt && nt == ENG_MAX_TRACKS)
        return -MT_TRACKS;
    cab_t it;
    cab_open(&it, p, at);
    for (unsigned i = drw_ncab(p); i; i--) {
        uint16_t c[4];
        cab_next(&it, c);
        if (c[0] >= nm || c[2] >= nm) return -1;
        if (c[0] != panel && c[2] != out)
            mt_join(mm, c[0], c[2]);
    }
    int nd = mt_devices(s, member);
    if (nd < 0)
        return nd;
    /* Flatten before reusing the map. Existing shared buses stay intact.
     * Only the component being removed needs an exclusive player. */
    unsigned roots = 0;
    for (unsigned m = 0; m < nm; m++) {
        unsigned root = mt_root(mm, m);
        mm[m] = (uint16_t)root;
        if ((m == panel || m == out) != (root == panel || root == out))
            return -1;
        roots += root == m;
    }
    if ((add && roots != 3u) || mm[panel] == mm[out])
        return -1;
    unsigned player = add ? steps[0] : q->target == nt ? MT_NONE : steps[q->target];
    unsigned drop = !add && player != MT_NONE ? mm[player] : MT_NONE;
    for (unsigned i = 0; i < nt; i++)
        if (steps[i] != player && mm[steps[i]] == drop)
            return -1;
    if (q->add.len && !add && drop != MT_NONE) {
        unsigned rec = eng_records_at(p, s->len);
        for (unsigned m = 0; m < nm; m++, rec += eng_rec_size(p, rec)) {
            unsigned type = p[rec] & 127u;
            if (mm[m] != drop || (type != T_ARP && type != T_HARM)) continue;
            unsigned k = type == T_HARM;
            if (q->processor[k]) return -1;
            q->processor[k] = (uint16_t)(m + 1u);
        }
    }
    for (int d = 0; d < nd; d++) {
        unsigned m = member[d];
        s->dm[d] = mm[m] == drop || (add && (m == panel || m == out)) ? 255 : (uint8_t)q->ndev++;
        if (add && (q->processor[0] || q->processor[1])) {
            unsigned end, n, run, first, at = drw_extra_at(p, s->len, d, &end);
            if (!at) return -1;
            mt_device_members(p, at, &n, &run, &first);
            for (unsigned i = 0; i < n; i++)
                if (eng_member_id(p, first, run, i) == player) q->step_device = s->dm[d];
        }
    }
    /* A bare instrument has no players of its own. Keep the track's
     * processors; give them their own pages beside the new Steps device. */
    if (!add) {
        for (unsigned k = 0; k < 2; k++)
            if (q->processor[k] && !q->incoming[k])
                mm[q->processor[k] - 1u] = MT_NONE;
    }
    const uint16_t *proc = add ? q->incoming : q->processor;
    if (proc[1] && (!add || !q->processor[1])) {
        cab_open(&it, p, at);
        for (unsigned i = drw_ncab(p); i; i--) {
            uint16_t c[4];
            cab_next(&it, c);
            if (c[0] + 1u == proc[1] && c[2] == player && c[3] == STEPS_I_KEYS)
                q->pre_harm = 1;
        }
    }
    for (unsigned m = 0; m < nm; m++) {
        if (add && (m == panel || m == out))
            mm[m] = (uint16_t)(m == panel ? *main : *output);
        else if (add && m == player && q->steps != MT_NONE)
            mm[m] = (uint16_t)q->out_steps;
        else if (mm[m] == drop && (m != player || q->remove))
            mm[m] = MT_NONE;
        else
            mm[m] = (uint16_t)q->nmod++;
    }
    if (!add) {
        *main = mm[panel];
        *output = mm[out];
        q->steps = player;
    }
    q->out_steps = player == MT_NONE ? MT_NONE : mm[player];
    return 0;
}

static int mt_plan_build(mt_plan_t *q)
{
    unsigned main = 0, output = 0;
    if (!!q->remove + !!q->silent + !!q->add.len != 1)
        return -1;
    q->nmod = q->ndev = 0;
    memset(q->old.dm, 255, sizeof q->old.dm);
    memset(q->add.dm, 255, sizeof q->add.dm);
    if (q->add.len) {
        const uint8_t *p = q->add.p;
        unsigned at = eng_records_at(p, q->add.len);
        for (unsigned m = 0; m < eng_nmod(p); m++, at += eng_rec_size(p, at)) {
            unsigned type = p[at] & 127u;
            if (type != T_ARP && type != T_HARM) continue;
            unsigned k = type == T_HARM;
            if (q->incoming[k]) return -1;
            q->incoming[k] = (uint16_t)(m + 1u);
        }
    }
    int rc = mt_map_part(q, &q->old, &main, &output);
    if (!rc && q->add.len)
        rc = mt_map_part(q, &q->add, &main, &output);
    if (rc)
        return rc;
    for (unsigned k = 0; k < 2; k++)
        q->ndev += q->processor[k] && !q->incoming[k];
    if (q->silent) {
        if (q->steps == MT_NONE)
            q->out_steps = q->nmod++;
        q->ndev++;
    }
    if (q->nmod > ENG_MAX_MODULES) return -(int)q->nmod;
    return q->ndev > DRW_DEVS ? -MT_DEVICES : 0;
}
