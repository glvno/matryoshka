/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once

/* Both MODERN images use layout 1. Only these held shortcuts move; button taps,
 * GLO's settings and the page LEDs always belong to their physical buttons. */
#ifdef FM1_MODERN146
#include "controls146.h"
#define HL_TRACKS HL_GLO
#define HL_PALETTE HL_ENV
#define HL_SONG_KEYS HL_PLAY
#else
#include "controls.h"
#define HL_TRACKS HL_ENV
#define HL_PALETTE HL_GLO
#define HL_SONG_KEYS HL_SEQ
#endif
#define BTN_TRACKS HL_BTN[HL_TRACKS]
#define BTN_PALETTE (ctl_modern ? HL_BTN[HL_PALETTE] : BTN_HOME)
