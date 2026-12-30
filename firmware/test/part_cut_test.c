#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "engine.c"

static esig_t samples[252][ENG_BLOCK];
static esig_t *ports[126][2];
static node_t nodes[ENG_MAX_MODULES];

static void fades(unsigned sources, unsigned dual, unsigned alias, unsigned n, unsigned emergency)
{
    memset(&E, 0, sizeof E);
    memset(nodes, 0, sizeof nodes);
    E.node = nodes;
    memset(&dummy_room, 0, sizeof dummy_room);
    memset(eng_arena, 0, sizeof eng_arena);
    grp_t groups[3] = {0};
    E.grp = groups;
    E.ngrp = 2;
    E.grp[1].parts = E.grp[2].parts = 1;
    E.grp[1].pv0 = 1;
    E.grp[2].pv0 = 2;
    E.pv[2].gate = E.pv[2].on = 1;
    cap_cut = cap_nroot = 0;
    cap_poly = 3;
    cap_n = 7;
    shed_group = emergency ? 1 : 0;
    shed_part = 0;
    render_ix_t *ix = &dummy_room.render;
    E.node[sources].type = T_MIXER;
    E.node[sources].ninst = dual ? 2 : 1;
    E.node[sources + 1].type = T_ADSR;
    E.node[sources + 1].inst0 = sources + 1;
    inst_pool[sources + 1].s.adsr.stage = 3;
    inst_pool[sources + 1].s.adsr.v = ENG_ONE;
    ix->env[0] = sources + 1;
    ix->env_end[1] = ix->env_end[2] = 1;
    for (unsigned m = 0; m < sources; m++) {
        E.node[m].type = dual ? T_PAN : T_VCA;
        E.node[m].grp = 1;
        E.node[m].inst0 = m + 1;
        inst_pool[m + 1].out = ports[m];
        inst_pool[m + 1].out[0] = samples[2 * m];
        inst_pool[m + 1].out[1] = samples[2 * m + !alias];
        for (unsigned side = 0; side < 2; side++)
            for (unsigned i = 0; i < ENG_BLOCK; i++)
                samples[2 * m + side][i] = (i == 6 ? 128 : 256) * (int)(m + 1) * (side ? -1 : 1);
    }
    E.ncab = ENG_MAX_CABLES;
    for (unsigned c = 0; c < E.ncab; c++) {
        E.from_m[c] = c < sources ? c : sources - 1;
        E.to_m[c] = sources;
        ix->exit_cab[c] = c;
    }
    ix->exit_end[1] = ix->exit_end[2] = E.ncab;
    voice_cap(n, emergency ? 0 : 1);
    assert(E.pv[1].idle && E.pv[2].on && cap_cut == 1);
    assert(!inst_pool[sources + 1].s.adsr.stage && !inst_pool[sources + 1].s.adsr.v);
    for (unsigned m = 0; m < sources; m++)
        for (unsigned side = 0; side < 2; side++)
            for (unsigned i = 0; i < ENG_BLOCK; i++) {
                int last = 128 * (int)(m + 1) * (side ? -1 : 1);
                int expected = (i == 6 ? last : 2 * last);
                if (i < n && (!side || (dual && !alias)))
                    expected = last * (int)(n - 1 - i) / (int)n;
                assert(samples[2 * m + side][i] == expected);
            }
    voice_cap(n, 0);
    assert(!cap_cut);
    for (unsigned m = 0; m < sources; m++)
        for (unsigned i = 0; i < ENG_BLOCK; i++) {
            assert(!samples[2 * m][i]);
            if (dual && !alias) assert(!samples[2 * m + 1][i]);
        }
}

int main(void)
{
    const unsigned sources[] = {1, 9, 126};
    const unsigned lengths[] = {0, 1, 4, ENG_BLOCK};
    for (unsigned s = 0; s < 3; s++)
        for (unsigned n = 0; n < 4; n++)
            for (unsigned dual = 0; dual < 2; dual++)
                for (unsigned alias = 0; alias <= dual; alias++)
                    for (unsigned emergency = 0; emergency < 2; emergency++)
                        fades(sources[s], dual, alias, lengths[n], emergency);
    puts("ok   one fade per outgoing buffer, normal limiting and emergency shedding");
    return 0;
}
