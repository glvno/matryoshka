/* SPDX-License-Identifier: GPL-3.0-only */
/* tools/engine_exact.sh builds the exact_*.c tests against BASE's engine too: parameter j's default of type t in either
 * defs.h (#1904: a byte per parameter into DEF_VALS, read by def_pdef; before it, def_t pdef held the 32-bit values) */
#ifdef def_pdef
#define EXACT_DEF(t, j) def_pdef(&DEFS[t], j)
#else
#define EXACT_DEF(t, j) DEFS[t].pdef[j]
#endif
