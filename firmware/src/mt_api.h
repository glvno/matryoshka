/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#define MT_CONTROLS 1
static int mt_key_of(unsigned ordinal);
static int mt_ordinal(int key);
static const char *mt_label(int key);
static void mt_choose(int key);
static void mt_turn(int delta);
static void mt_commit(void);
static void mt_cancel(void);
static void mt_delete(int key);
#ifndef MT_EDITOR_ONLY
static int line_notice(int m);
#endif
