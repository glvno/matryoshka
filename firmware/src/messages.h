/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* The words the top bar, the toasts and the footer show that the host tests (firmware/test/panel_test.c and the
 * *_test.h it includes) compare: one place to reword each. A message built from parts has its fixed parts here; the
 * code adds the name or number between them (and a test its expected one, by C's string concatenation). A nudge stays
 * within 26 characters (D-249), the bar within 38 (ui.c bar_text). ui.c includes this. */
#ifndef MESSAGES_H
#define MESSAGES_H

/* the keys and the arming (pages_ui.c dev_arm, seq_ui.c seq_arm_key, seq_leave) */
#define MSG_KEYS_WIRED "KEYS WIRED"                     /* the bar's, as the last device is disarmed */
#define MSG_NO_KEYS_REACH "NO KEYS REACH THIS DEVICE"
#define MSG_NOTHING_TAKES_KEYS "NOTHING HERE TAKES KEYS"
#define MSG_NO_KEYS_REACH_M "NO KEYS REACH IT"          /* MODERN's refusals, short, say where to go when the FM-1 has a place (D-1978) */
#define MSG_NOTHING_TAKES_KEYS_M "TAKES NO KEYS"
#define MSG_ARMED " ARMED"                              /* after a device's or a track's name */
#define MSG_DISARMED " DISARMED"
#define MSG_ARMED_PLUS " + "                            /* a device + the track that came along: DRUM MAP + DRUMS ARMED */
#define MSG_STAYS_ARMED " STAYS ARMED"
#define MSG_ROW_ARMED "ARMED"                           /* the environment's row status (pages_ui.c env_status) */
#define MSG_ROW_WIRED "WIRED"

/* the device's presets (pages_ui.c) */
#define MSG_PRESET "PRESET "                            /* then the preset's name */
#define MSG_STORED_SHORT "STORED SHORT: SEE EDITOR"
#define MSG_PRESET_DELETED "PRESET DELETED: SOUND KEPT"
#define MSG_PATTERN_KEPT "PATTERN KEPT: EDITED"        /* a preset's pattern or song not put over an edited one (D-1677) */
#define MSG_NONE_PATCHES "NONE. HOME+PRESET: PATCHES"
#define MSG_OLD_PATCH "OLD PATCH: SEND + SAVE IT"
#define MSG_NONE_YET "NONE YET: ENV+SAVE STORES"
#ifdef FM1_MODERN146
#define MSG_TRACK_BTN "GLO"
#define MSG_PATCH_BTN "ENV"
#else
#define MSG_TRACK_BTN "ENV"
#define MSG_PATCH_BTN "GLO"
#endif
#define MSG_NONE_PATCHES_M "PATCHES: HOLD " MSG_PATCH_BTN
#define MSG_INSTRUMENT_M MSG_TRACK_BTN " + PRESET: INSTRUMENT"
#define MSG_PATTERNS_M "PATTERNS: HOLD SEQ"
#define MSG_PATTERNS_KEYS_M "PATTERNS: BLACK KEYS"
#define MSG_ARM_WHERE_M "ARM: REC ON STEPS/TRACKS"
#define MSG_FX_WHERE_M "FX: ON A DEVICE PAGE"               /* MODERN: FX on STEPS or SONG, where it has no job (D-2004) */
#define MSG_LFO_WHERE_M "LFO: WHILE RECORDING"
#define MSG_TRACK_NOT_RECORDING "TRACK NOT RECORDING"
#define MSG_ONE_PITCH_M "HOLD ONE LIT KEY"
#define MSG_RELEASE_PITCH_M "RELEASE KEY FOR MICRO"
#define MSG_NO_HIT_M "NO NOTE TO COPY"
#define MSG_END_STEP_M "END STEP RECORD FIRST"
#define MSG_ENTRY_BARS_M "BARS IS THE ENTRY'S LENGTH"
#define MSG_OCT_WHERE_M "OCTAVE: ON THE PAGES"               /* MODERN: OCT let go in the settings, where it changes nothing */
#define MSG_BARS_M "BARS IS THE SONG'S LENGTH"              /* MODERN: SONG's K4, under its BARS cap, turns nothing */
#define MSG_NO_ROW_M "NO ROW ON THIS KNOB HERE"             /* MODERN: K1..K4 with nothing on them on this page */
#define MSG_LOCK_PAGES_M "SELECT: LOCK PAGES"               /* MODERN: ALGO on a selected step's stop of one page */
#define MSG_NONE_YET_M "STORE ONE: HOLD SAVE"         /* MODERN: SAVE held + the device's black key stores it (D-1978) */
#define MSG_COPY_WHERE_M "COPY PATTERNS: ON STEPS"     /* MODERN: SAVE held + a white key off the sequencer's pages (D-2032) */
#define MSG_COPY_KEYS_M "COPY PATTERNS: BLACK KEYS"    /* MODERN: .. on one with no copy for it: SAVE + a black key copies the pattern */
#define MSG_ENTRY_WHERE_M "SELECT AN ENTRY: HOLD SEL"  /* MODERN: SAVE + a white key on SONG, no entry selected */
#define MSG_STORE_WHERE_M "STORE PRESETS: ON DEVICES"  /* MODERN: SAVE held + a black key off a device page (D-2033) */
#define MSG_STEP_WHERE_M "SELECT A STEP: HOLD SEL"     /* MODERN: a key held on the roll + K1..K4 or ARP: a note, not a step (D-2036) */
#define MSG_OLD_ROW "OLD PATCH: SET IN EDITOR"         /* a row its format cannot hold (pages_ui.c row_old, D-1041) */
#define MSG_SET_IN_EDITOR "SET IN THE EDITOR"          /* a row only a load sets (pages_ui.c row_fixed) */
#define MSG_DELAY_MAX "DELAY MAX: SET IN EDITOR"       /* a turn or a preset past the time a Delay's line holds */
#define MSG_DELAY_MAX_M "EDIT + TIME: LONGER MAX"      /* .. MODERN: how to make it longer (line_edit.h) */
#define MSG_FIT "EDIT + TURN: FIT MEMORY"              /* MODERN: a Stereo utility's DL or DR past its lines */
#define MSG_HOLD_EDIT "HOLD EDIT AND TURN IT"          /* MODERN: .. a Delay's length, set with EDIT held (line_edit.h) */
#define MSG_FX_MEMORY "NOT ENOUGH MEMORY FOR FX"       /* an effect whose memory was given back while it was off */
#define MSG_EFFECT_MISSING "EFFECT MISSING "            /* then its structure (8 hex digits): a drawer preset's effect the
                                                         * FM-1 has no definition of (drawer.c, fw-contract.md (b)) */
#define MSG_DRAWER_KEPT "FX DRAWER NOT REBUILT"         /* a drawer preset whose drawer the patch cannot take (drawer.c) */
#define MSG_WT_SINE "WAVETABLE PLAYS SINE: MEMORY FULL"   /* a patch whose Wavetable has no room for its tables (D-1475) */

/* the panel (panel.c) */
#define MSG_BANK_EMPTY "BANK EMPTY"
#define MSG_ALL_STEPS_SHOWN "ALL 16 STEPS SHOWN"
#define MSG_NOT_USED ": NOT USED IN PATCH"              /* after the button's name */
#define MSG_NO_FX "NO FX IN THE RACK"                  /* FX with no effect for here (fx_button) */
#define MSG_FX_TOGGLE_ONLY "SWITCH IT WITH A TOGGLE"   /* SEL on an effect the FM-1 switches by bypass only, or on a canvas
                                                         * device of effect modules it knows no targets of (fx_sel_switch) */
#define MSG_ON " ON"                                    /* after a button's or a track's name */
#define MSG_OFF " OFF"
#define MSG_SIDECHAIN_OUT "SIDECHAIN OUT"              /* a Toggle of Note Outs only (a kit's SC OUT on ARP), then MSG_ON /
                                                         * MSG_OFF (owner ruling G, #1511) */
#define MSG_SENDS_TO ": "                               /* SIDECHAIN OUT ON, then where MIDI out goes now (D-1464): */
#define MSG_TO_USB "USB"                                /* a USB host, */
#define MSG_TO_BT "BT MIDI"                             /* a Bluetooth central (a Mac, an iPad), */
#define MSG_TO_LINK "FM-1 LINK"                         /* or an FM-1 over FM-1 LINK, */
#define MSG_TO_AND " + "                                /* (USB with either) */
#define MSG_TO_NONE "NOT CONNECTED"                     /* or none */
#define MIDI_OUT_USB 1u                                 /* midi_out_dests (midi_ble.c): where MIDI out goes now */
#define MIDI_OUT_BT 2u
#define MIDI_OUT_LINK 4u
#define MSG_OCTAVE "OCTAVE "                            /* then +1, 0, -1 */
#define MSG_TEMPO "TEMPO "                              /* then the bpm */
#define MSG_TURN_PRESET ": TURN PRESET"                 /* after TEMPO n, PLAY held */
#define MSG_TEMPO_MIDI_CLOCK "TEMPO: MIDI CLOCK"
#define MSG_TAP "TAP: TAP AGAIN"                        /* the tap tempo's first tap (PLAY held + GLO, D-1463) */
#define MSG_CHORD "CHORD: "                             /* then the chord's name */
#define MSG_CHORD_NONE "SINGLE NOTES"
#define MSG_DRUMS_BLACK_KEYS "DRUMS: BLACK KEYS 1-"         /* then the last black key that plays a row (panel.c, D-520) */
#define MSG_COUNT_IN "COUNT-IN"                         /* alone, then with a space and the beat: 2, or bar.beat: 2.2 */
#define MSG_PLAY_ONCE "PLAY ONCE"
#define MSG_OUT35_OFF "3.5MM OUT OFF"
#define MSG_OUT35_ON "3.5MM OUT ON"
#define MSG_QUICK_START_OFF "QUICK START OFF: GLO>SYSTEM"   /* (27 characters, D-247) */

/* sandbox mode and the editor's Live (panel.c, live.c, sandbox_ui.c) */
#define MSG_MIDI_OUT_OFF "TURN ON MIDI OUT: GLO>MIDI"   /* (26 characters: MIDI > NOTES, its first page, K2) */
#define MSG_SANDBOX_SAVE "SANDBOX: SAVE IN EDITOR"
#define MSG_SANDBOX_REC "SANDBOX: REC IN EDITOR"
#define MSG_SANDBOX_SEQ "SANDBOX: SEQ IN EDITOR"
#define MSG_SANDBOX_ENV "SANDBOX: ENV IN EDITOR"
#define MSG_SANDBOX_ARM "SANDBOX: ARM IN EDITOR"
#define MSG_SANDBOX_TEMPO "SANDBOX: TEMPO IN EDITOR"
#define MSG_SANDBOX_PATCH_STAYS "SANDBOX: PATCH STAYS"
#define MSG_LIVE_PATCH_STAYS "EDITOR LIVE: PATCH STAYS"
#define MSG_SANDBOX "SANDBOX"                           /* the footer, where the patch's name goes */
#define MSG_SANDBOX_EDITED "\005" MSG_SANDBOX           /* the same, the patch with unsaved edits: the edited dot before it
                                                         * (font_bc.c ED_DOT, #1931) */
#define MSG_BROWSER_PLAYS "THE BROWSER PLAYS THIS PATCH"

/* Save changes? before a patch change made on the panel while the patch has changes that are not saved (help_ui.c
 * help_ask_draw, #1931): SAVE CHANGES? / MONOLITH D HAS CHANGES / THAT ARE NOT SAVED. / NEXT: 02 ORACLE V, the answers,
 * THE KEYS STILL PLAY. A patch with no name: THIS PATCH; a PRESET whose next slot the page does not know (the editor's
 * FM-1 tab): THE NEXT PATCH, THE PREVIOUS PATCH */
#define MSG_ASK_TITLE "SAVE CHANGES?"
#define MSG_ASK_HAS " HAS CHANGES"
#define MSG_ASK_NOT_SAVED "THAT ARE NOT SAVED."
#define MSG_ASK_PATCH "THIS PATCH"
#define MSG_ASK_UP "THE NEXT PATCH"
#define MSG_ASK_DOWN "THE PREVIOUS PATCH"
#define MSG_ASK_SAVE "SAVE"
#define MSG_ASK_DONT "DON'T SAVE"
#define MSG_ASK_CANCEL "CANCEL"
#define MSG_ASK_KEYS "THE KEYS STILL PLAY"
#define MSG_ASK_BLACK_M "THE BLACK KEYS STILL PLAY"     /* MODERN, a drum grid on STEPS: its white keys do nothing then */

/* SAVE keeps changed devices as presets (Q13 on a factory slot, Q12 on the user's own; fm1_save.h, D-1692): the bar names
 * what it kept, fitted to the bar: SAVED: VELOUR BASS + PATTERN, SAVED: VELOUR BASS + PATCH, SAVED: 3 PRESETS + PATTERN */
#define MSG_SAVED "SAVED: "
#define MSG_SAVED_PATTERN " + PATTERN"                  /* an edited pattern went to the pattern store with its preset */
#define MSG_SAVED_PATCH " + PATCH"                      /* the slot written too (the user's copy, or a structural edit) */
#define MSG_SAVED_PRESETS " PRESETS"                    /* SAVED: 3 PRESETS, when the names do not fit */
#define MSG_SAVED_NOTHING "NOTHING TO SAVE"             /* a factory slot, nothing SAVE keeps changed (Q11a) */
#define MSG_SAVED_PAT_FULL "PATTERN STORE FULL"         /* an edited pattern could not be stored (its preset was) */

/* the palette (#1196: palette.c, pal_ui.c; the owner's wording, C1): a position's number 1..8 and a slot's 1..60 go
 * between the parts */
#define MSG_PAL "PALETTE "                              /* PALETTE 3 EMPTY: HOLD KEY, PALETTE 3: MISSING */
#define MSG_PAL_EMPTY " EMPTY: HOLD KEY"
#define MSG_PAL_MISSING ": MISSING"
#define MSG_PAL_SAVED "SAVED TO PALETTE "              /* SAVED TO PALETTE 3 */
#define MSG_PAL_SAVED_SLOT "SAVED: SLOT "              /* SAVED: SLOT 31, PALETTE 3 (a patch in no slot stored first) */
#define MSG_PAL_SAVED_AND ", PALETTE "
#define MSG_PAL_BANK_FULL "BANK FULL: NOT SAVED"
#define MSG_PAL_NEXT "NEXT: "                           /* the bar while a switch waits: NEXT: 3 BRIGHT PAD (D-942) */
#define MSG_PAL_NO_EDIT "SWITCHING AT NEXT BAR"         /* an edit refused while a switch waits (ui.c pal_refuse) */
#define MSG_PAL_SEP " | "                               /* the mirror's name: presets, then the patch (ui.c pal_label) */
#define MSG_PAL_HOLD_TO_SAVE "HOLD A BLACK KEY TO SAVE"  /* the sidebar of an empty palette, over the first three keys */
#define MSG_PAL_UNNAMED "PATCH "                        /* a patch from the editor stored with no name sent: PATCH 31 */
#define MSG_SCENE "SCENE "                              /* a scene loaded in place (#1481): SCENE 3: DROP */
#define MSG_SCENE_LEFT " LEFT OUT"                      /* SCENE 3: 2 LEFT OUT (devices whose preset did not load) */
#define MSG_SCENE_NONE "NOTHING FITS"                   /* SCENE 3: NOTHING FITS (nothing changed) */
#define MSG_SEQ_HELD "SEQ HELD +"                       /* SEQ's sidebar's title (help_ui.c seq_side_draw, D-1489) */
#define MSG_SCENE_UPDATED " UPDATED"                    /* SCENE 3 UPDATED (the hold over a scene of the patch playing) */

/* the menu (menu.c) */
#define MSG_TEST_REFUSED "TEST INPUT: REFUSED"
#define MSG_HOLD_GLO "HOLD GLO 2 S"
#define MSG_HOLD_UPDATE MSG_HOLD_GLO ": UPDATE MODE"
#define MSG_HOLD_RESET MSG_HOLD_GLO ": ERASE ALL"     /* (the bank, patterns, palette and presets: main.c defaults_now) */
#define MSG_HOLD_PADS MSG_HOLD_GLO ": CLEAR PADS"
#define MSG_LOW_BATTERY "LOW BATTERY"
#define MSG_ONE_CORE "1 CORE: POWER OFF TO RESET"      /* the second core given up (main.c c1_poll, #1702; 26 characters) */

/* the footer (pages_ui.c foot_layout, seq_ui.c seq_arm_label) */
#define MSG_FOOT_HELP "HELP: \006+\007"              /* HELP: then the OCT- and OCT+ keycaps (font_bc.c OCT_DN, OCT_UP), a
                                                         * plus between: both open the controls sheet (D-245, D-1494); the
                                                         * octave and a kit's drum bank show on their lights (oct_leds.h) */
#define MSG_ROWS "ROWS "                                /* then 1-11, 9-16, 17: the drum rows the black keys play or the grid
                                                         * shows (D-520, D-521): the bank's nudge (panel.c drum_bank_step) */
#define MSG_FOOT_OUT35_OFF "3.5MM OFF"                  /* the mark left of the battery, as SCREEN reads it */
#define MSG_FOOT_ARM "ARM "                             /* then the armed track's name */
#define MSG_FOOT_REC "REC "

/* the SEQ and SONG pages (seq_ui.c) */
#define MSG_NO_STEPS "NO STEPS MODULE"
#define MSG_NO_TRACK "NO TRACK "                        /* then the black key's track number */
#define MSG_NO_ROW "NO ROW "                            /* then the key's drum row number (SEQ held on a drum-grid track, #1510) */
#define MSG_MUTED " MUTED"                              /* after the track's name; MSG_ON when unmuted */
#define MSG_TIED "TIED"
#define MSG_TIE_OFF "TIE OFF"
#define MSG_NOTHING_TO_TIE "NOTHING TO TIE"
#define MSG_DRONE "DRONE"
#define MSG_DRONE_OFF "DRONE OFF"
#define MSG_NOTHING_TO_DRONE "NOTHING TO DRONE"
#define MSG_NOTE_MEMORY_FULL "PATCH NOTE MEMORY FULL"
#define MSG_NOTE_PREVIEW_ON "NOTE PREVIEW ON"
#define MSG_NOTE_PREVIEW_OFF "NOTE PREVIEW OFF"
#define MSG_NOTE_ADDED " ADDED LEN "                    /* step record's step editing (#1925, D-1577): D#4 ADDED LEN 4 */
#define MSG_NOTE_DELETED " DELETED"                     /* ... E4 DELETED */
#define MSG_STEP_LEN "LEN "                             /* ... K3: LEN 2; the info line: STEP 1: C4 E4  LEN 4  VEL 100 */
#define MSG_STEP_VEL "VEL "                             /* ... K2: VEL 96 */
#define MSG_STEP_EMPTY " EMPTY"                         /* ... the info line of a step without notes: STEP 1: EMPTY */
#define MSG_REC "REC "                                  /* then the track's name, or the count and MSG_REC_TRACKS */
#define MSG_REC_TRACKS " TRACKS"
#define MSG_REC_NO_TRACK "REC: NO TRACK ARMED"
#define MSG_REC_NO_TRACK_M "ARM ON TRACKS: HOLD REC"    /* MODERN: REC's refusal beside the track (D-1976); REC held + a black key on TRACKS arms (D-1978) */
#define MSG_NO_LOCKS_M "NO LOCKS HERE"                  /* MODERN: SEQ + REC twice with a step in hand, none to clear */
#define MSG_REC_OFF "REC OFF"
#define MSG_REC_OFF_STEP MSG_REC_OFF ": STEP RECORD"
#define MSG_SR_OFF "STEP RECORD OFF"           /* (MODERN: HOME ended step record, D-2023) */
#define MSG_CLEAR "CLEAR "                              /* CLEAR name? REC AGAIN */
#define MSG_REC_AGAIN "? REC AGAIN"
#define MSG_CLEARED " CLEARED"                          /* after the track's name */
#define MSG_NOT_CLEARED "NOT CLEARED"
#define MSG_CLEARED_M "CLEARED"                         /* MODERN: the ring on TRACKS, beside the track (D-1976) */
#define MSG_COPIED_TO " COPIED TO "                     /* P03 COPIED TO P04 (SEQ held + SAVE, #1177) */
#define MSG_ALL_USED "ALL 64 PATTERNS USED"
#define MSG_COPY_TRACK_M "T"
#define MSG_COPY_ALL_M "ALL"
#define MSG_COPY_DONE_M " COPIED"
#define MSG_COPY_ASK_M " REPLACE?"
#define MSG_COPY_SELF " SAME"
#define MSG_COPY_EMPTY_M " EMPTY"
#define MSG_COPY_PLAYING " PLAYING"
#define MSG_COPY_UNDO_M " NO UNDO"
#define MSG_COPY_FULL_M " FULL"
#define MSG_COPY_TAKE_M " END TAKE"
#define MSG_NOT_COPIED " EMPTY: NOT COPIED"             /* after the pattern: P03 EMPTY: NOT COPIED */
#define MSG_FULL_NOT_COPIED "PATCH FULL: NOT COPIED"
#define MSG_CLEAR_ALL "CLEAR ALL? HOME AGAIN"           /* SEQ held + HOME (#1178) */
#define MSG_ALL_CLEARED "PATTERNS + SONGS CLEARED"
#define MSG_NOTHING_TO_CLEAR "NOTHING TO CLEAR"
#define MSG_UNDONE "UNDONE: SEQ+GLO REDOES"        /* SEQ held + GLO (#333): the last take, run or clear taken back */
#define MSG_REDONE "REDONE"
#define MSG_UNDONE_NO_REDO "UNDONE: NO ROOM FOR REDO"
#define MSG_NOTHING_TO_UNDO "NOTHING TO UNDO"
#define MSG_NOTHING_TO_REDO "NOTHING TO REDO"         /* MODERN: HOME + OCT+ with nothing undone */
#define MSG_UNDONE_M "UNDONE"                          /* MODERN: HOME + OCT- (#552); no gesture named (D-1978) */
#define MSG_UNDO_TOO_BIG "TOO BIG TO UNDO"
#define MSG_NOT_LOADED "NOT LOADED"
#define MSG_NO_PATTERN_STORE "NO PATTERN STORE"
#define MSG_NO_STORED_PATTERNS "NO STORED PATTERNS"     /* SEQ held + SEL with an empty store (#1202 G8) */
#define MSG_BR_INTO "LOAD INTO P"                       /* the stored patterns' browser: LOAD INTO P03  3/12 */
#define MSG_BR_KEPT "  KEPT"                            /* ... after a kept copy's name */
#define MSG_BACKING_UP "BACKING UP SLOT "               /* SLOT_GET mode 1 (#1202 P2): BACKING UP SLOT 3 */
#define MSG_DOUBLED "DOUBLED: "                         /* DOUBLED: 32 STEPS (SEQ held + OCT+, D-838: the longest track) */
#define MSG_STEPS_AFTER " STEPS"
#define MSG_DOUBLE_STEPS "64 STEPS MAX: NOT DOUBLED"    /* (MODERN: PAD: 64 STEPS MAX, its words before the colon) */
#define MSG_DOUBLE_NOTES "TOO MANY NOTES TO DOUBLE"
#define MSG_DOUBLE_LOCKS "TOO MANY P-LOCKS TO DOUBLE"
#define MSG_DOUBLE_FULL "PATCH FULL: NOT DOUBLED"
#define MSG_HALVED "HALVED: "                           /* HALVED: 8 STEPS (SEQ held + OCT-, D-841: the longest track) */
#define MSG_STEP_AFTER " STEP"                          /* (HALVED: 1 STEP) */
#define MSG_HALVE_STEPS "1 STEP MIN: NOT HALVED"
#define MSG_HALVE_NOTES "TOO MANY NOTES TO HALVE"
#define MSG_HALVE_LOCKS "TOO MANY P-LOCKS TO HALVE"
#define MSG_HALVE_FULL "PATCH FULL: NOT HALVED"
#define MSG_SHIFT "SHIFT "                              /* SHIFT +1: the shown track's pattern (SEQ held + ALGO, D-848); a
                                                         * row's: BD SHIFT -1 (SEQ held + SELECT) */
#define MSG_SHIFT_NOTES "TOO MANY NOTES TO SHIFT"
#define MSG_SHIFT_LOCKS "TOO MANY P-LOCKS TO SHIFT"
#define MSG_SHIFT_FULL "PATCH FULL: NOT SHIFTED"
#define MSG_SOLO " SOLO"                                /* after the track's name (SEQ held + a white key, D-849) */
#define MSG_SOLO_OFF " SOLO OFF"
#define MSG_OWN_LEN " (P"                               /* LEN 16 (P03 OWN): K1 on the SEQ page while the pattern has its own */
#define MSG_OWN_END " OWN)"
#define MSG_SWING_NOTE "SWING NOTE "                    /* SWING NOTE 8THS (P03 OWN): SEQ held + K3 on the SEQ page (#1930) */
#define MSG_8THS "8THS"                                 /* SWING NOTE's values, also on the SEQ page's info line (SW 68% 8THS) */
#define MSG_16THS "16THS"
#define MSG_BAR_STEP "STEP "                            /* the SEQ bar in step record: STEP n/len, two spaces, the track */
#define MSG_BAR_ARM " ARM"                              /* the SEQ bar: after the track's name */
#define MSG_BAR_REC " REC"
#define MSG_SONG "SONG "                                /* the SONG bar: then the song's number */
#define MSG_SONG_RUNS " PLAYS"
#define MSG_SONG_STOPPED " STOPPED"
#define MSG_SONG_NEXT ", NEXT "                         /* SONG 1 PLAYS, NEXT 05: the entry LFO cued (#1899) */
#define MSG_CUE_OFF "NEXT: AS THE SONG GOES"            /* LFO on the entry cued: the cue goes */
#define MSG_CUE_NEXT "NEXT: ENTRY "                     /* NEXT: ENTRY 05, from the end of the longest track's pass */
#define MSG_CUE_IDLE "PLAY THE SONG FIRST"              /* LFO with this song not playing, or stopped */
#define MSG_CUE_IDLE_M "SONG NOT PLAYING"               /* MODERN: only why (D-1978) */

/* MIDI learn (midi_learn.c, #1067) */
#define MSG_LEARN "LEARN "                              /* LEARN name: MOVE A CONTROL */
#define MSG_LEARN_MOVE ": MOVE A CONTROL"
#define MSG_LEARN_NO_ROW "NO MIDI FOR THIS ROW"
#define MSG_LEARN_MOVES " MOVES "                       /* CC 1 MOVES name */
#define MSG_LEARN_FULL "NO ROOM FOR A MAPPING"
#define MSG_LEARN_ALSO " ALSO SENT: "                   /* CC 16 ALSO SENT: TURNS K1 (D-939) */
#define MSG_LEARN_HERE "LEARN: ON A DEVICE PAGE"       /* learn mode asked for on the SEQ or SONG page */
#define MSG_LEARN_SANDBOX "LEARN: NOT IN SANDBOX"
#define MSG_LEARN_TURN "LEARN: TURN A KNOB"            /* learn mode on (HOME + SEL, D-939) */
#define MSG_LEARN_KIT "LEARN: KNOB OR DRUM KEY"        /* learn mode on while the keys reach a kit: a drum key learns a pad */
#define MSG_LEARN_OFF "LEARN OFF"
#define MSG_MAP_CLEARED " CLEARED"                      /* after the control: CC 1 CLEARED */
/* the global pad map (midi_learn.c, #1067): 1 BASS DRUM: HIT A PAD, NOTE C2 > 1 BASS DRUM, PADS: 3 LEARNED */
#define MSG_PAD_HIT ": HIT A PAD"
#define MSG_PAD_TO " > "
#define MSG_PADS "PADS: "
#define MSG_PADS_LEARNED " LEARNED"
#define MSG_PAD_ROWS "PADS: THE FIRST 24 ROWS"        /* a drum key past row 24 in learn mode */
#define MSG_PAD_KIT "DRUM KEYS: ON A KIT ONLY"         /* a key in learn mode while the keys reach no kit */
#define MSG_PADS_CLEARED "PADS CLEARED"

#endif
