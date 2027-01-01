/* SPDX-License-Identifier: GPL-3.0-only */
/* Exercise the lane directly, independently of the patch reader's address limit. */
#include <assert.h>
#include <stdio.h>
#include "lanes_host.h"
#include "../src/engine.c"

int main(void)
{
    static const unsigned ids[] = {0, 31, 126, 254, 255, 256, 287, 382};
    static node_t nodes[383];
    static grp_t group;
    static int32_t values[8][8], samples[8][8];
    static esig_t *ports[8][8];
    assert(arena_inst(65) == 0);   /* spare plus eight groups of eight copies */
    arena_schedule();
    E.node = nodes;
    E.grp = &group;
    for (unsigned i = 0; i < 8; ++i) {
        unsigned m = ids[i];
        node_t *nd = &nodes[m];
        nd->type = T_CONST;
        nd->inst0 = 1 + 8 * i;
        nd->ninst = 8;
        for (unsigned v = 0; v < 8; ++v) {
            inst_t *it = &inst_pool[nd->inst0 + v];
            values[i][v] = 1 + 8 * m + v;
            ports[i][v] = &samples[i][v];
            it->out = &ports[i][v];
            it->eff = &values[i][v];
            it->effok = 1;
            uint16_t route = render_route(m, v);
            uint16_t flagged = route | SCH_PUB | SCH_CHECK | SCH_SUM | SCH_FLAW;
            assert(SCH_MODULE(flagged) == m && (flagged & 7u) == v);
            sch.it[sch.n[0]++] = route | SCH_PUB;
        }
    }
    /* A truncated index overwrites the low alias and never touches the high copy. */
    sch_lane(0, 1);
    assert(sch_prog[0].done == 64);
    for (unsigned i = 0; i < 8; ++i)
        for (unsigned v = 0; v < 8; ++v) {
            assert(samples[i][v] == values[i][v]);
            samples[i][v] = 0;
        }
    /* The full item path is also used when the worker gives up its lane. */
    sch_ctx_t ctx = {0};
    for (unsigned i = 0; i < 64; ++i) {
        sch_item(i, 1, &ctx);
        assert(samples[i / 8][i % 8] == values[i / 8][i % 8]);
    }
    puts("64 distinct copies dispatched on lane and full item paths");
    return 0;
}
