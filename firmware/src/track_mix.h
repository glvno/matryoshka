/* SPDX-License-Identifier: GPL-3.0-only */
/* A Steps ordinal follows keys, signals and inserts to the first common bus.
 * Keep the writer's module and port, never a physical block number: several
 * writers can use the same storage in one render. */
#define MIX_SHARED 31u
static volatile uint8_t mix_levels[ENG_MAX_TRACKS] ENG_NOINIT;
/* LEGACY has room in regular RAM instead of the pool. Both layouts
 * keep the same reserve for patch storage and audio. */
typedef struct { int32_t gain[ENG_MAX_TRACKS], step[ENG_MAX_TRACKS]; } mix_ramps_t;
#if FM1_LAYOUT
static mix_ramps_t mix ENG_POOL;
#else
static mix_ramps_t mix;
#endif

static inline unsigned mix_level(unsigned ordinal) { return mix_levels[ordinal]; }
static inline void mix_set(unsigned ordinal, unsigned percent) { mix_levels[ordinal] = (uint8_t)percent; }
static int32_t mix_gain(unsigned percent) { return (int32_t)((percent * ENG_ONE + 50u) / 100u); }

static unsigned mix_join(unsigned a, unsigned b)
{
    return a && b && a != b ? MIX_SHARED : a | b;
}

/* A utility output (Scale, Math) wired to L/R also carries audio. Elsewhere
 * leave key, gate and modulation signals out of the level control. */
static unsigned mix_ports(unsigned c)
{
    unsigned m = E.from_m[c], d = E.to_m[c];
    /* Only Main has output numbers beyond 15, and they are controllers. */
    unsigned ports = (1u << E.from_p[c]) & 0xffffu;
    int r = cab_rport(c);
    if (r >= 0) ports |= 1u << r;
    return E.node[d].type == T_OUTPUT && CAB_TP(c) <= OUTPUT_I_R ? ports : ports & DEF_AOUT[E.node[m].type];
}

static void mix_init(const uint8_t *levels)
{
    unsigned changed;
    for (unsigned t = 0; t < E.ntrk; t++) {
        mix_set(t, levels[t]);
        mix.gain[t] = mix_gain(levels[t]);
    }
    for (unsigned m = 0; m < E.nmod; m++) {
        E.node[m].mix_owner = 0;
        E.node[m].mix_exit = 0;
    }
    if (!E.ntrk) return;
    /* The order usually needs a single forward walk. Feedback and key
     * sources outside that order converge too: 0 -> one player -> shared. */
    do {
        changed = 0;
        for (unsigned k = 0; k < E.norder; k++) {
            unsigned m = E.order[k], a = E.node[m].mix_owner;
            const node_t *nd = &E.node[m];
            if (nd->type == T_STEPS)
                a = nd->trk + 1u;
            else if (nd->type == T_OUTPUT)
                a = MIX_SHARED;
            else {
                unsigned src = E.grp[nd->grp].src;
                if (nd->type == T_DRUMMAP && nd->ksrc >= 2u) src = nd->ksrc - 1u;
                if (src) a = mix_join(a, E.node[src - 1u].mix_owner);
                for (unsigned j = cab_in0[m]; j < cab_in0[m + 1u]; j++) {
                    unsigned c = cab_in[j], f = E.from_m[c];
                    /* A dry tap feeding a return as well (808 Kit) has
                     * already taken the gain. Don't scale its return again. */
                    a = E.node[f].mix_exit & (1u << E.from_p[c]) ? MIX_SHARED : mix_join(a, E.node[f].mix_owner);
                }
            }
            changed |= E.node[m].mix_owner != a;
            E.node[m].mix_owner = (uint8_t)a;
        }
        if (changed) continue;
        for (unsigned c = 0; c < E.ncab; c++) {
            unsigned m = E.from_m[c];
            if (!E.node[m].mix_owner || E.node[m].mix_owner == MIX_SHARED || E.node[E.to_m[c]].mix_owner != MIX_SHARED) continue;
            unsigned ports = mix_ports(c) & ~E.node[m].mix_exit;
            E.node[m].mix_exit |= ports;
            changed |= ports;
        }
    } while (changed);
    for (unsigned m = 0; m < E.nmod; m++)
        if (E.node[m].mix_owner == MIX_SHARED) E.node[m].mix_exit = 0;
}

/* Latch once for both lanes and stereo halves. Live changes glide across
 * the block; a load starts at the saved gain, not at unity. */
static ENG_SMALL unsigned mix_block(unsigned n)
{
    unsigned active = 0;
    for (unsigned t = 0; t < E.ntrk; t++) {
        int32_t g = mix_gain(mix_level(t)), d = g - mix.gain[t];
        mix.step[t] = d ? d * 256 / (int32_t)n : 0;
        mix.gain[t] = g;
        active |= d || g != ENG_ONE;
    }
    return active;
}

static void mix_part(unsigned m, unsigned v, unsigned n)
{
    unsigned t = E.node[m].mix_owner - 1u;
    int32_t g = mix.gain[t], d = mix.step[t];
    if (g == ENG_ONE && !d) return;
    const node_t *nd = &E.node[m];
    const inst_t *it = &inst_pool[nd->inst0 + v];
    for (unsigned ports = E.node[m].mix_exit; ports; ports &= ports - 1u) {
        esig_t *y = it->out[__builtin_ctz(ports)];
        for (unsigned i = 0; i < n; i++)
            y[i] = mul16(y[i], g - ((d * (int32_t)(n - 1u - i)) >> 8));
    }
    if (d) sig_forget(nd, it);
}
