/* SPDX-License-Identifier: GPL-3.0-only */
/* Exercise the graph independently of the binary reader. Two reverse chains keep both lanes
 * busy, with more than 255 copies on one lane. Every Scale adds a distinct contribution. */
#include <assert.h>
#include <stdio.h>
#include "lanes_host.h"
#include "../src/engine.c"

int main(void)
{
    static uint16_t order[320], outputs[2];
    static int32_t params[320][2];
    static grp_t group;
    load_scratch_t s;
    int32_t l[ENG_BLOCK], r[ENG_BLOCK];
    E.grp = &group;
    E.nmod = 320;
    E.node = arena_nodes(E.nmod);
    E.order = order;
    E.outputs = outputs;
    assert(E.node && arena_inst(321) == 0);
    arena_schedule();
    for (unsigned m = 0; m < E.nmod; m++) {
        node_t *nd = &E.node[m];
        nd->type = m >= 318 ? T_OUTPUT : m == 290 || m == 317 ? T_CONST : T_SCALE;
        nd->inst0 = m + 1;
        nd->ninst = 1;
        assert(arena_ports(nd, &DEFS[nd->type]));
        inst_t *it = &inst_pool[nd->inst0];
        it->eff = nd->par = params[m];
        it->effok = 1;
        params[m][0] = nd->type == T_CONST ? m + 1 : ENG_ONE;
        params[m][1] = m + 1;
        if (nd->type != T_CONST) {
            nd->conn = 1;
            E.cab[E.ncab].from = CAB_END(m == 319 ? 0 : m == 318 ? 291 : m + 1, 0);
            E.cab[E.ncab++].to = CAB_END(m, 0);
        }
    }
    cab_index();
    order_walk(s.rd.st, s.rd.member, s.rd.next);
    assert(E.norder == 320);
    sched_build(&s, SCH_FAST);
    assert(sch.on && (sch.n[0] > 255 || sch.n[1] > 255));
    assert(sch_woke(0) == sch.n[0] && sch_woke(1) == sch.n[1]);
    assert(bufs_place(NULL, 0, s.ln.pos, s.ln.seg_end) == 0);
    for (unsigned c = 0; c < E.ncab; c++)
        inst_pool[E.node[CAB_TM(c)].inst0].in[0] = inst_pool[E.node[CAB_FM(c)].inst0].out[0];
    for (unsigned i = 0; i < E.norder; i++)
        if (E.node[E.order[i]].type == T_OUTPUT)
            E.outputs[E.nout++] = E.order[i];
    idle_index();
    render_sched(ENG_BLOCK);
    out_block(l, r, ENG_BLOCK);
    for (unsigned i = 0; i < ENG_BLOCK; i++)
        assert(l[i] == 318 * 319 / 2 && r[i] == l[i]);
    printf("320 connected modules; lanes %u/%u; %u physical buffers\n", sch.n[0], sch.n[1], E.nphys);
    return 0;
}
