/* SPDX-License-Identifier: GPL-3.0-only */
/* tools/engine_exact.sh builds the exact_*.c tests against BASE's engine too: parameter j's default and range of type t in
 * either defs.h (#1904: a byte per parameter into DEF_VALS, read by def_pdef; before it, def_t pdef held the 32-bit values;
 * then a byte per parameter naming its kind in the PAR_ rows, read by def_pmin and def_pmax; before it, def_t pmin and pmax) */
/* Kernel fixtures skip eng_load. Older engines already carry the arrays inside inst_t. */
#ifdef PORT_HOST_EXTRA
#define EXACT_INST { .in = (const esig_t *[MAX_IN]){0}, .out = (esig_t *[MAX_OUT]){0} }
#else
#define EXACT_INST {0}
#endif
#ifdef def_pdef
#define EXACT_DEF(t, j) def_pdef(&DEFS[t], j)
#else
#define EXACT_DEF(t, j) DEFS[t].pdef[j]
#endif
#ifdef def_pmin
#define EXACT_MIN(t, j) def_pmin(&DEFS[t], j)
#define EXACT_MAX(t, j) def_pmax(&DEFS[t], j)
#else
#define EXACT_MIN(t, j) DEFS[t].pmin[j]
#define EXACT_MAX(t, j) DEFS[t].pmax[j]
#endif
