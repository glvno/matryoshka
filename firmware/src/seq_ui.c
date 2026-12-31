/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 morgulbrut */
/* The SEQ page shows the track's drum grid or piano roll. Drum grids use black keys for rows and white keys for
 * steps, with FX accents, LFO ties and held-step knob edits; a black key sounds the row it picks unless GLO > TIME > RECORD >
 * ROW PREVIEW is OFF and REC does not record the track (#1636). Piano-roll keys play their own pitches outside step
 * record (seq_play_keys); REC plus a running transport records a live take (seq_kbd). OCT changes the keys' octave.
 * SELECT moves the roll's pitch view by eight pitches; SEL + SELECT by one. SEL + a key moves the view to its pitch.
 *
 * REC tapped while stopped starts step record on the first visible step; REC + a white key starts on that step.
 * Keys held together make a chord; the last release writes it and moves the cursor. LFO rests or ties held notes,
 * FX accents, K4 moves the cursor, and black key 10 clears the previous step. REC, HOME and SEQ end step record;
 * PLAY turns it into a live take. On the roll the cursor's step is edited as a held step (D-1577): the info line names its
 * notes and their keys light, SEL + a key adds or deletes that pitch, K3 / K2 set its notes' length / velocity.
 * SEL + FX toggles piano-roll preview without changing what is written. Preview starts
 * on at power-on. The drum grid keeps sounding its entered notes regardless of the piano-roll preview choice.
 *
 * ALGO picks the track, PRESET the pattern, SEL tapped the song page. REC + a black key arms a track and SEQ + a
 * black key mutes it. With the pattern store on (#901), SEL + SAVE saves the selected pattern into it, FX + SAVE as a new
 * entry, and SEL + PRESET loads its entries into the pattern (patlink.c). The controls table (web/src/controls.ts) defines
 * the sheet, editor help and hint text.
 * The grid draws only changed cells, names, markers and playhead columns. Edits reach the running patch and editor.
 */

#include "panel_controls.h"

static int editor_live(void);
#define PAGE_SEQ 8u
#define BTN_SEQ 11u
#define BTN_PLAY 12u
#define BTN_SAVE 9u
#define BTN_REC 13u
#define BTN_ENV 4u                      /* ENV: the environment (#197) */
#define BTN_ACC 2u                      /* FX: the SEQ page's accent key (#197; it was ENV) */
#define BTN_PEN 3u                      /* SEL: held, the roll's pen; tapped (no key meanwhile), the SONG page (panel.c) */
#define PAGE_SONG 11u                   /* the SONG page (#375): seq_ui.c song_draw */
#define BTN_LFO 5u                      /* LFO: the grid's tie key */
#define BTN_EDIT 6u                     /* EDIT (MODERN): held on STEPS, the pattern's tools */
#define BTN_OCT_P 1u                    /* OCT+ (MODERN): held in step record, the cursor step's lock stops (panel.c BTN_OCT_UP) */
#define BTN_ARP 10u                     /* ARP (MODERN): performance controls */
#define BTN_HOME 8u                     /* MODERN: hold on STEPS to reach armed instruments */
/* Buttons whose held key labels OCT pages. FX names devices only on a device page. */
#define PAGER_BTNS ((1u << BTN_SEQ) | (1u << BTN_PEN) | (1u << BTN_PLAY) | (1u << BTN_REC) | (1u << BTN_SAVE) | (page || sb_on ? 0u : 1u << BTN_ACC))

static uint8_t seq_trk;                 /* the selected track (index among the patch's Steps modules) */
static uint8_t seq_pg;                  /* the page of 16 steps */
static uint8_t seq_rec;                 /* REC records (#395: global; the armed Steps tracks; the transport runs meanwhile) */
static uint8_t song_rec;                /* MODERN's SONG records a take of the patterns played (D-1995, song_take_tap): 1 it
                                         * waits for the transport (stopped: COUNT-IN's bars), 2 for the end of the pass
                                         * playing (running), 3 it records */
static uint8_t seq_cin;                 /* REC's count-in (#414): 2 counting with the transport running (joined to FM-1
                                         * LINK's leader's); 3 counting with the transport stopped, until it starts (#1893:
                                         * seq_count_start's, or FM-1 LINK's leader's); the tracks record once it ends
                                         * (seq_cin_poll) */
static uint8_t seq_cin_bars;            /* ... the bars it counts (the setting when REC was pressed) */
static uint8_t seq_cin_bar, seq_cin_beat;   /* ... its bar and beat in clock ticks */
static uint32_t seq_cin_end;            /* ... ticks since the transport's start at which recording begins */
static uint8_t seq_cin_shown;           /* ... the beat the bar shows (0.. over the bars, 0xFF none yet) */
static uint8_t seq_cin_lit;             /* ... REC's LED (on for the first half of each beat) */
static uint8_t seq_cin_asked;           /* ... asked for (its bars) or ended (0) with its click: counts up, the bars in
                                         * seq_cin_click (fm1_ui.c tells the page, whose engine plays the click); from
                                         * a stop (seq_count_start) | 0x80, the Song Position the start lands on << 8 */
static uint32_t seq_cin_click;
static void midi_send_play(uint32_t b, uint32_t spp);   /* (panel.c: PLAY's Start, Continue, Stop; 0 drops one waiting) */
static uint32_t song_play_spp(void);
/* REC off in its count-in (D-803): the engine's count-in ends, and its click; the page told (seq_cin_asked, 0 bars) */
static void seq_cin_stop(void)
{
    eng_count_in(0u, 0u);
    seq_cin_click = 0;
    seq_cin_asked++;
}
static uint8_t seq_thru_note[27];       /* a black key held on a drum track's page (#368): its note + 1 (0 none), sounding through */
static uint8_t seq_thru_mod[27];        /* ... the track it sounds through, let go there */
static int8_t seq_row_key = -1;         /* the black key held on a drum grid, its row picked (-1 none): OCT- / OCT+ move that */
static uint8_t seq_row_list;            /* ... row's feel offset, this row of the track's list (D-844, seq_row_offset) */
static uint8_t seq_row;                 /* the grid's selected row: a row of the drum bank shown, or the roll's (0 the top: its highest pitch) */
static uint8_t seq_roll_lo = 57;        /* the roll (#241): the pitch of its lowest row (0..120) */
static int8_t seq_roll_trk = -1;        /* the track its window was opened for (-1: open it again), and the patch then */
static uint32_t seq_roll_gen;
static uint32_t ent_keys;               /* the keys held while they are the armed track's keyboard (bit n: key n) */
static int8_t seq_held = -1;            /* the step whose white key is held (SELECT / the roll's K3 its chance, K1 / K2 its values), -1 none */
static uint8_t seq_fill;                /* FX with PLAY (CLASSIC: SEQ): 1 held, 2 latched to the end of the pass */
static int seq_accent(void)             /* MODERN: after latching, a fresh press of FX can accent again */
{
    return (panel_held >> BTN_ACC & 1u) && (!seq_fill || (ctl_modern && seq_fill == 2u));
}
static uint8_t seq_erase;               /* erasing (#1900, D-1564: SEQ held + LFO while REC records, while LFO is down; panel.c) */
static uint32_t seq_held_notes[TRACK_NOTES_MAX];   /* the track's notes before the held step's press switched it */
static uint8_t seq_held_n;
static uint8_t seq_held_turned;         /* a knob turned while it is held (an FX press's switch is undone once; 1: none to undo) */
static uint8_t seq_held_tap;            /* the held step not used yet: its key's release switches its note (seq_held_note) */
static uint8_t seq_held_note;           /* ... the selected row's note when its key went down */
static uint8_t seq_held_key;            /* ... its key (MODERN: a move takes the step away from it; HAND_KEY: a step in hand,
                                         * SEL + a white key on STEPS, held with no key down until HOME, step record, another
                                         * key, track, pattern or page: hand_on) */
#define HAND_KEY 0xFFu
/* MODERN (#552; G1, D-1914, below): */
static uint8_t df_pg;                   /* TRACKS: the track's first four (0) or its second (1: SWING NOTE, CLEAR ALL) */
static struct {                         /* MODERN's G1 state, in one object (static RAM: no padding between its bytes) */
    uint8_t verb_pg;                    /* OCT under a held verb: its keys' page of things (black key n: thing 8 * verb_pg + n,
                                         * white: 16 * verb_pg + n; a drum grid's rows: the bank verb_pg on); 0 when no verb
                                         * is held (D-1919) */
    uint8_t lay_pg;                     /* GLO's and EDIT's knobs (held_ui.c): their first four (0) or ALGO's second (1) */
    uint8_t copy_ask, copy_was;         /* destination + 1 (0 none); what this input took back (copy_cancel) */
    uint8_t copy_from, copy_page, copy_track;
    uint32_t copy_t, copy_gen;          /* fm1_ms and patch generation when asked */
    uint32_t lock_until;                /* the lock's LOCKED: HOME AGAIN CLOSES, its msg_until (held_ui.c lay_msg_end) */
} g1s;
static uint32_t vp_keys;                /* pitches pressed on the selected roll step, never SEL's or SAVE's white keys */
static uint8_t vp_undo;                 /* 0 fresh, 1 join this hold's preceding edit, 2 editing now */
static int8_t vp_from = -1;             /* .. the step the held note came from (a dotted frame there), -1 none */
static uint32_t seq_hold_ms;            /* fm1_ms of the held step's or the row key's press (its bar: held_ui.c) */
static int8_t erase_key = -1;           /* MODERN: the key held after LFO in a live take, -1 none */
static uint8_t erase_trk, erase_note, erase_pos;   /* its track, pitch and last step visited */
static ppage_t pg_vp;
static void vp_release(void);
static int vp_k(void);
static uint32_t vp_word(int mod, int k);
static int vp_ready(void);
static int hand_on(void);
static int8_t song_hand = -1;           /* MODERN's SONG: the entry in hand (SEL + its white key, D-1930's rule), -1 none */
static int seq_caps_on(void);
static int hl_showing(uint32_t b);      /* held_ui.c: button b's layer (HL_*) shows */
static void hand_drop(void);
static uint32_t seq_lock_pat(int mod);
static uint8_t seq_lpg;                 /* P-locks (#524, #519 Q2, #1213): ALGO's stop with a step held, 0 its note (the grid,
                                         * K1..K3 as ever), n the n-th page of the devices the track drives (the page itself
                                         * shown, K1..K4 lock its rows on the held step); a new hold starts at 0 */
static uint32_t seq_lv_dev, seq_lv_pg;  /* the device page in focus before the lock view (ui.c seq_lv) took it */
static int8_t seq_shown_pos = -2;       /* the playhead as last drawn */
static uint8_t seq_page_armed;           /* 1 + the track the SEQ page armed on opening, changing the armed set (#582) */
static const char *seq_msg_due;         /* a key's message for the bar, shown by the loop's pass (a key never draws: D-228) */
static uint16_t seq_msg_ms;             /* ... its time on show (0: 800 ms) */
static char seq_msg_buf[28];            /* ... a message made up of a track's name */
/* a message made up of a, the number n and b, for the bar (seq_msg_due) */
static int hs_want(void);              /* held_ui.c: MODERN's bar of the held step shows (its caps say the values, D-1944) */
static void seq_say(const char *a, int32_t n, const char *b)
{
    put0(put_int(put(seq_msg_buf, a), n), b);
    seq_msg_due = seq_msg_buf;
}
static uint32_t seq_clear_at;           /* SEQ held + REC (#231): fm1_ms | 1 of the press that asked, 0 none */
static uint32_t seq_clear_gen;          /* ... the patch then */
static uint8_t seq_clear_trk;           /* ... the track it asked for */
static uint32_t seq_pen_ms;             /* fm1_ms | 1 of the last key that was the pen (SEL held: its release then opens
                                         * nothing, D-541), 0 none */
static uint32_t seq_shown_pat = 0xFFFFFFFFu;   /* the bar's pattern, queued pattern, song and entry as drawn */
static uint8_t seq_shown_mark = 0xFFu;  /* ... and its ARM / REC (seq_bar_mark) */
static uint8_t seq_shown_sr = 0xFFu;    /* ... and its STEP n (step record's cursor + 1, 0 none) */
static uint8_t seq_shown_lo = 0xFEu;    /* ... and the roll's pitches (its lowest; 0xFF a drum grid) */
static uint8_t seq_shown_ed = 0xFFu;    /* ... and the edited dot at its left (m1_edited, #1931) */
static uint8_t seq_bar_part;            /* MODERN: seq_bar draws only the header's sections that changed (seq_poll) */
static uint8_t seq_pat_wait;            /* MODERN: the pattern picked + 1 while it waits for the end of the pass (said again
                                         * when it starts: PATTERN 03), 0 none */

static uint8_t seq_undo_take;           /* the undo's change was a live take, and REC ended it (#333): a note whose key is
                                         * let go after REC, recorded then (seq_take), joins its undo */

/* step record (#532, D-804): its state. The chord's notes come from the keys held together; a note starts on the cursor's
 * step as its key goes down and ends on the cursor's step when let go (a tie moved the cursor meanwhile). Each write lays
 * the chord over the track's notes as they were when its first key went down (seq_held_notes: no step is held meanwhile) */
#define SR_BACK 22u                     /* black key 10 (D#5): back one step, that step cleared */
#define SR_NOTES (eng_steps_entry_memory() ? 128u : 27u)
static uint8_t sr_on;                   /* step record runs: 2 started with the transport stopped (it follows the transport:
                                         * a start makes it a live take, D-801), 1 started while it ran */
static uint8_t sr_k;                    /* the cursor: a step of the pattern */
static uint8_t sr_from;                 /* the step the chord's first note started on */
static uint8_t sr_wrap;                 /* the chord's tie has crossed the loop point (its steps run from sr_from round) */
#define SR_DRONE 0xFFu                  /* sr_end of a note tied round onto its own step: a drone */
static uint8_t sr_preview = 1;          /* audition piano-roll entry; SEL + FX toggles during step record */
static uint8_t sr_trk;                  /* the track it runs on, and the patch then (another one ends it) */
static uint32_t sr_gen;
static uint32_t sr_keys;                /* the keys of the chord held now (bit n: key n) */
static uint32_t sr_skip;                /* keys held as it started (REC's white key) or past a tie made drones: their
                                         * release is nobody's; SR_USED, MODERN: FX, ARP, K1..K4 or OCT used while the chord's
                                         * keys were held, so its last release writes nothing and the cursor stays (the
                                         * cancel rule for keys, D-1904, D-1917, D-2031) */
#define SR_USED (1u << 31)
#define SR_EDIT (1u << 30)              /* a pitch edit owns this hold: a tie must not restore the pre-edit snapshot */
static uint32_t vp_pitches(void) { return sr_on ? sr_keys : vp_keys; }
static uint8_t sr_n;                    /* the chord's notes: pitch, velocity, first and last step, keys holding it */
static uint8_t sr_legacy_note[27], sr_legacy_vel[27], sr_legacy_at[27], sr_legacy_end[27], sr_legacy_hold[27];
static uint8_t sr_legacy_of[27];
#define SR_FIELD(field) (eng_steps_entry_memory() ? eng_steps_entry_memory()->field : sr_legacy_##field)
#define sr_note SR_FIELD(note)
#define sr_vel SR_FIELD(vel)
#define sr_at SR_FIELD(at)
#define sr_end SR_FIELD(end)
#define sr_hold SR_FIELD(hold)
static uint32_t sr_key_count(uint32_t n)
{
    eng_step_entry_t *e = eng_steps_entry_memory();
    return e ? e->count[n] : 1u;
}
static void sr_key_count_set(uint32_t n, uint32_t count)
{
    eng_step_entry_t *e = eng_steps_entry_memory();
    if (e) e->count[n] = (uint8_t)count;
}
static uint8_t *sr_index(uint32_t n, uint32_t j)
{
    eng_step_entry_t *e = eng_steps_entry_memory();
    return e ? &e->of[n][j] : &sr_legacy_of[n];
}
static uint32_t seq_aud_count(uint32_t n)
{
    eng_step_entry_t *e = eng_steps_entry_memory();
    return e ? e->audition_count[n] : seq_thru_note[n] != 0u;
}
static uint32_t seq_aud_note(uint32_t n, uint32_t j)
{
    eng_step_entry_t *e = eng_steps_entry_memory();
    return e ? e->audition[n][j] : seq_thru_note[n] - 1u;
}
static void seq_aud_add(uint32_t n, uint32_t note)
{
    eng_step_entry_t *e = eng_steps_entry_memory();
    if (e) e->audition[n][e->audition_count[n]++] = (uint8_t)note;
    else seq_thru_note[n] = (uint8_t)(note + 1u);
}               /* each held key's note in the chord */
static void sr_stop(void);
/* A load can run during MIDI dispatch, before seq_poll. Never read a previous gesture from the new patch's storage. */
static int sr_guard(void)
{
    if (sr_on && sr_gen != eng_generation()) { sr_stop(); return 0; }
    return 1;
}

/* note key n (0 = F3) -> its white key's step on the page (0..15) or its black key's number (0..10: a row on the SEQ
 * page, a track with SEQ or REC held), else -1 */
static int seq_white(uint32_t n)
{
    static const int8_t W[12] = {0, -1, 1, -1, 2, -1, 3, 4, -1, 5, -1, 6};   /* from F: F F# G G# A A# B C C# D D# E */
    return n < 27u && W[n % 12u] >= 0 ? (int)(n / 12u) * 7 + W[n % 12u] : -1;
}
static int seq_black(uint32_t n)
{
    static const int8_t B[12] = {-1, 0, -1, 1, -1, 2, -1, -1, 3, -1, 4, -1};
    return n < 27u && B[n % 12u] >= 0 ? (int)(n / 12u) * 5 + B[n % 12u] : -1;
}
/* key n as thing n of a held verb's key side (D-1919): its black key's thing (OCT under the verb: 8 on a page), its white
 * key's place (16 on a page), else -1 */
static int seq_bk(uint32_t n)
{
    int b = seq_black(n);
    return b < 0 ? b : b + 8 * (int)g1s.verb_pg;
}
static int seq_wk(uint32_t n)
{
    int w = seq_white(n);
    return w < 0 ? w : w + 16 * (int)g1s.verb_pg;
}

static int seq_module(void) { return eng_steps_module(seq_trk); }

/* a drum track (the #139 follow-up): the Drum map the selected track plays first (-1: none, a melodic track: the roll).
 * Its rows are one list (D-520, eng_steps_rows: every Drum map the track plays). The black keys 1..11 play 11 of them
 * from drum_bank's first row (bank b: rows 8b + 1 .. 8b + 11), so a kit of 11 rows or fewer has one bank; OCT on a device
 * page and the environment picks it (drum_bank_step). The grid shows 8 rows at a time, from seq_view's (D-521): SEL + OCT
 * picks it (and the keys' bank with it), a black key or SELECT picking a row past it shows the bank holding that row
 * (seq_row_show). A patch load sets both to the first (panel.c panel_patch_follow); a list with fewer banks shows its
 * last. seq_map loads the list; the row helpers load it again when the track or the patch changed since */
#define DRUM_KEYS 11u                           /* the black keys that play drum rows (seq_black 0..10) */
static uint8_t seq_rl_map[ENG_DRUM_LIST], seq_rl_row[ENG_DRUM_LIST], seq_rl_n;
static int seq_rl_mod = -2;                     /* the track the list is of (-1: none), in the patch of seq_rl_gen */
static uint32_t seq_rl_gen;
static uint8_t drum_bank, seq_view;
static uint32_t drum_bank_in(uint32_t n)
{
    uint32_t last = n > DRUM_KEYS ? (n - 1u) / ENG_DRUM_ROWS : 0u;
    return drum_bank < last ? drum_bank : last;
}
static uint32_t seq_view_in(uint32_t n)
{
    uint32_t last = n ? (n - 1u) / ENG_DRUM_ROWS : 0u;
    return seq_view < last ? seq_view : last;
}
/* the row of a list of n that black key b plays, -1 none (a white key, past the list's end) */
static int drum_key_row(uint32_t n, int b)
{
    uint32_t i = (drum_bank_in(n) + g1s.verb_pg) * ENG_DRUM_ROWS + (uint32_t)b;   /* (a held verb's page: the banks after) */
    return b >= 0 && b < (int)DRUM_KEYS && i < n ? (int)i : -1;
}
static int seq_map(void)
{
    int mod = seq_module(), map = mod >= 0 ? eng_steps_drummap((uint32_t)mod) : -1;
    seq_rl_n = (uint8_t)(map >= 0 ? eng_steps_rows((uint32_t)mod, seq_rl_map, seq_rl_row) : 0u);
    seq_rl_mod = mod;
    seq_rl_gen = eng_generation();
    return map;
}
/* list row i's name (the binary's, else ROW i + 1) */
static void drum_row_name(const uint8_t *map, const uint8_t *row, uint32_t i, char *out)
{
    if (m1_drum_name(map[i], row[i], out))
        return;
    put_int(put(out, "ROW "), (int32_t)i + 1);
}
/* the grid's rows: the shown bank's, from list row seq_rl_first; how many (1..8, 0 for a list with none) */
static uint32_t seq_rl_first(void)
{
    if (seq_rl_mod != seq_module() || seq_rl_gen != eng_generation())
        (void)seq_map();
    return seq_view_in(seq_rl_n) * ENG_DRUM_ROWS;
}
static uint32_t seq_bank_rows(void)
{
    uint32_t f = seq_rl_first();
    return seq_rl_n - f < ENG_DRUM_ROWS ? seq_rl_n - f : ENG_DRUM_ROWS;
}
/* the grid shows list row i, picked (a black key, SELECT): the bank holding it, the row selected on it (D-521) */
static void seq_row_show(uint32_t i)
{
    seq_view = (uint8_t)(i / ENG_DRUM_ROWS);
    seq_row = (uint8_t)(i % ENG_DRUM_ROWS);
    ui_rows();         /* (a bank changed: the names and cells, seq_grid_draw) */
}
#define ROW_NONE 0xFFu                  /* the note of a grid row past the list's end: none (it matches no note) */
/* list row i's note (a row past the list's end: ROW_NONE) */
static uint32_t seq_list_note(uint32_t i)
{
    int n;
    (void)seq_rl_first();
    if (i >= seq_rl_n)
        return ROW_NONE;
    n = eng_drummap_note(seq_rl_map[i], seq_rl_row[i]);
    return n < 0 ? STEP_NOTE : (uint32_t)n;
}
/* grid row r's note and name (map: the track's first Drum map) */
static uint32_t seq_row_note(int map, uint32_t r)
{
    (void)map;
    return seq_list_note(seq_rl_first() + r);
}
static void seq_row_name(int map, uint32_t r, char *out)
{
    uint32_t i = seq_rl_first() + r;
    (void)map;
    out[0] = 0;
    if (i < seq_rl_n)
        drum_row_name(seq_rl_map, seq_rl_row, i, out);
}
/* the note row r of the grid edits: a drum bank's row's, or the roll's pitch */
static uint32_t seq_grid_note(int map, uint32_t r) { return map >= 0 ? seq_row_note(map, r) : seq_roll_lo + 7u - r; }

/* the armed track's index among the Steps modules, -1 none */
static int seq_armed_trk(void)
{
    int t, a = eng_armed();
    for (t = 0; a >= 0 && t < eng_steps_count(); t++)
        if (eng_steps_module((uint32_t)t) == a)
            return t;
    return -1;
}
/* a module is in the armed set (#191) */
static int seq_mod_armed(int mod) { return mod >= 0 && mset_has(eng_arm_mask_get(), (uint32_t)mod); }
/* REC's LED: lit while REC is on, blinking on the beats of the count-in */
static int seq_rec_lit(void)                    /* (SONG's take waiting for the end of the pass: REC blinks, D-1995) */
{
    return song_rec == 2u ? (int)(fm1_ms / 200u & 1u) : (seq_rec || song_rec) && (seq_cin < 2u || seq_cin_lit);
}
/* the SEQ bar's mark: bit 0 the track shown armed (ARM / REC), bit 1 REC on (the bar red) */
static uint8_t seq_bar_mark(void) { return (uint8_t)(seq_mod_armed(seq_module()) | (seq_rec ? 2 : 0)); }
/* Piano-roll keys play notes outside step record, regardless of REC, transport or arming. */
static int seq_play_keys(void)
{
    return page == PAGE_SEQ && !sr_on && seq_module() >= 0 && seq_map() < 0;
}

/* A live take is reported separately from ordinary piano-roll playing. */
static int seq_kbd(void)
{
    return seq_rec && page == PAGE_SEQ && seq_mod_armed(seq_module()) && seq_map() < 0 && eng_transport_running();
}

/* the drum rows the black keys play here (D-520), as one list into map / row (ENG_DRUM_LIST each), the count: on the SEQ
 * page the drum grid's track's, elsewhere the keys' (eng_keys_rows); on the roll and in sandbox mode none */
static uint32_t drum_rows_now(uint8_t *map, uint8_t *row)
{
    uint32_t i;
    if (sb_on)
        return 0;
    if (page == PAGE_SEQ) {
        if (seq_map() < 0)
            return 0;
        for (i = 0; i < seq_rl_n; i++) {
            map[i] = seq_rl_map[i];
            row[i] = seq_rl_row[i];
        }
        return seq_rl_n;
    }
    return eng_keys_rows(map, row);
}
/* OCT- / OCT+ pick the keys' bank here (D-520) instead of the octave: a device page or the environment while the keys reach
 * more than 11 drum rows (the SEQ page: SEL held + OCT, the grid's bank, panel.c) */
static int drum_bank_oct(void)
{
    uint8_t map[ENG_DRUM_LIST], row[ENG_DRUM_LIST];
    return (page == 0 || page == PAGE_ENV) && drum_rows_now(map, row) > DRUM_KEYS;   /* (MODERN's SONG: the octave, its rows
                                                 * SELECT's, D-2000) */
}
/* the rows of n the bank control pages here, list rows *first .. the end returned - 1: on the SEQ page the grid's 8 while
 * its list has more than 8, elsewhere (the lock view too: a device page, P2) the black keys' 11 while they reach more than
 * 11; 0: no banks */
static uint32_t drum_shown(uint32_t n, uint32_t *first)
{
    uint32_t e, grid = page == PAGE_SEQ && !seq_lv;
    if (n <= (grid ? ENG_DRUM_ROWS : DRUM_KEYS))
        return 0;
    *first = (grid ? seq_view_in(n) : drum_bank_in(n)) * ENG_DRUM_ROWS;
    e = *first + (grid ? ENG_DRUM_ROWS : DRUM_KEYS);
    return e < n ? e : n;
}
/* those rows as words, "ROWS 9-16" ("ROWS 17" for one; the footer's help hint slot, pages_ui.c foot_layout), 0 when there
 * are no banks */
static int drum_bank_label(char *out)
{
    uint8_t map[ENG_DRUM_LIST], row[ENG_DRUM_LIST];
    uint32_t first = 0, end = drum_shown(drum_rows_now(map, row), &first);
    if (!end)
        return 0;
    out = put_int(put(out, MSG_ROWS), (int32_t)first + 1);
    if (end > first + 1u) {
        *out++ = '-';
        out = put_int(out, (int32_t)end);
    }
    *out = 0;
    return 1;
}

static int32_t seq_len(int mod)
{
    return mod < 0 ? 16 : clampi(eng_steps_len((uint32_t)mod), 1, TRACK_STEPS);   /* (the pattern's own length, else the track's) */
}

/* a number as two digits (a pattern, an entry: 01..64) */
static char *put2(char *p, int32_t v)
{
    v = clampi(v, 0, 99);
    *p++ = (char)('0' + v / 10);
    *p++ = (char)('0' + v % 10);
    *p = 0;
    return p;
}
/* the pattern state as the SEQ bar shows it: the selected track's pattern playing, the one it takes at the end of its pass
 * and, while a song plays, its song and entry (one word, to see a change) */
static uint32_t seq_pat_state(void)
{
    int mod = seq_module(), pl = mod >= 0 ? eng_pattern_playing((uint32_t)mod) : eng_pattern(), q = mod >= 0 ? eng_pattern_queued((uint32_t)mod) : -1;
    return (uint32_t)(pl & 0xFF) | (uint32_t)(q & 0xFF) << 8 | (uint32_t)eng_song() << 16 | (uint32_t)(mod >= 0 ? eng_song_entry((uint32_t)mod) & 0xFF : 0xFF) << 24;
}
/* " P03", " P03>P04" (waiting for the end of the pass), " S1 P03" (song 1 plays) */
static char *seq_pat_text(char *p)
{
    uint32_t st = seq_pat_state();
    int pl = (int)(st & 0xFFu), q = (int)(st >> 8 & 0xFFu), s = eng_song();
    if (pl == 0xFF)
        return p;
    if (s) {
        p = put(p, " S");
        *p++ = (char)('0' + s);
    }
    p = put2(put(p, " P"), pl + 1);
    if (q != 0xFF && q != pl)
        p = put2(put(p, ">P"), q + 1);
    return p;
}

/* Steps ordinals address the engine; the panel can have gaps between occupied keys. */
static int seq_track_key(uint32_t t)
{
#ifdef MT_CONTROLS
    if (ctl_modern)
        return mt_key_of(t);
#endif
    return (int)t;
}

static uint32_t seq_track_span(void)
{
    uint32_t n = (uint32_t)eng_steps_count();
#ifdef MT_CONTROLS
    if (ctl_modern) {
        uint32_t span = 0;
        for (uint32_t t = 0; t < n; t++) {
            uint32_t end = (uint32_t)seq_track_key(t) + 1;
            if (end > span) span = end;
        }
        return span;
    }
#endif
    return n;
}

/* the track's name as the bar shows it: its own, else STEPS n */
static void seq_name(uint32_t t, char *out)
{
    int mod = eng_steps_module(t);
    if (mod >= 0)
        m1_track_name((uint32_t)mod, out);
    else
        out[0] = 0;
    if (!out[0]) {
        put_int(put(out, "STEPS "), (mod >= 0 ? seq_track_key(t) : (int)t) + 1);
    }
}

/* a page of the selected track that exists, a track that exists (after a patch change, a len change). MODERN: the cursor
 * (sr_k, at rest too: step record writes at it) a step of the pattern, and the page shown its 16 (always on screen) */
static void seq_clamp(void)
{
    int32_t pages, len;
    if (seq_trk >= (uint32_t)eng_steps_count())
        seq_trk = 0;
    len = seq_len(seq_module());
    pages = (len + 15) / 16;
    if (seq_pg >= pages)
        seq_pg = (uint8_t)(pages - 1);
    if (ctl_modern) {
        if (sr_k >= len)
            sr_k = (uint8_t)(len - 1);
        seq_pg = (uint8_t)(sr_k / 16u);
    }
}

/* the roll (#241): pitch p on the selected row. The view moves only if p is off screen (or `jump`), to the fixed page
 * of 8 pitches p is on (its lowest a multiple of 8: C3-G3, G#3-D#4 ..., D-809); a view SEL + SELECT moved stays while
 * p is on it */
static void seq_roll_show(int32_t p, int jump)
{
    p = clampi(p, 0, 127);
    if (jump || p < seq_roll_lo || p > seq_roll_lo + 7)
        seq_roll_lo = (uint8_t)clampi(p / 8 * 8, 0, 120);
    seq_row = (uint8_t)(seq_roll_lo + 7 - p);
}
/* the roll opened for the selected track, once per track and patch: on the page of its notes' median pitch, an empty
 * track on the page of C of the keys' octave. Changes state only (a key handler may call it) */
static void seq_roll_aim(int mod)
{
    const uint32_t *ws;
    int n, i;
    int32_t c = STEP_NOTE + 12 * octave;
    if (mod < 0 || (seq_roll_trk == (int8_t)seq_trk && seq_roll_gen == pages_gen()))
        return;
    seq_roll_trk = (int8_t)seq_trk;
    seq_roll_gen = pages_gen();
    n = eng_steps_notes((uint32_t)mod, &ws);
    if (n > 0) {                                 /* the lowest pitch with at least half the notes at or under it */
        int below = 0;
        for (c = 0; c < 127; c++) {
            for (i = 0; i < n; i++)
                below += ((ws[i] >> 12) & 127u) == (uint32_t)c;
            if (2 * below >= n)
                break;
        }
    }
    seq_roll_show(c, 1);
}

/* a step's new byte into the engine, the binary and the editor */
static void seq_put(int mod, uint32_t k, uint32_t b)
{
    m1_patch_step((uint32_t)mod, k, b);
    m1_track_now((uint32_t)mod);
}

/* ---- the key LEDs */

static void led_bit(uint8_t *a, uint32_t id, int on)   /* a key's bit in one of the HAL's LED arrays */
{
    uint32_t p, r;
    for (p = 0; p < FM1_NCOL; p++)
        for (r = 1; r < 5u; r++)
            if (FM1_KEYMAP[r][p] == (int8_t)id) {
                if (on)
                    a[p] |= (uint8_t)(1u << r);
                else
                    a[p] &= (uint8_t)~(1u << r);
            }
}

/* the 27 keys' LEDs, bit n key n: lit, at the middle level, dim */
static void keys_light(uint32_t lit, uint32_t mid, uint32_t dim)
{
    uint32_t n;
    for (n = 0; n < 27u; n++) {
        led_bit(fm1_led, 14u + n, (int)(lit >> n & 1u));
        led_bit(fm1_led_mid, 14u + n, (int)(mid >> n & 1u));
        led_bit(fm1_led_dim, 14u + n, (int)(dim >> n & 1u));
    }
}

static uint32_t song_led[3];            /* MODERN's SONG: the keys' lit, mid and dim levels as written (song_leds) */
static uint8_t song_led_ok;             /* .. 0: not written since the keys went dark */
static void seq_leds_off(void)
{
    song_led_ok = 0;
    keys_light(0, 0, 0);
    fm1_led_key(BTN_REC, 0);
}

/* does step k of `mod` start this note */
static int seq_step_has(int mod, uint32_t k, uint32_t note)
{
    return eng_steps_note((uint32_t)mod, k, note) != 0u;
}

static void seq_leds(void)
{
    int mod = seq_module(), pos = mod >= 0 ? eng_steps_pos((uint32_t)mod) : -1;
    int blink = (fm1_ms / 200u) & 1u, kbd = seq_play_keys(), map = seq_map();
    uint32_t n, rows = 0, rn = mod >= 0 ? seq_grid_note(map, seq_row) : 0u, sel = seq_rl_first() + seq_row, step = 0, lv[3] = {0, 0, 0};
    uint32_t has = 0;                            /* MODERN, SEL held on the roll or in step record: bit w, white key w's step
                                                  * has notes (the keys are the steps, sel_steps) */
    int sel_steps = ctl_modern && mod >= 0 && (panel_held >> BTN_PEN & 1u) && (sr_on || map < 0),
        cur = sr_on ? (int)sr_k : seq_held,      /* (.. bright: the cursor's step, or the step held or in hand) */
        k0 = seq_pg * 16 + 16 * (int)g1s.verb_pg;   /* (.. white key 0's step: seq_wk) */
    if (mod >= 0) {                              /* the rows with notes, bit b: black key b's row (the roll's: 7 - b) */
        const uint32_t *ws;
        int i, nn = eng_steps_notes((uint32_t)mod, &ws), k;
        uint32_t r, note;
        for (r = 0; r < DRUM_KEYS; r++) {
            if (map >= 0)
                note = (k = drum_key_row(seq_rl_n, (int)r)) >= 0 ? seq_list_note((uint32_t)k) : ROW_NONE;
            else
                note = r < ENG_DRUM_ROWS ? seq_grid_note(map, 7u - r) : ROW_NONE;
            for (i = 0; i < nn && note != ROW_NONE; i++)
                if (((ws[i] >> 12) & 127u) == note && (int)(ws[i] & 63u) < seq_len(mod))
                    rows |= 1u << r;
        }
        for (i = 0; sel_steps && i < nn; i++)
            if ((ws[i] >> 19 & 127u) && (int)(ws[i] & 63u) < seq_len(mod) && (uint32_t)((int)(ws[i] & 63u) - k0) < 16u)
                has |= 1u << ((int)(ws[i] & 63u) - k0);
        uint32_t at = sr_on ? sr_k : (uint32_t)seq_held;
        for (i = 0; !sel_steps && (sr_on || (ctl_modern && hand_on())) && map < 0 && i < nn; i++) {   /* step record on the roll: the keys
                                                     * of the cursor's step's notes (D-1577), MODERN's step in hand its
                                                     * notes, bit n: key n */
            k = (int)((ws[i] >> 12) & 127u) - 53 - 12 * octave;
            if ((ws[i] & 63u) == at && (ws[i] >> 19 & 127u) && k >= 0 && k < 27)
                step |= 1u << k;
        }
    }
    for (n = 0; n < 27u; n++) {
        int w = seq_white(n), b = seq_black(n), lit = 0, mid = 0, dim = 0;
        if (sel_steps && w >= 0) {               /* SEL held: white key w is step w of the 16 shown (sr_jump, hand_take) */
            int k = k0 + w;
            lit = k == cur && k < seq_len(mod);
            dim = !lit && (has >> w & 1u);
        } else if (kbd || sr_on) {               /* the armed track's keyboard, step record's: the keys held bright, every */
            uint32_t note = (uint32_t)clampi(53 + (int32_t)n + 12 * octave, 0, 127);   /* C dim (to find your place; */
            lit = (int)((sr_on ? sr_keys : ent_keys | (vp_keys & step)) >> n & 1u);   /* a drum grid: its rows' keys; */
            mid = !lit && (step >> n & 1u);                                            /* the cursor's step's notes mid) */
            dim = !lit && !mid && (sr_on && map >= 0 ? drum_key_row(seq_rl_n, b) >= 0 : !ctl_modern && note % 12u == 0u);   /* (MODERN: no C, D-2009) */
        } else if (mod >= 0 && b >= 0 && map >= 0) {   /* a drum track's rows: the keys' 11 (D-520), the selected one bright
                                                     * (blinking: the track or the row muted), the others with notes dim
                                                     * (blinking: the row muted, #1510) */
            int k = drum_key_row(seq_rl_n, b);
            int rm = k >= 0 && eng_steps_row_muted((uint32_t)mod, seq_list_note((uint32_t)k));
            if (k >= 0)
                lit = (uint32_t)k == sel && ((!eng_steps_muted((uint32_t)mod) && !rm) || blink), dim = (uint32_t)k != sel && (rows >> b & 1u) && (!rm || blink);
        } else if (mod >= 0 && b >= 0) {        /* the roll's rows on screen (black key 1 its bottom row, #387) */
            uint32_t row = 7u - (uint32_t)b;
            if (b < (int)ENG_DRUM_ROWS)
                lit = row == seq_row && (!eng_steps_muted((uint32_t)mod) || blink), dim = row != seq_row && (rows >> b & 1u);
        } else if (w >= 0 && mod >= 0) {        /* the selected row's notes on the page's steps */
            int k = seq_pg * 16 + w, on = k < seq_len(mod) && seq_step_has(mod, (uint32_t)k, rn);
            lit = on && k != pos;
            mid = !on && k == pos;
        }
        lv[0] |= (uint32_t)lit << n;
        lv[1] |= (uint32_t)mid << n;
        lv[2] |= (uint32_t)dim << n;
    }
    keys_light(lv[0], lv[1], lv[2]);
    fm1_led_key(BTN_REC, seq_rec_lit() || sr_on);   /* (step record: lit, REC ends it) */
}

/* ---- the panel */

static void seq_arm_shown(int opening);
static void seq_view_track(uint32_t t)
{
    vp_release();
    seq_trk = (uint8_t)t;
    seq_pg = 0;
    seq_held = -1;
    seq_lpg = 0;
    seq_row = 0;
    seq_view = drum_bank;                        /* (a drum grid shows the keys' bank) */
    seq_roll_trk = -1;                           /* (a roll opens around its notes again) */
#ifdef MT_CONTROLS
    if (ctl_modern) {
        seq_held_tap = 0;
        seq_row_key = erase_key = -1;
        df_pg = 0;
    }
#endif
}

#ifdef MT_CONTROLS
static void mt_focus(uint32_t ordinal, int arm);

/* A new patch's own arms decide where it opens. Don't turn an unarmed patch
 * into an armed one or collapse layers just by loading it. */
static void mt_fresh(void)
{
    int t = seq_armed_trk();
    seq_view_track(t < 0 ? 0u : (uint32_t)t);
    sr_k = 0;
}

static int mt_current(void)
{
    if (!ctl_modern)
        return -1;
    if (pg_built_gen != pages_gen())
        pages_ensure();
    return seq_module() < 0 ? -1 : (int)seq_trk;
}
#endif

static void seq_select(uint32_t t)
{
#ifdef MT_CONTROLS
    if (ctl_modern) {
        mt_focus(t, 1);
        return;
    }
#endif
    if (t >= (uint32_t)eng_steps_count())
        return;
    sr_stop();                                   /* (another track: step record ends, D-808) */
    seq_view_track(t);
    if (ctl_modern)
        sr_k = 0;                                /* (MODERN: the cursor on the new track's first step) */
    if (page != PAGE_SEQ) {
        if (page != PAGE_ENV)
            return;                              /* (from another page: the caller's page_set draws the SEQ page whole) */
        df_pg = 0;                               /* (MODERN's TRACKS, show the selected track's first four, D-1993) */
    }
    seq_arm_shown(0);                            /* (ALGO: the track shown is the one armed, #395; REC on: it records) */
    header_draw();
    ui_dirty = 2;
}

/* SELECT with no step held (the owner, 2026-10-23): a drum grid's selected row, d rows down, clamped at the first and the
 * last row (no wrap; REC on or off), through every row of the list: past the bank shown the grid shows the next or the
 * previous one (the owner, 2026-11-27, "option a", D-521). The roll (the owner, 2026-11-02, D-809): its view d pages of
 * 8 pitches down (a fixed page stays one; a view moved by a pitch keeps that offset), with SEL held (fine) d pitches; the
 * selected row stays on its screen row, so its black key stays. MODERN (the owner, 2026-12-16): the selected pitch d
 * down, the highlight moving through the rows shown and the view scrolling only when the pitch would leave it, a row of
 * margin kept where there is one. Only the two names are redrawn, or a scroll's rows or a bank's (seq_grid_draw) */
static void seq_row_step(int32_t d, int fine)
{
    int mod = seq_module();
    if (mod >= 0 && seq_map() < 0) {
        seq_roll_aim(mod);
        if (ctl_modern) {
            int32_t p = clampi((int32_t)seq_roll_lo + 7 - (int32_t)seq_row - d, 0, 127), lo = seq_roll_lo;
            if (p < lo + 1)
                lo = p - 1;
            else if (p > lo + 6)
                lo = p - 6;
            seq_roll_lo = (uint8_t)clampi(lo, 0, 120);
            seq_row = (uint8_t)(seq_roll_lo + 7 - p);
        } else
            seq_roll_lo = (uint8_t)clampi((int32_t)seq_roll_lo - (fine ? d : 8 * d), 0, 120);
    } else if (mod >= 0 && seq_rl_n)
        seq_row_show((uint32_t)clampi((int32_t)(seq_rl_first() + seq_row) + d, 0, (int32_t)seq_rl_n - 1));
    ui_rows();
}

/* SEQ / REC held + a black key past the patch's tracks: say so, instead of nothing (#179: on a drum track's page the black
 * keys are its rows, but held with SEQ or REC they count tracks, black key 1 = track 1) */
static int seq_key_track(int b)
{
    char m[24];
    int t = b;
#ifdef MT_CONTROLS
    if (ctl_modern && b >= 0)
        t = mt_ordinal(b);
#endif
    if (t >= 0 && t < eng_steps_count())
        return t;
    if (!eng_steps_count())
        ui_msg(MSG_NO_STEPS, 1000);
    else if (!ctl_modern || lcd_ovl_kx >= 240u) {
        put_int(put(m, MSG_NO_TRACK), b + 1);
        ui_msg(m, 1000);
    }
    return -1;
}

/* a mute or an arm changed: redrawn in place, nothing cleared first (#179). On the SEQ page its track line and, after the
 * message, the bar; the device pages' info line (the arm) is drawn on every redraw. seq_rec_off's 2 (recording ended,
 * the page's layout changes) stays. */
static void seq_track_redraw(void)
{
    ui_rows();
}

/* a mute or a solo said: LEGACY in the bar; MODERN in the header's first section, where the track or row is named (ui_note,
 * dim: muted; the feedback audit, D-1976), and the page that shows mutes drawn again (STEPS' grid and band, TRACKS' header) */
static void seq_said(const char *m, int dim)
{
    if (ctl_modern)
        ui_note(m, dim);
    else
        ui_msg(m, 1000);
    if (page == PAGE_SEQ || (ctl_modern && (page == PAGE_ENV || page == PAGE_SONG)))
        seq_track_redraw();
}

/* PLAY (LEGACY: SEQ) changes only playback mutes. The two latches belong to this load, not the saved patch.
 * Keep the row snapshot by MIDI note so moving to a different kit can restore the first without changing focus. */
static int8_t seq_solo = -1, seq_solo_row = -1;
static uint16_t seq_solo_was;
static uint32_t seq_solo_gen;
static uint32_t seq_row_was[4] ENG_LOWRAM;
static uint8_t seq_row_mod ENG_LOWRAM;

static int seq_solo_active(void)
{
    uint32_t gen = eng_generation();
    if (seq_solo_gen != gen) {
        seq_solo_gen = gen;
        seq_solo = seq_solo_row = -1;
    }
    return seq_solo >= 0 || seq_solo_row >= 0;
}
#ifdef MT_CONTROLS
/* Only for a rebuild of the same patch. The saved mute mask is indexed
 * by track ordinal; the drum latch alone carries a physical module index. */
static int seq_solo_capture(void)
{
    if (seq_solo_active() && seq_solo_row >= 0)
        for (int i = 0; i < eng_steps_count(); i++)
            if (eng_steps_module(i) == seq_row_mod) return i;
    return -1;
}
static void seq_solo_restore(int row, int removed)
{
    seq_solo_gen = eng_generation();
    if (removed >= 0 && seq_solo >= 0) {
        unsigned low = (1u << removed) - 1u;
        seq_solo_was = (seq_solo_was & low) | ((seq_solo_was >> 1) & ~low);
        if (seq_solo == removed) {
            for (int i = 0; i < eng_steps_count(); i++)
                eng_steps_mute(eng_steps_module(i), (seq_solo_was >> i) & 1u);
            seq_solo = -1;
        } else if (seq_solo > removed) seq_solo--;
    }
    if (row < 0 || row == removed) seq_solo_row = -1;
    else seq_row_mod = eng_steps_module(row - (removed >= 0 && removed < row));
}
#endif
static int seq_row_soloed(int row)
{
    return seq_solo_row >= 0 && seq_solo_row == row && seq_row_mod == seq_module();
}
static int seq_rows_mod(void)
{
    int mod = seq_module();
    (void)seq_solo_active();
    if (ctl_modern && page != PAGE_SEQ)
        return -1;                               /* (MODERN, G1: rows on a drum grid shown, tracks everywhere else) */
    return mod >= 0 && seq_map() >= 0 && seq_rl_n ? mod : -1;
}
/* Mix keys follow the track slots. A gap has neither a label nor an action; notes need not exist. */
static int seq_mix_track(int key)
{
    if (!ctl_modern)
        return seq_key_track(key);
#ifdef MT_CONTROLS
    return mt_ordinal(key);
#else
    return key < eng_steps_count() ? key : -1;
#endif
}
/* Both key colours start at the same row, including after OCT. White reaches five rows farther. */
static int seq_mix_row(int key)
{
    uint32_t i = (drum_bank_in(seq_rl_n) + g1s.verb_pg) * ENG_DRUM_ROWS + (uint32_t)key;
    if (i < seq_rl_n)
        return (int)i;
    if (!ctl_modern) {
        char m[24];
        put_int(put(m, MSG_NO_ROW), (int32_t)i + 1);
        ui_msg(m, 1000);
    }
    return -1;
}
/* the row's mute changed: its new state to the editor (MUTE_NOW carries the rows), the bar says so, the grid redraws */
static void seq_row_said(int mod, uint32_t i, const char *what, int dim)
{
    char m[32], name[16];
    m1_mute_now((uint32_t)mod, eng_steps_muted((uint32_t)mod));
    drum_row_name(seq_rl_map, seq_rl_row, i, name);
    name[ENG_DRUM_NAME] = 0;
    put(put(m, name), what)[0] = 0;
    seq_said(m, dim);                            /* (MODERN: the header's first section, the row's name greys in the grid) */
}
/* Manual mutes keep the sounding mix and end only this level's solo (LEGACY has just one latch). */
static void seq_row_mute_key(int mod, uint32_t n)
{
    int k = seq_mix_row(seq_black(n));
    if (k < 0)
        return;
    seq_solo_row = -1;
    if (!ctl_modern)
        seq_solo = -1;
    uint32_t note = seq_list_note((uint32_t)k);
    int dim = !eng_steps_row_muted((uint32_t)mod, note);
    eng_steps_row_mute((uint32_t)mod, note, dim);
    seq_row_said(mod, (uint32_t)k, dim ? MSG_MUTED : MSG_ON, dim);
}

static void seq_row_solo_key(int mod, int key)
{
    int i = seq_mix_row(key);
    if (i < 0)
        return;
    if (!ctl_modern)
        seq_solo = -1;
    int off = seq_row_soloed(i);
    if (seq_solo_row >= 0 && seq_row_mod != mod) {
        if (ctl_modern) {
            eng_steps_row_mutes(seq_row_mod, seq_row_was);
            m1_mute_now(seq_row_mod, eng_steps_muted(seq_row_mod));
        }
        seq_solo_row = -1;
    }
    if (off) {
        eng_steps_row_mutes((uint32_t)mod, seq_row_was);
        seq_solo_row = -1;
    } else {
        uint32_t rows[4], note = seq_list_note((uint32_t)i);
        if (seq_solo_row < 0)
            (void)eng_steps_row_mutes_get((uint32_t)mod, seq_row_was);
        seq_row_mod = (uint8_t)mod;
        seq_solo_row = (int8_t)i;
        memcpy(rows, seq_row_was, sizeof rows);
        for (uint32_t j = 0; j < seq_rl_n; j++) {
            uint32_t nj = seq_list_note(j);
            rows[nj >> 5] |= 1u << (nj & 31u);
        }
        rows[note >> 5] &= ~(1u << (note & 31u));   /* rows sharing the soloed note play together */
        eng_steps_row_mutes((uint32_t)mod, rows);
    }
    seq_row_said(mod, (uint32_t)i, off ? MSG_SOLO_OFF : MSG_SOLO, 0);
}

static void seq_mute_key(uint32_t n)
{
    int b = seq_bk(n), mod = seq_rows_mod();
    char m[24], name[TRACK_NAME_MAX + 8];
    if (mod >= 0) {
        seq_row_mute_key(mod, n);
        return;
    }
    if ((b = seq_mix_track(b)) < 0)
        return;
    seq_solo = -1;
    if (!ctl_modern)
        seq_solo_row = -1;
    mod = eng_steps_module((uint32_t)b);
    int dim = !eng_steps_muted((uint32_t)mod);
    eng_steps_mute((uint32_t)mod, dim);
    m1_mute_now((uint32_t)mod, dim);
    seq_name((uint32_t)b, name);
    put(put(m, name), dim ? MSG_MUTED : MSG_ON)[0] = 0;
    seq_said(m, dim);
}

/* Solo key n (D-849): track n soloed, every other track muted through the mute (the editor follows:
 * MUTE_NOW). Again on the track this FM-1 soloed (the same patch): the mutes from before the solo back. Another track's
 * solo moves the solo, the mutes from before kept. On a drum-grid track a row's solo instead (seq_row_solo_key) */
static void seq_solo_key(uint32_t n)
{
#ifdef FM1_MODERN146
    int key = ctl_modern ? seq_black(n) : seq_white(n);
#else
    int key = seq_white(n);
#endif
    int w = key + 8 * (int)g1s.verb_pg, t, nt = eng_steps_count(), off, mod = seq_rows_mod();
    uint32_t now = 0, want;
    char m[32], name[TRACK_NAME_MAX + 8];
    if (mod >= 0) {
        seq_row_solo_key(mod, key);
        return;
    }
    if ((w = seq_mix_track(w)) < 0)
        return;
    for (t = 0; t < nt; t++)
        now |= (uint32_t)(eng_steps_muted((uint32_t)eng_steps_module((uint32_t)t)) != 0) << t;
    if (!ctl_modern)
        seq_solo_row = -1;
    off = seq_solo == w;
    if (off) {
        want = seq_solo_was;
        seq_solo = -1;
    } else {
        if (seq_solo < 0)
            seq_solo_was = (uint16_t)now;
        seq_solo = (int8_t)w;
        want = ~(1u << w);
    }
    for (t = 0; t < nt; t++)
        if ((want >> t & 1u) != (now >> t & 1u)) {
            mod = eng_steps_module((uint32_t)t);
            eng_steps_mute((uint32_t)mod, (int)(want >> t & 1u));
            m1_mute_now((uint32_t)mod, (int)(want >> t & 1u));
        }
    seq_name((uint32_t)w, name);
    put(put(m, name), off ? MSG_SOLO_OFF : MSG_SOLO)[0] = 0;
    seq_said(m, 0);
}

static void seq_sync(int mod);

/* Each MODERN edit closes its snapshot immediately, so an unrelated write cannot slip into it. A physical
 * key, OCT- (micro timing) or SAVE (several copies) groups edits until release. Selection alone doesn't.
 * Recording already has an undo for the entire pass. */
static int vp_group(void)
{
    return seq_held >= 0 && (vp_keys || seq_held_key != HAND_KEY || (panel_held & (1u | 1u << HL_BTN[HL_SAVE])));
}
static void vp_begin(void)
{
    if (ctl_modern && !sr_on && !seq_rec && vp_undo != 2u) {
        eng_undo_begin(vp_undo);
        vp_undo = 2;
        seq_undo_take = 0;
    }
}
static void vp_end(void)
{
    if (vp_undo == 2u) {
        eng_undo_end();
        vp_undo = (uint8_t)vp_group();
    }
}
/* the track's notes as they are before a press switches one (a knob turned on the held step brings them back) */
static void seq_held_keep(int mod)
{
    const uint32_t *ws;
    int i, nn = eng_steps_notes((uint32_t)mod, &ws);
    seq_held_n = (uint8_t)(nn > 0 ? nn : 0);
    for (i = 0; i < nn; i++)
        seq_held_notes[i] = ws[i];
    seq_held_turned = 0;
}

/* the note of `note` that sounds on step k without starting there (a note through it, across the loop point too on a
 * pattern of `len` steps), its index; -1 none */
static int seq_through(const uint32_t *ws, int nn, uint32_t k, uint32_t note, uint32_t len)
{
    int i;
    for (i = 0; i < nn; i++)
        if (((ws[i] >> 12) & 127u) == note && eng_note_through(ws[i], k, len))
            return i;
    return -1;
}

/* note t of the track's nn notes ws cut before step k (on a pattern of len steps). Not inlined: its copy of the notes off
 * seq_roll_toggle's frame, under which the switch's own copies of the track run (eng_steps_toggle; #1814, D-373) */
static __attribute__((noinline)) void seq_roll_cut(int mod, const uint32_t *ws, int nn, int t, uint32_t k, uint32_t len)
{
    uint32_t w[TRACK_NOTES_MAX];
    int i;
    for (i = 0; i < nn; i++)
        w[i] = ws[i];
    w[t] = eng_note_cut_before(w[t], k, len);
    (void)eng_steps_put_notes((uint32_t)mod, w, (uint32_t)nn);
}

/* the roll's white key (#241): the selected pitch's note on step k on / off; a press on a step its note runs through cuts
 * that note before it and starts one there */
static void seq_roll_toggle(int mod, uint32_t k, uint32_t note, uint32_t vel)
{
    uint32_t len = (uint32_t)seq_len(mod);
    const uint32_t *ws;
    int nn = eng_steps_notes((uint32_t)mod, &ws), t = seq_through(ws, nn, k, note, len);
    if (t >= 0)
        seq_roll_cut(mod, ws, nn, t, k, len);
    eng_steps_toggle((uint32_t)mod, k, note, vel);
}

/* the held step's pending switch (a white key's press, not used yet) done now: its key let go, or another white key
 * pressed (the owner's 1.9.0 device check, 2026-11-03) */
static void seq_held_tap_done(int mod)
{
    if (!seq_held_tap)
        return;
    seq_held_tap = 0;
    if (mod < 0 || seq_held < 0 || seq_held >= seq_len(mod))
        return;
    vp_begin();
    seq_roll_toggle(mod, (uint32_t)seq_held, seq_held_note, STEP_VEL);
    vp_end();
    seq_sync(mod);
}

/* LFO held + a white key (the roll, #241; a drum track, #368; the rule of 2026-10-28; #384): the selected row's note
 * around step k, in grid order on the pattern's `len` steps. On a step a note of that row runs through (after its start,
 * or across the loop point): k its last step already, the note is one step again (TIE OFF), else it now ends on k
 * (TIED). Else the row's last note starting before k ends on k (one press ties step 1 to 16), a note of its own starting
 * on k joining it (TIED). With no note of the row before k the tie wraps round the loop: the row's last note is tied
 * across the loop point to end on k (TIED), or, starting on k itself, becomes a drone that never starts again (DRONE; a
 * drone there already: one step again, TIE OFF). No note in the row: NOTHING TO TIE (not inlined: its notes off
 * panel_key's frame, #1452) */
static __attribute__((noinline)) void seq_roll_tie(int mod, uint32_t k, uint32_t note)
{
    uint32_t w[TRACK_NOTES_MAX], len = (uint32_t)seq_len(mod);
    const uint32_t *ws;
    int i, m, nn = eng_steps_notes((uint32_t)mod, &ws), t = seq_through(ws, nn, k, note, len), prev = -1, wrap;
    for (i = 0; i < nn; i++)
        w[i] = ws[i];
    if (t >= 0) {                                /* inside a note: it ends on k, or (k its last step) is one step again */
        uint32_t at = w[t] & 63u, n = ((w[t] >> 6) & 63u) + 1u;
        uint32_t last = (w[t] & ENG_NOTE_WRAP) && at + n > len ? at + n - len - 1u : at + n - 1u;
        if (!eng_note_drone(w[t]) && k == last) {
            w[t] &= ~(ENG_NOTE_WRAP | 63u << 6);
            seq_msg_due = ctl_modern ? seq_msg_due : MSG_TIE_OFF;   /* (MODERN: the grid, D-1976) */
        } else {
            w[t] = eng_note_end_on(w[t], k, len);
            seq_msg_due = ctl_modern ? seq_msg_due : MSG_TIED;   /* (MODERN: the grid, D-1976) */
        }
    } else {
        for (i = 0; i < nn; i++)                 /* the row's last note starting before k */
            if (((w[i] >> 12) & 127u) == note && (w[i] & 63u) < k && (prev < 0 || (w[i] & 63u) > (w[prev] & 63u)))
                prev = i;
        wrap = prev < 0;
        if (wrap)                                /* none: the row's last note, whose tie wraps round the loop */
            for (i = 0; i < nn; i++)
                if (((w[i] >> 12) & 127u) == note && (w[i] & 63u) < len && (prev < 0 || (w[i] & 63u) > (w[prev] & 63u)))
                    prev = i;
        if (prev < 0) {
            seq_msg_due = MSG_NOTHING_TO_TIE;
            return;
        }
        if ((w[prev] & 63u) == k) {              /* the last note starts on k: a drone, or one step again */
            if (eng_note_drone(w[prev])) {
                w[prev] &= ~(ENG_NOTE_WRAP | 63u << 6);
                seq_msg_due = ctl_modern ? seq_msg_due : MSG_TIE_OFF;   /* (MODERN: the grid, D-1976) */
            } else {
                w[prev] |= ENG_NOTE_WRAP | 63u << 6;
                seq_msg_due = ctl_modern ? seq_msg_due : MSG_DRONE;   /* (MODERN: the grid, D-1976) */
            }
            (void)eng_steps_put_notes((uint32_t)mod, w, (uint32_t)nn);
            return;
        }
        {
            uint32_t at = w[prev] & 63u, extra = 0, n;
            for (i = m = 0; i < nn; i++) {       /* a note of its own on k joins it */
                if (i != prev && ((w[i] >> 12) & 127u) == note && (w[i] & 63u) == k) {
                    extra = (w[i] >> 19 & 127u) ? (w[i] >> 6) & 63u : extra;   /* (not its condition word, #674) */
                    continue;
                }
                w[m++] = w[i];
                if (i == prev)
                    prev = m - 1;
            }
            nn = m;
            w[prev] = eng_note_end_on(w[prev], k, len);
            n = ((w[prev] >> 6) & 63u) + 1u + extra;
            if (wrap ? n > len : at + n > TRACK_STEPS)
                n = wrap ? len : TRACK_STEPS - at;
            w[prev] = (w[prev] & ~(63u << 6)) | (n - 1u) << 6;
        }
        seq_msg_due = ctl_modern ? seq_msg_due : MSG_TIED;   /* (MODERN: the grid, D-1976) */
    }
    (void)eng_steps_put_notes((uint32_t)mod, w, (uint32_t)nn);
}

/* LFO + FX with no step held, outside step record (#384, D-819: the owner's ruling of 2026-11-04): the selected row's
 * first note becomes a drone, the row's other notes go (DRONE); a row that is one drone already is an ordinary one-step
 * note on that step again (DRONE OFF); a row without notes: NOTHING TO DRONE (track.ts droneRow). Into the engine: the
 * track's module, -1 nothing done (its notes in a frame of its own, not under seq_sync: #1452) */
static __attribute__((noinline)) int seq_row_drone_put(void)
{
    uint32_t w[TRACK_NOTES_MAX], note;
    const uint32_t *ws;
    int mod = seq_module(), i, m, nn, first = -1, count = 0;
    if (mod < 0 || seq_held >= 0)
        return -1;
    note = seq_grid_note(seq_map(), seq_row);
    nn = eng_steps_notes((uint32_t)mod, &ws);
    for (i = 0; i < nn; i++)
        if (((ws[i] >> 12) & 127u) == note) {
            count += (ws[i] >> 19 & 127u) != 0u; /* (a condition word, #674, is no note) */
            if (first < 0 || (ws[i] & 63u) < (ws[first] & 63u))
                first = i;
        }
    if (first < 0) {
        seq_msg_due = MSG_NOTHING_TO_DRONE;
        return -1;
    }
    for (i = m = 0; i < nn; i++)
        if (i == first) {
            uint32_t x = ws[i];
            if (count == 1 && eng_note_drone(x)) {
                w[m++] = x & ~(ENG_NOTE_WRAP | 63u << 6);
                seq_msg_due = MSG_DRONE_OFF;
            } else {
                w[m++] = x | ENG_NOTE_WRAP | 63u << 6;
                seq_msg_due = MSG_DRONE;
            }
        } else if (((ws[i] >> 12) & 127u) != note || (!(ws[i] >> 19 & 127u) && !((ws[i] ^ ws[first]) & 0x7F03Fu)))   /* (its
                                                     * condition and timing words stay: #674, #675) */
            w[m++] = ws[i];
    (void)eng_steps_put_notes((uint32_t)mod, w, (uint32_t)m);
    return mod;
}
static void seq_row_drone(void)
{
    int mod = seq_row_drone_put();
    if (mod < 0)
        return;
    seq_sync(mod);
    ui_rows();
}

/* SEL held + a key on the roll (#241): the pen. The selected row is that key's pitch (the keys' octave; off screen: the
 * view shows its fixed page, D-809), and the pitch sounds */
static void seq_pen(int mod, uint32_t n)
{
    int32_t note = clampi(53 + (int32_t)n + 12 * octave, 0, 127);
    seq_pen_ms = fm1_ms | 1u;
    seq_roll_show(note, 0);
    if (!sr_on || sr_preview)
        (void)eng_steps_hit_note((uint32_t)mod, (uint32_t)note, 0, 0);
}

/* a black key let go that sounded through a drum track (#368): its note ends (recording: it is recorded now), and it no
 * longer holds its row for OCT (seq_row_key) */
static void seq_thru_up(uint32_t n)
{
    if ((int)n == seq_row_key)
        seq_row_key = -1;
    if (n < 27u) {
        for (uint32_t j = 0; j < seq_aud_count(n); j++) {
            uint32_t note = seq_aud_note(n, j), held = 0;
            for (uint32_t k = 0; k < 27u; k++) if (k != n)
                for (uint32_t z = 0; z < seq_aud_count(k); z++)
                    if (seq_thru_mod[k] == seq_thru_mod[n] && seq_aud_note(k, z) == note) held = 1;
            if (!held) eng_steps_thru(seq_thru_mod[n], note, 0);
        }
        eng_step_entry_t *e = eng_steps_entry_memory();
        if (e) e->audition_count[n] = 0;
        else seq_thru_note[n] = 0;
    }
    if (n < 27u && seq_thru_note[n]) {
        eng_steps_thru(seq_thru_mod[n], seq_thru_note[n] - 1u, 0);
        seq_thru_note[n] = 0;
    }
}

/* ---- step record (#532, D-804..D-808) */

/* the note key n writes in step record on this grid: the roll its own pitch at the keys' octave; a drum grid as the keys
 * reach a Drum map everywhere (panel.c panel_key, the live take's rule, D-805): black keys 1..11 their rows (D-520),
 * another key its own note when the map repeats its rows, else nothing (-1) */
static int sr_pitch(int map, uint32_t n)
{
    int k = drum_key_row(seq_rl_n, seq_black(n)), own = clampi(53 + (int32_t)n + 12 * octave, 0, 127);
    if (map < 0)
        return own;
    if (k >= 0)
        return (int)seq_list_note((uint32_t)k);
    return eng_drummap_repeat((uint32_t)map) ? own : -1;
}

/* steps from..to replaced (with chord and its tie across the loop point, sr_wrap: from round to `to`): the notes in
 * seq_held_notes (the track as it was) less those starting on them, one starting before `from` and sounding into it ending
 * before it (a tie through a written step is cut, as a plain white key cuts it, D-531), plus the chord's notes (with
 * chord: a note still held ends on the cursor's step; one ending before its start is tied across the loop point, D-807;
 * SR_DRONE a drone, D-819). Into the engine: 1, 0 not (sr_put's first half: its notes in a frame of its own, not under
 * seq_sync, #1452) */
static __attribute__((noinline)) int sr_write(int mod, uint32_t from, uint32_t to, int chord)
{
    uint32_t w[TRACK_NOTES_MAX];
    uint32_t i, m = 0, len = (uint32_t)seq_len(mod);
    for (i = 0; i < seq_held_n; i++) {
        uint32_t x = seq_held_notes[i], at = x & 63u;
        if (chord && sr_wrap ? to >= from || at >= from || at <= to : at >= from && at <= to)
            continue;
        if (eng_note_through(x, from, len))      /* (across the loop point too, #384) */
            x = eng_note_cut_before(x, from, len);
        w[m++] = x;
    }
    if (chord && m + sr_n > TRACK_NOTES_MAX) { ui_msg("TRACK FULL: 256 NOTES", 1500); return 0; }
    for (i = 0; chord && i < sr_n; i++) {
        uint32_t end = sr_hold[i] ? sr_k : sr_end[i], at = sr_at[i];
        uint32_t t = end == SR_DRONE ? 63u << 6 | ENG_NOTE_WRAP : end < at ? (len - at + end) << 6 | ENG_NOTE_WRAP : (end - at) << 6;
        w[m++] = at | t | (uint32_t)sr_note[i] << 12 | (uint32_t)sr_vel[i] << 19;
    }
    if (!eng_steps_put_notes((uint32_t)mod, w, m)) {
        seq_msg_due = MSG_NOTE_MEMORY_FULL;
        return 0;
    }
    return 1;
}
/* sr_write's notes into the engine, then the patch and the editor (TRACK_NOW) */
static int sr_put(int mod, uint32_t from, uint32_t to, int chord)
{
    if (!sr_guard() || !sr_write(mod, from, to, chord)) return 0;
    seq_sync(mod);
    ui_rows();
    return 1;
}

/* step k made a rest: its notes go, a note sounding into it ends before it */
static void sr_clear(int mod, uint32_t k)
{
    seq_held_keep(mod);
    sr_put(mod, k, k, 0);
}

/* where step record starts: CLASSIC the first step of the page shown, MODERN the cursor (always on screen, D-1998) */
#define SR_HOME (ctl_modern ? (int)sr_k : seq_pg * 16)
/* the cursor d steps on (a negative d back), wrapping at the pattern's ends; the view shows its 16 steps (D-806). MODERN:
 * ALGO at rest too, one step a click (D-1998) */
static void sr_move(int mod, int32_t d)
{
    int32_t len = seq_len(mod), k = ((int32_t)sr_k + d) % len;
    if (k < 0)
        k += len;
    sr_k = (uint8_t)k;
    if (seq_pg != k / 16) {
        seq_pg = (uint8_t)(k / 16);
        ui_dirty = ui_dirty < 2u ? 1 : 2;       /* (the grid redraws its cells in place) */
    }
    ui_rows();
}

/* step record starts on step k (D-804); key: the white key REC held went down on (its release is nobody's), -1 none.
 * The caller ends REC's recording first (D-808): the keys would be recorded twice */
static void sr_start(int k, int key)
{
    int mod = seq_module();
    if (mod < 0 || k < 0 || k >= seq_len(mod))
        return;
    if (ctl_modern) {
        vp_release();                            /* (the held step's undo ends before the recording's begins) */
        seq_lpg = 0;
    }
    sr_on = eng_transport_running() ? 1u : 2u;
    sr_k = (uint8_t)k;
    sr_keys = 0;
    sr_n = 0;
    sr_skip = key >= 0 ? 1u << key : 0u;
    sr_trk = seq_trk;
    sr_gen = eng_generation();
    eng_undo_begin(0);                           /* (the run is one undo, #333: what it writes, from its first write) */
    seq_held = -1;
    sr_move(mod, 0);                             /* (the view shows the cursor's 16 steps) */
    ui_rows();
}

/* step record ends (HOME, SEQ, REC, ALGO, another page or patch): a chord still held is not written; its keys sound
 * until let go */
static void sr_stop(void)
{
    if (!sr_on)
        return;
    sr_on = 0;
    eng_undo_end();
    sr_skip = 0;
    sr_keys = 0;
    sr_n = 0;
    ui_rows();
}

/* LFO in step record (panel.c): MODERN rests only on an unused short release, ties on press. No key held, a rest
 * and on one; keys held, the tie: the notes still held go on through
 * the next step and the cursor moves there, from the pattern's last step across the loop point to step 1 (D-807, as the
 * drum grid's tie, D-531). A held note the tie brings round onto its own step is a drone (DRONE, D-819); once every held
 * note is one the chord is written, the held keys' releases then do nothing and the cursor stays on that step */
static void sr_lfo(void)
{
    if (!sr_guard()) return;
    int mod = seq_module();
    uint32_t i, held;
    if (mod < 0)
        return;
    if (!sr_keys) {
        sr_clear(mod, sr_k);
        sr_move(mod, 1);
        return;
    }
    if (sr_skip & SR_EDIT)
        return;
    sr_k = (uint8_t)(((int32_t)sr_k + 1) % seq_len(mod));
    sr_wrap |= !sr_k;
    for (i = 0, held = 0; i < sr_n; i++)
        if (sr_hold[i] && sr_at[i] == sr_k) {
            sr_hold[i] = 0;
            sr_end[i] = SR_DRONE;
            if (!ctl_modern)                     /* (MODERN: the grid, D-1976) */
                seq_msg_due = MSG_DRONE;
        } else
            held |= sr_hold[i];
    sr_put(mod, sr_from, sr_k, 1);
    if (!held) {
        sr_skip |= sr_keys;
        sr_keys = 0;
        sr_n = 0;
    }
    sr_move(mod, 0);                             /* (the view follows the cursor) */
}

/* K4 in step record. No key held: the cursor, nothing written. Keys held (D-807, the owner 2026-12-10): each click right
 * ties the held notes onto the next step, as LFO does, so a long note is drawn by turning; each click left takes back
 * the last tie, never past the step the chord started on, and only while every note of it is still held (a note let go
 * keeps its length) */
static void sr_knob(int32_t clicks)
{
    if (!sr_guard()) return;
    int mod = seq_module();
    uint32_t i, all = 1;
    if (mod < 0 || !clicks)
        return;
    if (!sr_keys) {
        sr_move(mod, clicks);
        return;
    }
    if (sr_skip & SR_EDIT)
        return;
    for (; clicks > 0 && sr_keys; clicks--)
        sr_lfo();
    for (i = 0; i < sr_n; i++)
        all &= sr_hold[i] != 0;
    for (; clicks < 0 && sr_keys && all && (sr_k != sr_from || sr_wrap); clicks++) {
        if (!sr_k) {
            sr_k = (uint8_t)(seq_len(mod) - 1);
            sr_wrap = 0;
        } else
            sr_k--;
        sr_put(mod, sr_from, sr_k, 1);
        sr_move(mod, 0);                         /* (the view follows the cursor) */
    }
}

/* a key in step record (seq_key). A press sounds its note through the track and joins the chord on the cursor's step;
 * the last release writes the chord and moves the cursor on. Black key 10 (no chord held): back one step, cleared; on a
 * drum grid whose black key 10 plays a row (D-520) that row instead, and SEL held + black key 10 the step back */
static void sr_key(uint32_t n, int down)
{
    if (!sr_guard()) return;
    int mod = seq_module(), p, map = seq_map();
    uint32_t bit = 1u << n, i;
    if (sr_skip & bit) {
        if (!down) {
            sr_skip &= ~bit;
            seq_thru_up(n);
        }
        return;
    }
    if (mod < 0)
        return;
    if (n == SR_BACK && !(sr_keys & bit) && !ctl_modern   /* (MODERN: a key as the others; SELECT back, LFO the rest) */
        && (!down || map < 0 || drum_key_row(seq_rl_n, seq_black(n)) < 0 || (panel_held >> BTN_PEN & 1u))) {
        if (down && (panel_held >> BTN_PEN & 1u))
            seq_pen_ms = fm1_ms | 1u;            /* (SEL's release then does not open the SONG page) */
        if (down && !sr_keys) {
            sr_move(mod, -1);
            sr_clear(mod, sr_k);
        }
        return;
    }
    if (!down) {
        if (!(sr_keys & bit)) {
            seq_thru_up(n);                      /* (a key held from before step record: its note ends) */
            return;
        }
        sr_keys &= ~bit;
        seq_thru_up(n);
        for (uint32_t j = 0; j < sr_key_count(n); j++) {
            i = *sr_index(n, j);
            if (i < sr_n && sr_hold[i] && !--sr_hold[i]) sr_end[i] = sr_k;
        }
        sr_key_count_set(n, 0);
        if (sr_keys) {
            if (ctl_modern && map < 0)
                ui_rows();
        } else if (sr_skip & SR_USED) {          /* (its hold used: nothing written) */
            if (sr_skip & SR_EDIT)
                vp_from = -1;
            sr_n = 0;
            ui_rows();
        } else {                                 /* the last key let go: the chord written, the cursor on one */
            int wrote = sr_put(mod, sr_from, sr_k, 1);
            sr_n = 0;
            if (wrote) sr_move(mod, 1);
        }
        return;
    }
    if ((p = sr_pitch(map, n)) < 0)
        return;                                  /* (a drum grid's key that reaches no row: silent, D-805) */
    if (map < 0 && (p < seq_roll_lo || p > seq_roll_lo + 7)) {
        seq_roll_show(p, 0);                     /* a note off the roll's view: the view moves to its page, as the pen's
                                                  * (#582, D-809), so its pitch and its tie show */
        if (!ctl_modern)
            ui_rows();
    } else if (map >= 0 && drum_key_row(seq_rl_n, seq_black(n)) >= 0)
        seq_row_show((uint32_t)drum_key_row(seq_rl_n, seq_black(n)));   /* (a row past the bank shown: its bank, D-521) */
    if (!sr_keys) {                              /* a new chord on the cursor's step, over the track as it is now */
        sr_n = 0;
        sr_skip &= ~(SR_USED | SR_EDIT);
        sr_from = sr_k;
        sr_wrap = 0;
        seq_held_keep(mod);
    }
    uint8_t notes[8];
    uint32_t count = eng_steps_input_notes((uint32_t)mod, (uint32_t)p, notes), need = 0, j;
    /* Accept the whole gesture or none; never silently record half a chord. */
    for (j = 0; j < count; j++) {
        for (i = 0; i < sr_n && !(sr_note[i] == notes[j] && sr_at[i] == sr_k); i++);
        if (i == sr_n) need++;
    }
    if (sr_n + need > SR_NOTES) { ui_msg("CHORD FULL", 1500); return; }
    seq_thru_up(n);
    sr_key_count_set(n, count);
    seq_thru_mod[n] = (uint8_t)mod;
    for (j = 0; j < count; j++) {
        for (i = 0; i < sr_n && !(sr_note[i] == notes[j] && sr_at[i] == sr_k); i++);
        if (i == sr_n) {
            sr_note[i] = notes[j]; sr_at[i] = sr_k; sr_hold[i] = 0; sr_n++;
        }
        sr_vel[i] = (panel_held >> BTN_ACC & 1u) ? ACCENT_VEL : STEP_VEL;
        sr_hold[i]++;
        *sr_index(n, j) = (uint8_t)i;
        if (map >= 0 || sr_preview) {
            uint32_t held = 0;
            for (uint32_t k = 0; k < 27u; k++)
                for (uint32_t z = 0; z < seq_aud_count(k); z++)
                    if (seq_thru_mod[k] == (uint8_t)mod && seq_aud_note(k, z) == notes[j]) held = 1;
            if (!held) eng_steps_thru((uint32_t)mod, notes[j], sr_vel[i]);
            seq_aud_add(n, notes[j]);
        }
    }
    sr_keys |= bit;
    if (ctl_modern && map < 0)
        ui_rows();
}

/* MODERN: FX, ARP or OCT pressed or K1..K4 turned (panel.c): a chord's keys held in step record are used */
static void sr_keys_use(void)
{
    if (sr_on && sr_keys)
        sr_skip |= SR_USED;
}

/* Toggling preview does not write, move the cursor, or change the held chord. */
static void sr_preview_toggle(void)
{
    if (!sr_guard()) return;
    uint32_t n;
    sr_preview = !sr_preview;
    if (!sr_preview)
        for (n = 0; n < 27u; n++)
            if (sr_keys >> n & 1u)
                seq_thru_up(n);
    seq_pen_ms = fm1_ms | 1u;                     /* SEL's release must not open SONG */
    ui_msg(sr_preview ? MSG_NOTE_PREVIEW_ON : MSG_NOTE_PREVIEW_OFF, 1500);
    ui_rows();
}

static void sr_pitch_edit(int mod, uint32_t n, uint32_t k);
/* Step-record keys, or drum-grid rows and steps. Piano-roll playing is handled by panel_key. */
static __attribute__((noinline)) void seq_key(uint32_t n, int down)
{
    int w = seq_white(n), b = seq_black(n), mod = seq_module(), map = seq_map();
    int fx = seq_accent();
    if (sr_on) {                                 /* CLASSIC's pen. MODERN dispatches LFO + a pitch directly to sr_pitch_edit. */
        if (!ctl_modern && down && mod >= 0 && map < 0 && (panel_held >> BTN_PEN & 1u)) {
            if (!sr_guard())
                return;
            seq_roll_aim(mod);
            if (sr_keys)
                seq_pen(mod, n);
            else
                sr_pitch_edit(mod, n, sr_k);
            ui_rows();
            return;
        }
        sr_key(n, down);
        return;
    }
    if (map < 0)
        return;                                  /* melodic keys belong to panel_key outside step record */
    if (!down) {
        if (w >= 0 && !hand_on() && (ctl_modern ? seq_held >= 0 && seq_held_key == (uint8_t)n : seq_held == seq_pg * 16 + w)) {
            seq_held_tap_done(mod);              /* (a tap: its step switched now; a step used while held: nothing) */
            if (ctl_modern)
                vp_release();                    /* (its moves' and copies' undo) */
            seq_held = -1;
            ui_rows();  /* (the hint line: no step held, #450) */
        }
        seq_thru_up(n);
        return;
    }
    if (mod < 0)
        return;
    if (b >= 0) {
        int k = drum_key_row(seq_rl_n, b);
        if (k < 0)
            return;
        /* the row's note sounds through the track while the key is held (#368, the owner 2026-10-28: running or stopped)
         * and the row is picked, REC on or off (#395), the grid showing its bank (D-521); while REC records the track (it
         * is armed: seq_rec_sync) the note is recorded as a live take records it (the nearest step, the whole steps held,
         * at least one: eng_steps_rec, laid over the track by seq_take). ROW PREVIEW OFF (#1636): a pick REC does not
         * record sounds nothing */
        seq_row_show((uint32_t)k);
        seq_thru_up(n);
        seq_row_key = (int8_t)n;                 /* (OCT meanwhile: the row's offset, D-844) */
        seq_row_list = (uint8_t)k;
        seq_hold_ms = fm1_ms;
        if (cfg.row_quiet && !(seq_rec && seq_mod_armed(mod)))
            return;
        seq_thru_mod[n] = (uint8_t)mod;
        seq_thru_note[n] = (uint8_t)(seq_list_note((uint32_t)k) + 1u);
        eng_steps_thru((uint32_t)mod, seq_thru_note[n] - 1u, fx ? ACCENT_VEL : STEP_VEL);
        return;
    }
    if (w < 0)
        return;
    {
        int k = seq_pg * 16 + w;
        uint32_t note = seq_grid_note(map, seq_row), have;
        if (k >= seq_len(mod))
            return;
        if (hand_on())                           /* (a white key held takes over from a step in hand) */
            hand_drop();
        seq_held_tap_done(mod);                  /* (a white key still held, not used: its step switched first) */
        if (ctl_modern)
            vp_release();
        if (fx || !ctl_modern)
            seq_held_keep(mod);
        if (!ctl_modern && (panel_held >> BTN_LFO & 1u)) {   /* CLASSIC's tie */
            seq_roll_tie(mod, (uint32_t)k, note);
            seq_sync(mod);
            ui_rows();
            return;
        }
        if (seq_held < 0) {
            seq_lpg = 0;                         /* (a new hold starts on the note's stop, the grid: #1213 P1) */
            seq_hold_ms = fm1_ms;
        }
        seq_held = (int8_t)k;
        seq_held_key = (uint8_t)n;
        if (!fx) {                               /* a plain press: the step held, switched on its release if not used */
            seq_held_turned = 1;                 /* (nothing to undo) */
            seq_held_tap = 1;
            seq_held_note = (uint8_t)note;
            ui_rows();  /* (the hint line: a step held, #450) */
            return;
        }
        have = eng_steps_note((uint32_t)mod, (uint32_t)k, note);
        vp_begin();
        if (have)                                /* FX held: the accent on / off, at the press */
            eng_steps_overdub((uint32_t)mod, (have & ~(127u << 19)) | (uint32_t)(((have >> 19) & 127u) == ACCENT_VEL ? STEP_VEL : ACCENT_VEL) << 19);
        else                                     /* (a step a tie runs through: the tie cut before it, #368 on a drum track) */
            seq_roll_toggle(mod, (uint32_t)k, note, ACCENT_VEL);
        vp_end();
        seq_sync(mod);
        ui_rows();
    }
}

/* the held step's note in the selected row, the step used (its release switches nothing) and an FX press's switch undone
 * once (an edit means it should play): its note word, put there if it was not, 0 when it cannot be there */
static uint32_t seq_grid_held(int map, int mod)
{
    uint32_t note, w;
    if (ctl_modern && map < 0)
        return vp_word(mod, seq_held);
    note = seq_grid_note(map, seq_row);
    seq_held_tap = 0;
    if (!seq_held_turned) {
        vp_begin();
        seq_held_turned = 1;
        (void)eng_steps_set_notes((uint32_t)mod, seq_held_notes, seq_held_n);
    }
    if (!(w = eng_steps_note((uint32_t)mod, (uint32_t)seq_held, note))) {
        vp_begin();
        eng_steps_toggle((uint32_t)mod, (uint32_t)seq_held, note, STEP_VEL);
        w = eng_steps_note((uint32_t)mod, (uint32_t)seq_held, note);
    }
    return w;
}

/* SELECT (a drum track) or K3 (the roll) turned with a step held: the selected row's note's chance, 5 % a click */
static void seq_chance(int32_t clicks)
{
    int mod = seq_module(), map = seq_map();
    uint32_t w;
    int32_t code;
    char m[24];
    if (mod < 0 || seq_held < 0 || !(w = seq_grid_held(map, mod)))
        return;
    code = clampi((int32_t)((w >> 26) & 31u) - clicks, 0, 19);   /* (a trig condition: from 100 %; the chance takes its place) */
    if (((w >> 26) & 31u) == ENG_NOTE_COND)
        code = clampi(-clicks, 0, 19);
    eng_steps_overdub((uint32_t)mod, (w & ~(31u << 26)) | (uint32_t)code << 26);
    seq_sync(mod);
    put0(put_int(put(m, "CHANCE "), 100 - 5 * code), "%");
    ui_msg(m, 1000);
    ui_rows();
}

/* trig conditions (#674, D-830; track.ts COND_ORDER, condName): the i-th condition a knob steps through (0 none, FILL,
 * NOT FILL, PRE, NOT PRE, NEI, NOT NEI, 1ST, NOT 1ST, 1:2, 2:2, 1:3 .. 8:8, NOT 1:2 .. NOT 8:8), and a condition's name */
#define SEQ_CONDS 79
static uint32_t seq_cond_at(int32_t i)
{
    uint32_t b = 2u, inv = 0;
    if (i <= 0)
        return 0;
    if (i <= 8)
        return (uint32_t)(i + 1) / 2u | (i & 1 ? 0u : 0x40u);
    i -= 9;
    if (i >= 35) {
        i -= 35;
        inv = 0x40u;
    }
    while ((uint32_t)i >= b)
        i -= (int32_t)b++;
    return inv | (b - 1u) << 3 | (uint32_t)i;
}
static char *seq_cond_name(char *p, uint32_t c)
{
    static const char KIND[5][5] = {"OFF", "FILL", "PRE", "NEI", "1ST"};
    if (c & 0x40u)
        p = put(p, "NOT ");
    if (!(c >> 3 & 7u))
        return put(p, KIND[c & 7u]);
    p = put_int(p, (int32_t)(c & 7u) + 1);
    *p++ = ':';
    return put_int(p, (int32_t)(c >> 3 & 7u) + 1);
}
/* K4 turned with a step held: the selected row's note's trig condition, a click a step through seq_cond_at (it takes
 * the note's chance away; the bar names it: COND 3:4) */
static void seq_cond(int32_t clicks)
{
    int mod = seq_module(), map = seq_map();
    uint32_t w, c, note;
    int32_t i;
    char m[24];
    if (mod < 0 || seq_held < 0 || !(w = seq_grid_held(map, mod)))
        return;
    note = (w >> 12) & 127u;
    c = eng_steps_cond((uint32_t)mod, (uint32_t)seq_held, note);
    for (i = 0; i < SEQ_CONDS && seq_cond_at(i) != c; i++)
        ;
    c = seq_cond_at(clampi((i < SEQ_CONDS ? i : 0) + clicks, 0, SEQ_CONDS - 1));
    if (eng_steps_cond_set((uint32_t)mod, (uint32_t)seq_held, note, c) < 0) {
        ui_msg("TRACK FULL: 256 NOTES", 1500);
        return;
    }
    seq_sync(mod);
    seq_cond_name(put(m, "COND "), c)[0] = 0;
    ui_msg(m, 1000);
    ui_rows();
}

static int sr_edit_put(int mod, uint32_t *w, uint32_t m);

/* A chord edit may need an extra word per note. Build the entire change before writing,
 * preserving each note's other attributes. Negative arguments leave that field alone. */
static __attribute__((noinline)) int vp_chord_data(int mod, int chance, int ratchet, int micro)
{
    const uint32_t *ws;
    uint32_t out[TRACK_NOTES_MAX + 3u], n = 0;
    int nn = eng_steps_notes((uint32_t)mod, &ws);
    for (int i = 0; i < nn; i++) {
        uint32_t w = ws[i];
        if (NW_AT(w) != (uint32_t)seq_held)
            out[n++] = w;
        else {
            uint32_t c = NW_MARKED(w) ? ENG_COND_OF(ws[i + 1]) : 0;
            if (c)
                i++;
            uint32_t x = i + 1 < nn && ENG_IS_TIME(ws[i + 1]) ? ws[i + 1] : 0;
            if (x)
                i++;
            if (chance >= 0) {
                c = seq_cond_at(chance - 19);
                w = (w & ~(31u << 26)) | (c ? ENG_NOTE_COND : (uint32_t)chance) << 26;
            } else {
                uint32_t r = ratchet > 0 ? (uint32_t)ratchet : x ? ENG_TIME_RATCHET(x) : 1u;
                int m = ratchet > 0 ? (x ? ENG_TIME_MICRO(x) : 0) : micro;
                x = r == 1u && !m ? 0 : ENG_TIME_WORD(w, r, m);
            }
            out[n++] = w;
            if (c)
                out[n++] = ENG_COND_WORD(w, c);
            if (x)
                out[n++] = x;
        }
        if (n > TRACK_NOTES_MAX) {
            seq_msg_due = "TRACK FULL: 256 NOTES";
            return 0;
        }
    }
    vp_begin();
    return sr_edit_put(mod, out, n);
}

/* ratchets, flams and micro timing (#675, #677; track.ts RATCHET_MAX, HITS_FLAM, MICRO_STEPS, microName): with a step
 * held, PRESET turned steps the selected row's note's hits (x1 .. x5, then a flam: ENG_HITS_FLAM, a click one), OCT- /
 * OCT+ its micro timing (a press 1/24 of a step earlier / later, -23/24 .. +23/24); the bar names it: RATCHET x3, FLAM,
 * MICRO +5/24 (OFF at x1 and 0) */
static void seq_timing(int32_t ratchet_clicks, int32_t micro_clicks)
{
    int mod = seq_module(), map = seq_map(), roll = ctl_modern && map < 0;
    uint32_t w, x, note, r;
    int32_t m;
    char msg[24], *p;
    if (mod < 0 || seq_held < 0 || (ctl_modern && ((!sr_on && seq_lpg) || !vp_ready())) || !(w = seq_grid_held(map, mod)))
        return;                                  /* (MODERN's roll: the step's own notes alone, none added) */
    seq_held_tap = 0;                            /* (the step used: its release switches nothing) */
    note = (w >> 12) & 127u;
    x = eng_steps_time((uint32_t)mod, (uint32_t)seq_held, note);
    r = (uint32_t)clampi((int32_t)(x ? ENG_TIME_RATCHET(x) : 1u) + ratchet_clicks, 1, (int32_t)ENG_HITS_FLAM);
    m = clampi((x ? ENG_TIME_MICRO(x) : 0) + micro_clicks, -MICRO_MAX, MICRO_MAX);
    if (roll && !vp_pitches()) {
        if (!vp_chord_data(mod, -1, ratchet_clicks ? (int)r : 0, m))
            return;
    } else {
        if (roll && r == (x ? ENG_TIME_RATCHET(x) : 1u) && m == (x ? ENG_TIME_MICRO(x) : 0))
            return;
        vp_begin();
        if (eng_steps_time_set((uint32_t)mod, (uint32_t)seq_held, note, r, m) < 0) {
            ui_msg("TRACK FULL: 256 NOTES", 1500);
            return;
        }
        seq_sync(mod);
    }
    if (roll)
        seq_roll_show((int32_t)note, 0);
    if (ratchet_clicks && r == ENG_HITS_FLAM)
        p = put(msg, "FLAM");
    else if (ratchet_clicks) {
        p = put(msg, "RATCHET ");
        if (r > 1u) {
            *p++ = 'X';
            p = put_int(p, (int32_t)r);
        } else
            p = put(p, "OFF");
    } else {
        p = put(msg, "MICRO ");
        if (m) {
            if (m > 0)
                *p++ = '+';
            p = put(put_int(p, m), "/");
            p = put_int(p, MICRO_STEPS);
        } else
            p = put(p, "OFF");
    }
    *p = 0;
    if (!hs_want())                              /* (MODERN: the bar shows FX's and OCT's values, D-1944) */
        ui_msg(msg, 1000);
    ui_rows();
}

/* the drum grid's row list entry i: its feel offset (D-844) in 24ths, -MICRO_MAX..MICRO_MAX (0: none, or no Drum map row) */
static int32_t seq_row_off(uint32_t i)
{
    return i < seq_rl_n && seq_rl_row[i] < ENG_DRUM_ROWS
           ? clampi((eng_get_param(seq_rl_map[i], DRUMMAP_P_OFF1 + seq_rl_row[i]) + 32768) >> 16, -MICRO_MAX, MICRO_MAX) : 0;
}
/* OCT- / OCT+ with a drum grid's row key held (D-844): that row's feel offset (its Drum map's off1..off8) 1/24 of a step
 * earlier / later a press, -23/24 .. +23/24, set as a device page sets it; the bar names it: SNARE OFFSET +5/24 (at 0:
 * SNARE OFFSET 0). 0: no row key held here (OCT does its own job) */
static __attribute__((noinline)) int seq_row_offset(int32_t clicks)
{
    int mod = seq_module();
    uint32_t map, par;
    int32_t v;
    char msg[32], name[ENG_DRUM_NAME + 8u], *p;
    if (seq_row_key < 0 || sr_on || mod < 0 || seq_thru_mod[seq_row_key] != (uint8_t)mod || seq_map() < 0
        || seq_row_list >= seq_rl_n || seq_rl_row[seq_row_list] >= ENG_DRUM_ROWS)
        return 0;
    map = seq_rl_map[seq_row_list];
    par = DRUMMAP_P_OFF1 + seq_rl_row[seq_row_list];
    v = clampi(seq_row_off(seq_row_list) + clicks, -MICRO_MAX, MICRO_MAX);
    (void)dp_param_set(map, par, v * 65536);
    seq_hold_ms = 0;                             /* (MODERN: the row's bar at once, held_ui.c hs_want) */
    drum_row_name(seq_rl_map, seq_rl_row, seq_row_list, name);
    caps(msg, name, str_len(name), 10u);
    p = put(str_end(msg), " OFFSET ");
    if (v > 0)
        *p++ = '+';
    p = put_int(p, v);
    if (v) {
        p = put_int(put(p, "/"), MICRO_STEPS);
    }
    *p = 0;
    ui_msg(msg, 1000);
    ui_rows();
    return 1;
}

/* a note number as the LCD writes it: C4, F#2 (60 = C4) */
static char *seq_note_name(char *p, uint32_t n)
{
    static const char NAMES[12][3] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    p = put(p, NAMES[n % 12u]);
    return put_int(p, (int32_t)(n / 12u) - 1);
}

/* the held step's note: STEP n  C#4  VEL 100 (a drum track: no note, it is the row's) */
static void seq_held_msg(int map, uint32_t w)
{
    char m[32], *p;
    p = put_int(put(m, "STEP "), seq_held + 1);
    if (map < 0)
        p = seq_note_name(put(p, "  "), (w >> 12) & 127u);
    p = put(p, "  VEL ");
    put_int(p, (int32_t)((w >> 19) & 127u));
    if (!hs_want())                              /* (MODERN: its caps show it, D-1944) */
        ui_msg(m, 1200);
}

/* K1 / K2 turned with a step held: the selected row's note's velocity (K2, 1 a click, 5 when turned fast); on the roll K1
 * its pitch, a semitone a click past the step's other notes, the selected row following it (a drum track: its note is
 * the row's) */
static void seq_value(int32_t note_clicks, int32_t vel_clicks, int fast)
{
    int mod = seq_module(), map = seq_map();
    uint32_t w;
    if (mod < 0 || seq_held < 0 || (!vel_clicks && (!note_clicks || map >= 0)))
        return;
    if (map < 0)
        seq_roll_aim(mod);
    if (!(w = seq_grid_held(map, mod)))
        return;
    if (vel_clicks) {
        int32_t vel = clampi((int32_t)((w >> 19) & 127u) + vel_clicks * (fast ? 5 : 1), 1, 127);
        w = (w & ~(127u << 19)) | (uint32_t)vel << 19;
        vp_begin();
        eng_steps_overdub((uint32_t)mod, w);
    }
    if (note_clicks && map < 0) {
        int32_t p = (int32_t)((w >> 12) & 127u), d = note_clicks < 0 ? -1 : 1, c = note_clicks < 0 ? -note_clicks : note_clicks, q = p;
        while (c > 0 && q + d >= 0 && q + d <= 127) {   /* (a pitch the step already holds is stepped over) */
            q += d;
            if (!eng_steps_note((uint32_t)mod, (uint32_t)seq_held, (uint32_t)q))
                c--, p = q;
        }
        if (p != (int32_t)((w >> 12) & 127u)) {
            uint32_t c = eng_steps_cond((uint32_t)mod, (uint32_t)seq_held, (w >> 12) & 127u);   /* (its condition goes along, */
            uint32_t tw = eng_steps_time((uint32_t)mod, (uint32_t)seq_held, (w >> 12) & 127u);  /* and its ratchet and micro timing) */
            eng_steps_toggle((uint32_t)mod, (uint32_t)seq_held, (w >> 12) & 127u, STEP_VEL);   /* (off: it is there) */
            w = (w & ~(127u << 12)) | (uint32_t)p << 12;
            eng_steps_overdub((uint32_t)mod, w);
            if (c)
                (void)eng_steps_cond_set((uint32_t)mod, (uint32_t)seq_held, (uint32_t)p, c);
            if (tw)
                (void)eng_steps_time_set((uint32_t)mod, (uint32_t)seq_held, (uint32_t)p, ENG_TIME_RATCHET(tw), ENG_TIME_MICRO(tw));
            seq_roll_show(p, 0);
        }
    }
    seq_sync(mod);
    seq_held_msg(map, w);
    ui_rows();
}

/* ---- step record's step editing on the roll (#1925, D-1577, D-1578: Circuit's step editing with Push's knobs). The
 * cursor's step stands for a held step: the info line names its notes, their keys light at the middle level (seq_leds),
 * SEL held + a key adds that pitch to it or deletes it, K3 sets the length and K2 the velocity of all its notes. Each
 * edit goes into the run's undo (sr_start). MODERN also lets one held pitch target its own note instead of writing. */

/* the cursor's step's longest note (the first of the longest), 0 none: the length and velocity the step shows, an added
 * note takes and K2 / K3 start from */
static uint32_t sr_step_main(int mod, uint32_t k)
{
    const uint32_t *ws;
    int i, nn = eng_steps_notes((uint32_t)mod, &ws);
    uint32_t x = 0;
    for (i = 0; i < nn; i++)
        if ((ws[i] & 63u) == k && (ws[i] >> 19 & 127u) && (!x || ((ws[i] >> 6) & 63u) > ((x >> 6) & 63u)))
            x = ws[i];
    return x;
}

/* the info line in step record on the roll (line: 64 bytes): STEP 1: C4 E4 G4  LEN 4  VEL 100 (the longest note's), the
 * names that do not fit the line's 224 px counted as +n; a step without notes STEP 1: EMPTY */
static void sr_info(int mod, char *line)
{
    const uint32_t *ws;
    int i, nn = eng_steps_notes((uint32_t)mod, &ws);
    uint32_t x = sr_step_main(mod, sr_k), more = 0, room;
    char tail[20], *p, *q;
    if (x) {
        q = put_int(put_ab(tail, "  ", MSG_STEP_LEN), (int32_t)((x >> 6) & 63u) + 1);
        put_int(put_ab(q, "  ", MSG_STEP_VEL), (int32_t)((x >> 19) & 127u));
    } else
        put0(tail, MSG_STEP_EMPTY);
    room = 224u - 24u - text_w(&FONT_S, tail, -1);   /* (24 px for a +n) */
    p = put(put_int(put(line, MSG_BAR_STEP), (int32_t)sr_k + 1), ":");
    for (i = 0; i < nn; i++)
        if ((ws[i] & 63u) == sr_k && (ws[i] >> 19 & 127u)) {
            if (!more && p - line <= 30) {       /* (at most 35 + 5 + 17 characters) */
                q = seq_note_name(put(p, " "), (ws[i] >> 12) & 127u);
                *q = 0;
                if (text_w(&FONT_S, line, -1) <= room) {
                    p = q;
                    continue;
                }
            }
            more++;
        }
    if (more) {
        p = put_int(put(p, " +"), (int32_t)more);
    }
    put0(p, tail);
}

/* the track's notes with an edit (w, m) into the engine, then the patch and the editor; 0 not (the patch is full) */
static int sr_edit_put(int mod, uint32_t *w, uint32_t m)
{
    if (!eng_steps_put_notes((uint32_t)mod, w, m)) {
        seq_msg_due = MSG_NOTE_MEMORY_FULL;
        return 0;
    }
    seq_sync(mod);
    ui_rows();
    return 1;
}

/* LFO held (CLASSIC: SEL) + key n in step record: its pitch deleted from the cursor's step (its condition, ratchet and micro
 * timing with it) when the step holds it, else added with the longest note's length and velocity (an empty step: one step
 * at 100, FX held 127), a note of that pitch sounding into the step ending before it (D-807). The view follows the pitch
 * as the pen's; the bar says D#4 ADDED LEN 4 or E4 DELETED; the cursor stays. Not inlined: the track's copy off
 * seq_key's frame (#1452). MODERN: k the cursor's step, or the step in hand on the roll (a key edits it, an added note heard once, the
 * owner 2026-12-19, D-2008) */
static __attribute__((noinline)) void sr_pitch_edit(int mod, uint32_t n, uint32_t k)
{
    uint32_t w[TRACK_NOTES_MAX], len, x, p, had, m = 0;
    const uint32_t *ws;
    int i, nn;
    char *q;
    if (mod < 0 || !sr_guard() || (sr_on && sr_keys) || k >= (len = (uint32_t)seq_len(mod)))
        return;
    nn = eng_steps_notes((uint32_t)mod, &ws);
    x = sr_step_main(mod, k);
    p = (uint32_t)clampi(53 + (int32_t)n + 12 * octave, 0, 127);
    if (!ctl_modern) {
        seq_pen_ms = fm1_ms | 1u;                /* (SEL's release then opens no SONG page) */
        seq_roll_show((int32_t)p, 0);
    }
    had = eng_steps_note((uint32_t)mod, k, p) != 0u;
    for (i = 0; i < nn; i++) {
        uint32_t y = ws[i];
        if (((y >> 12) & 127u) == p) {
            if ((y & 63u) == k)
                continue;                        /* (the note and its condition and timing words) */
            if (!had && eng_note_through(y, k, len))
                y = eng_note_cut_before(y, k, len);
        }
        w[m++] = y;
    }
    if (!had) {
        if (m >= TRACK_NOTES_MAX) {
            seq_msg_due = "TRACK FULL: 256 NOTES";
            return;
        }
        w[m++] = (x ? x & (ENG_NOTE_WRAP | 63u << 6 | 127u << 19) : ((panel_held >> BTN_ACC & 1u) ? ACCENT_VEL : STEP_VEL) << 19)
            | k | p << 12;
    }
    vp_begin();
    i = sr_edit_put(mod, w, m);
    vp_end();
    if (!i)
        return;
    if (!had && (sr_preview || !sr_on))
        (void)eng_steps_hit_note((uint32_t)mod, p, 0, 0);
    if (ctl_modern) {
        seq_roll_show((int32_t)p, 0);
        return;
    }
    q = seq_note_name(seq_msg_buf, p);
    if (had)
        q = put(q, MSG_NOTE_DELETED);
    else {
        q = put_int(put(q, MSG_NOTE_ADDED), (int32_t)((w[m - 1u] >> 6) & 63u) + 1);
    }
    *q = 0;
    seq_msg_due = seq_msg_buf;
}

/* K3 / K2 in step record on the roll, or with a step selected there on its own four: every note on the cursor's (the
 * selected) step gets the longest note's length + len clicks (1 to the pattern's length; past its last step tied across
 * the loop point, D-807) / its velocity + vel clicks (5 a click turned fast, 1..127). The bar names the value (LEN 2, VEL
 * 96); an empty step: nothing */
static __attribute__((noinline)) void sr_step_knob(int32_t len_clicks, int32_t vel_clicks, int fast)
{
    uint32_t w[TRACK_NOTES_MAX], len, x, l, v, sk = sr_on ? sr_k : (uint32_t)seq_held;
    const uint32_t *ws;
    int i, nn, mod = seq_module();
    int one = ctl_modern && vp_pitches();
    if (!sr_guard() || mod < 0 || (!ctl_modern && sr_keys) || (!sr_on && seq_held < 0) || !(x = one ? vp_word(mod, (int)sk) : sr_step_main(mod, sk)))
        return;
    len = (uint32_t)seq_len(mod);
    l = (uint32_t)clampi((int32_t)((x >> 6) & 63u) + 1 + len_clicks, 1, (int32_t)len);
    v = (uint32_t)clampi((int32_t)((x >> 19) & 127u) + vel_clicks * (fast ? 5 : 1), 1, 127);
    if (one && (!vel_clicks || v == (x >> 19 & 127u)) && (!len_clicks || l == (x >> 6 & 63u) + 1u))
        return;
    nn = eng_steps_notes((uint32_t)mod, &ws);
    for (i = 0; i < nn; i++) {
        uint32_t y = ws[i];
        if ((y & 63u) == sk && (y >> 19 & 127u) && (!one || y == x)) {
            if (len_clicks)
                y = (y & ~(ENG_NOTE_WRAP | 63u << 6)) | (l - 1u) << 6 | (sk + l > len ? ENG_NOTE_WRAP : 0u);
            if (vel_clicks)
                y = (y & ~(127u << 19)) | v << 19;
        }
        w[i] = y;
    }
    vp_begin();
    if (!sr_edit_put(mod, w, (uint32_t)nn))
        return;
    if (one)
        seq_roll_show((int32_t)(x >> 12 & 127u), 0);
    if (!hs_want())                              /* (MODERN: its cap shows it, D-1944) */
        seq_say(vel_clicks ? MSG_STEP_VEL : MSG_STEP_LEN, (int32_t)(vel_clicks ? v : l), "");
}

static void seq_page_step(int d)
{
    int32_t pages = (seq_len(seq_module()) + 15) / 16, pg = clampi(seq_pg + d, 0, pages - 1);
    char m[24], *q = m;
    if (pg == seq_pg)
        return;
    seq_pg = (uint8_t)pg;
    seq_held = -1;
    q = put_int(put(q, "STEPS "), pg * 16 + 1);
    *q++ = '-';
    put_int(q, pg * 16 + 16);
    if (!ctl_modern)                             /* (CLASSIC's OCT alone: MODERN's ALGO moves the cursor, D-1998) */
        ui_msg(m, 800);
    ui_dirty = ui_dirty < 2u ? 1 : 2;           /* (the grid redraws its cells in place) */
}

/* the running patch's copy of a track after an engine edit of its notes (proto.c), and the editor */
static void seq_sync(int mod)
{
    m1_patch_notes((uint32_t)mod);
    m1_track_now((uint32_t)mod);
}

/* REC's recording follows the armed set (#395): a Steps track records while REC is on and it is armed, the others not (the
 * engine's flag per track, eng_steps_rec); none while the count-in runs (#414), but for one with the transport stopped
 * (seq_cin 3: the engine records nothing until it starts, and then from its first sample). Every pass (seq_take), and
 * at once after REC or an arm */
static void seq_rec_sync(void)
{
    int t, n = eng_steps_count();
    for (t = 0; t < n; t++) {
        int mod = eng_steps_module((uint32_t)t);
        int on = seq_rec && (!seq_cin || seq_cin == 3u) && seq_mod_armed(mod);
        int p = eng_motion_finish((uint32_t)mod, on);
        if (p >= 0) {
            (void)m1_patch_locks();
            pages_ensure();
            m1_locks_now((uint32_t)mod, (uint32_t)p);
        }
        eng_steps_rec((uint32_t)mod, on);
    }
}

/* recording ends (REC again, PLAY, any stop of the transport): the notes still held are recorded when let go; a
 * count-in still running is dropped, nothing recorded. REC follows the transport (the owner 2026-12-10, D-801): a stop
 * on the SEQ page turns the live take back into step record, its cursor on the first step of the page shown */
static void seq_rec_off(void)
{
    uint32_t bars;
    int back = seq_rec && !eng_transport_running() && page == PAGE_SEQ && !sr_on;
    int was = seq_rec;
    seq_rec = 0;
    if (seq_cin && eng_count_in_left(&bars) < 0) {   /* (REC off in its count-in: its click ends too, and a count-in */
        seq_cin_stop();                              /* from a stop with its transport, whose Start asked for is */
        if (seq_cin == 3u)                           /* dropped; a leader's goes on) */
            midi_send_play(0u, 0u);
    }
    seq_cin = 0;
    seq_rec_sync();                              /* close each overdub before closing the take's undo */
    if (was) {
        eng_undo_end();
        seq_undo_take = 1;
    }
    ent_keys = 0;
    ui_dirty = 2;
    if (back)
        sr_start(SR_HOME, -1);
}

/* the armed set becomes `mask` (#395: SEL on a device page or an environment row, the SEQ page's track), the editor's FM-1
 * tab told; while REC is on, the tracks armed now record and the others stop (seq_rec_sync) */
static void seq_arm_set(eng_mset_t mask)
{
    if (mset_eq(mask, eng_arm_mask_get()))
        return;
    eng_arm_mask(mask);
    m1_arms_now(eng_arm_mask_get());
    seq_rec_sync();
    seq_track_redraw();
}

/* the SEQ page arms the track it shows (#395): opening the page (panel.c page_show), ALGO there (seq_select), or another
 * patch while it shows (seq_poll) arm that track and disarm the rest. opening: the page opens, and while REC records a
 * track (the first armed) it shows that one, so the recording goes on there (D-547) */
static uint32_t seq_armed_gen;          /* the patch the page last armed its track in */
static void seq_arm_shown(int opening)
{
    int mod, t = seq_armed_trk();
#ifdef MT_CONTROLS
    if (ctl_modern)
        pages_ensure();
#endif
    if (opening && seq_rec && t >= 0 && (uint32_t)t != seq_trk) {
        seq_trk = (uint8_t)t;
        seq_pg = 0;
        if (ctl_modern)
            sr_k = 0;
        seq_row = 0;
        seq_view = drum_bank;
        seq_held = -1;
        seq_roll_trk = -1;
#ifdef MT_CONTROLS
        if (ctl_modern && pages_track_home(seq_module(), 0, 0))
            m1_focus_now(pg_cur_dev, pg_cur_page);
#endif
    }
    seq_clamp();
    mod = seq_module();
    seq_armed_gen = pages_gen();
    if (mod >= 0) {
        eng_mset_t was = eng_arm_mask_get();
        seq_arm_set(eng_arms((uint32_t)mod));
        if (!mset_eq(eng_arm_mask_get(), was))          /* (#582: the page changed the arming, which stays after it: seq_leave says so) */
            seq_page_armed = (uint8_t)(seq_trk + 1u);
    }
}

#ifdef MT_CONTROLS
/* Move the keyboard, the recording destination and SOUND together, not the transport.
 * A chord still held belongs to the old track. Its releases still owe note-offs there. */
static void mt_focus(uint32_t ordinal, int arm)
{
    if (!ctl_modern || ordinal >= (uint32_t)eng_steps_count())
        return;
    pages_ensure();
    sr_guard();
    if (ordinal != seq_trk) {
        if (sr_on) {
            if (sr_keys && !(sr_skip & SR_USED) && !sr_put(seq_module(), sr_from, sr_k, 1))
                return;
            sr_skip |= sr_keys;
            sr_keys = sr_n = 0;
            sr_trk = (uint8_t)ordinal;
        } else
            sr_k = 0;
        seq_view_track(ordinal);
    }
    if (arm)
        seq_arm_shown(0);
    else
        seq_armed_gen = pages_gen();             /* same track, rebuilt graph: keep its restored arming */
    uint32_t track = pages_track_device(seq_module());
    if (track < pg_ndev && (pg_cur_dev >= pg_ndev || mt_owner[pg_cur_dev] != track) && pages_track_home(seq_module(), 0, 0))
        m1_focus_now(pg_cur_dev, pg_cur_page);
    pg_strip_dirty = 1;
    ui_dirty = 2;
}
#endif

/* the bar names what records (D-549): REC and the track, REC n TRACKS, or REC: NO TRACK ARMED (REC still runs: a track
 * armed later records) */
static void seq_rec_msg(void)
{
    int t, n = 0, first = -1;
    char m[32], name[TRACK_NAME_MAX + 8];
    for (t = 0; t < eng_steps_count(); t++)
        if (seq_mod_armed(eng_steps_module((uint32_t)t)) && !n++)
            first = t;
    if (ctl_modern && n)                         /* (MODERN: REC's light, the footer or STEPS' header, D-1976) */
        return;
    if (!n)
        put0(m, ctl_modern ? MSG_REC_NO_TRACK_M : MSG_REC_NO_TRACK);
    else if (n == 1) {
        seq_name((uint32_t)first, name);
        put_ab0(m, MSG_REC, name);
    } else {
        put0(put_int(put(m, MSG_REC), n), MSG_REC_TRACKS);
    }
    ui_msg(m, 1200);
}

/* the count-in from a stop (seq_count_start) as the bar and REC's LED show it, for REC's take and SONG's (seq_cin_poll) */
static void seq_cin_go(uint32_t bars)
{
    seq_cin = 3;
    seq_cin_bars = (uint8_t)bars;
    seq_cin_bar = (uint8_t)eng_bar_ticks();
    seq_cin_beat = (uint8_t)eng_beat_ticks();
    seq_cin_shown = 0xFF;
    seq_cin_lit = 1;
    ui_msg(MSG_COUNT_IN, 4000);
}
/* REC let go (panel.c, which started the transport first when it was stopped; not after REC held + a black key armed a
 * track), on any page (#395): recording off, or on for the armed Steps tracks, after the count-in when the setting is on
 * (#414: the bar says COUNT-IN until its first beat). The page stays */
static int seq_rec_join(void);
static void seq_rec_go(uint32_t bars);
static void seq_rec_press(void)
{
    sr_stop();                                   /* (REC ends step record, then acts: D-808) */
    if (seq_rec) {
        seq_rec_off();
        if (!ctl_modern)                         /* (MODERN: REC's light, the footer or STEPS' header, D-1976) */
            ui_msg(MSG_REC_OFF, 1000);
        return;
    }
    seq_rec_go(cfg.count_in);
}
/* REC from a stop, or PLAY in step record, with COUNT-IN on (D-803, #1893): the count-in with the transport held stopped,
 * so the cursor waits at the start; the transport and the take begin together on its downbeat, where PLAY starts (the
 * pattern's top; on the SONG page its cursor's entry, as Song Position and Continue: song_play_spp), PLAY's Start or
 * Continue going out then (eng_count_start). 0 when it does not: COUNT-IN OFF, a count-in from a stop already (play
 * once's), FM-1 LINK's leader counting in (REC joins it: seq_rec_join). The page's engine counts the same (js_cin) */
static int seq_count_start(void)
{
    uint32_t bars, spp;
    if (!cfg.count_in || eng_once_state() || eng_count_in_left(&bars) >= 0)
        return 0;
    spp = song_play_spp();
    midi_send_play(spp ? 0xFBu : 0xFAu, spp);
    eng_count_start(cfg.count_in, spp * 6u);
    seq_cin_click = cfg.count_in | 0x80u | spp << 8;
    seq_cin_asked++;
    return 1;
}
/* the live take begins: REC's own press, PLAY in step record, or any start of the transport in step record (seq_take).
 * `bars` of count-in only from a stop, where seq_count_start holds the transport through them (seq_cin 3); with the
 * transport running it records at once, from the step playing (the owner 2026-12-11, D-803: a punch-in, no count-in) */
static void seq_rec_go(uint32_t bars)
{
    sr_stop();
    seq_rec = 1;
    eng_undo_begin(0);                           /* (the take is one undo, #333: every pattern it changes, from its first
                                                  * change; the one before stays while it changes nothing) */
    seq_undo_take = 0;
    if (seq_rec_join())                          /* (FM-1 LINK's leader counts in: its downbeat) */
        return;
    if (bars && eng_once_state() == 1 && !eng_transport_running())
        seq_cin_go(bars);
    else
        seq_rec_msg();
    seq_rec_sync();
    ui_dirty = 2;
}

/* REC let go on the SEQ page (panel.c; the owner, 2026-11-02: D-548, D-804, D-808): step record on, it ends; else
 * stopped, step record starts on the first step of the page shown (never where the cursor last was); running, REC
 * records as on every page. The page stays */
static void sr_rec_tap(void)
{
    if (sr_on)
        sr_stop();
    else if (seq_rec || eng_transport_running())
        seq_rec_press();
    else if (seq_module() < 0)
        ui_msg("NO STEPS MODULE", 1000);
    else
        sr_start(SR_HOME, -1);
}

/* REC + white on STEPS: start on this step. MODERN moves an existing cursor without ending the run's undo.
 * Only LEGACY ends a live take here; MODERN refuses the key in the panel's bindings. */
static void sr_rec_white(uint32_t n)
{
    int mod = seq_module(), w = seq_white(n), k = seq_pg * 16 + w;
    if (mod < 0 || w < 0 || k >= seq_len(mod))
        return;
    if (ctl_modern) {
        if (sr_on && !sr_keys)
            sr_move(mod, k - (int)sr_k);
        else if (!sr_on && !seq_rec)
            sr_start(k, (int)n);
        return;
    }
    if (seq_rec) {
        seq_rec_off();
        seq_msg_due = MSG_REC_OFF_STEP;
    }
    sr_stop();
    sr_start(k, (int)n);
}

/* MODERN, SEL held + white key n in step record: the cursor on step n of the 16 shown, nothing written; with a chord's
 * keys held, nothing (their notes are the cursor's step's). A key handler: state only */
static void sr_jump(uint32_t n)
{
    int mod = seq_module(), w = seq_wk(n), k = seq_pg * 16 + w;
    if (!sr_guard() || !sr_on || mod < 0 || w < 0 || k >= seq_len(mod) || sr_keys)
        return;
    sr_move(mod, k - (int)sr_k);
}

/* the bar's COUNT-IN and the beat k (0.. over `bars` bars of `beats`: with two bars the bar before it, 1.3) */
static void seq_cin_msg(uint32_t k, uint32_t bars, uint32_t beats)
{
    char m[24], *p = put(m, MSG_COUNT_IN " ");
    if (bars > 1u) {
        p = put_int(p, (int32_t)(k / beats) + 1);
        *p++ = '.';
    }
    put_int(p, (int32_t)(k % beats) + 1);
    ui_msg(m, 4000);                             /* (the next beat's message replaces it, or the end's) */
}
/* FM-1 LINK's leader counts in (clock_in.h, an adopted count-in: engine.h eng_count_in_left, D-1860): the bar counts it
 * as REC's, though nothing records here; REC pressed during it joins it (seq_rec_join) */
static void seq_lk_poll(void)
{
    uint32_t bars, bar = eng_bar_ticks(), beat = eng_beat_ticks(), into, k;
    int32_t left = eng_count_in_left(&bars);
    if (left < 0) {
        seq_cin_shown = 0xFF;
        return;
    }
    if (!bars || (uint32_t)left > bars * bar)
        return;                                  /* (before its first beat) */
    into = bars * bar - (uint32_t)left;
    k = into / beat;
    if (k == seq_cin_shown)
        return;
    seq_cin_shown = (uint8_t)k;
    seq_cin_msg(k, bars, bar / beat);
}
/* REC (recording off) while FM-1 LINK's leader counts in, the transport running or set to start on its downbeat
 * (D-1860): the armed tracks record from that downbeat, with no count-in of this FM-1's own; 1 when so */
static int seq_rec_join(void)
{
    uint32_t bars;
    int32_t left = eng_count_in_left(&bars), rel = eng_run_ticks();
    if (left <= 0 || !eng_transport_running())
        return 0;
    seq_cin = rel < 0 ? 3u : 2u;                 /* (the leader's count-in from a stop: this FM-1 starts on its downbeat) */
    seq_cin_bars = (uint8_t)bars;
    seq_cin_bar = (uint8_t)eng_bar_ticks();
    seq_cin_beat = (uint8_t)eng_beat_ticks();
    seq_cin_end = (uint32_t)rel + (uint32_t)left;
    seq_cin_shown = 0xFF;
    seq_cin_lit = 1;
    ui_msg(MSG_COUNT_IN, 4000);
    seq_rec_sync();
    ui_dirty = 2;
    return 1;
}
/* The count-in (#414), every pass while it runs (seq_take). REC with the transport stopped (seq_cin 3, #1893): the
 * transport waits through its bars (eng_count_start, or FM-1 LINK's leader's) and recording begins with its start, on the
 * pattern's first step. Joined to FM-1 LINK's leader's count-in with the transport running (2): its bars count from the
 * transport's start (eng_run_ticks) to seq_cin_end. A bar and its beats are the global time signature's (#1011,
 * eng_bar_ticks / eng_beat_ticks, as the click counts them), taken as it begins. Each beat the bar says COUNT-IN and the
 * beat (with two bars the bar before it: 1.3) and REC's LED is on for the beat's first half; the keys sound as ever and
 * nothing records. When it ends the tracks record and the bar names them */
static void seq_cin_poll(void)
{
    int32_t rel = eng_run_ticks(), left;
    uint32_t into, k, bar = seq_cin_bar, beat = seq_cin_beat, bars;
    if (seq_cin == 3u && rel < 0) {              /* (stopped: the engine's count-in, or the leader's) */
        if (eng_once_state() == 1)
            into = eng_once_ticks();
        else if ((left = eng_count_in_left(&bars)) >= 0 && (uint32_t)left <= seq_cin_bars * bar)
            into = seq_cin_bars * bar - (uint32_t)left;
        else
            return;                              /* (before its first beat, or its start to come) */
    } else {
        if (seq_cin == 3u) {                     /* the transport started: the take with it */
            seq_cin = 2;
            seq_cin_end = 0;
        }
        if (rel < 0)
            return;                              /* (the engine has not taken the start yet) */
        if ((uint32_t)rel >= seq_cin_end) {      /* it ends: the armed tracks record from this bar (SONG's take: its
                                                  * first entry, song_take_poll) */
            seq_cin = 0;
            seq_rec_sync();
            /* MODERN shows an armed take in the footer instead of replacing the last beat's message. */
            if (ctl_modern && msg_until && !memcmp(msg_text, MSG_COUNT_IN, sizeof MSG_COUNT_IN - 1u))
                msg_until = fm1_ms;
            if (seq_rec)
                seq_rec_msg();
            ui_rows();  /* (the footer: REC and the track) */
            return;
        }
        if (seq_cin_end - (uint32_t)rel > seq_cin_bars * bar) {   /* before the bar line it begins on */
            seq_cin_lit = 1;
            return;
        }
        into = seq_cin_bars * bar - (seq_cin_end - (uint32_t)rel);   /* ticks into the count */
    }
    seq_cin_lit = (uint8_t)(into % beat < beat / 2u);
    k = into / beat;                             /* the beat, 0.. over the bars */
    if (k == seq_cin_shown)
        return;
    seq_cin_shown = (uint8_t)k;
    seq_cin_msg(k, seq_cin_bars, bar / beat);
}

/* REC held + a black key (any page): that track armed, or disarmed if it was */
static __attribute__((noinline)) void seq_arm_key(uint32_t n)   /* (not inlined: its locals off panel_key's frame, #1452) */
{
    int b = seq_bk(n), mod;
    char m[32], name[TRACK_NAME_MAX + 8];
    if ((b = seq_key_track(b)) < 0)
        return;
    mod = eng_steps_module((uint32_t)b);
    eng_mset_t mask = eng_arm_mask_get(), chain = eng_arms((uint32_t)mod);
    if (mset_has(mask, (uint32_t)mod)) {
        mset_minus(&mask, &chain);
        /* Shared upstream processors still belong to the other armed devices. */
        for (uint32_t m = 0; m < (uint32_t)eng_nmodules(); m++)
            if (mset_has(mask, m)) {
                eng_mset_t a = eng_arms(m);
                mset_or(&mask, &a);
            }
    } else mset_or(&mask, &chain);
    seq_arm_set(mask);                           /* (sync the live take without changing focus or transport) */
    if (!ctl_modern) {
        seq_name((uint32_t)b, name);
        put_ab0(m, name, mset_has(eng_arm_mask_get(), (uint32_t)mod) ? MSG_ARMED : MSG_DISARMED);
        ui_msg(m, 1200);
    } else if (erase_key >= 0 && !seq_mod_armed(seq_module()))
        erase_key = -1;
}

/* SEQ held + REC on the SEQ page (#231, the owner, 2026-10-23): clear the selected track, as FACTORY RESET asks first.
 * The first press asks in the bar (CLEAR name? REC AGAIN, 3 s); REC again within them, SEQ still held and nothing else
 * pressed or turned meanwhile (seq_clear_cancel), removes all its notes: a drum grid's hits and a roll's notes, the cells
 * cleared in place, the editor told (one step in its undo). A key handler: state only, the bar is the loop's (D-228) */
#define SEQ_CLEAR_MS 3000u
static void hand_unlock(void);
static void song_del_press(void);
static void seq_clear_press(void)
{
    if (page == PAGE_SONG) {
        song_del_press();
        return;
    }
    int hand = ctl_modern && hand_on();          /* (a step in hand: clear its visible locks instead) */
    int mod = seq_module();
    char name[TRACK_NAME_MAX + 8];
    if (mod < 0 || pal_refuse())                 /* (a palette switch waits: no clear, asked or answered) */
        return;
    if (!ctl_modern)
        seq_name(seq_trk, name);
    if (seq_clear_at && seq_clear_trk == seq_trk && seq_clear_gen == pages_gen() && fm1_ms - (seq_clear_at & ~1u) < SEQ_CLEAR_MS) {
        static const uint32_t none[1];
        seq_clear_at = 0;
        if (ctl_modern && msg_until)             /* (MODERN: the question goes as it is answered, D-1976) */
            msg_until = fm1_ms;
        if (hand) {                              /* (the locks on the page shown; on its own four, all of them) */
            hand_unlock();
            return;
        }
        if (!sr_on && !seq_rec) {                /* (the clear is one undo, #333; in a run or a take: part of theirs) */
            eng_undo_begin(0);
            seq_undo_take = 0;
        }
        (void)eng_steps_set_notes((uint32_t)mod, none, 0);
        if (ctl_modern) {                        /* (MODERN: the pattern on screen whole, its P-locks too, D-1948) */
            uint32_t p = seq_lock_pat(mod);
            uint8_t l[7];
            while (eng_locks_list((uint32_t)mod, p, l, 7u) > 0   /* (the first one each time, till none) */
                   && !eng_lock_set((uint32_t)mod, p, l[0], l[1], l[2], 0, 0, 0))
                ;
            (void)m1_patch_locks();
            m1_locks_now((uint32_t)mod, p);
        }
        if (!sr_on && !seq_rec)
            eng_undo_end();
        seq_held = -1;
        seq_sync(mod);
        if (!ctl_modern) {
            put_ab0(seq_msg_buf, name, MSG_CLEARED);
            seq_msg_due = seq_msg_buf;
        } else if (page == PAGE_ENV)             /* (TRACKS shows no grid; on STEPS the empty grid says it) */
            seq_msg_due = MSG_CLEARED_M;
        seq_msg_ms = 1200;
        ui_rows();      /* (the cells that had notes) */
        return;
    }
    seq_clear_at = fm1_ms | 1u;
    seq_clear_gen = pages_gen();
    seq_clear_trk = seq_trk;
    if (ctl_modern)
        put0(clear_target(seq_msg_buf, mod, hand, seq_lpg), MSG_REC_AGAIN);
    else
        put_ab0(put(seq_msg_buf, MSG_CLEAR), name, MSG_REC_AGAIN);   /* (26 characters at most: a name has 8) */
    seq_msg_due = seq_msg_buf;
    seq_msg_ms = SEQ_CLEAR_MS;
}
/* anything else pressed or turned, or SEQ let go, while the clear asks: not cleared */
static uint32_t song_del_at;
static void copy_cancel(void);
static int seq_clear_cancel(void)                /* (1: a clear was asked, now not cleared) */
{
    uint32_t song = ctl_modern && song_del_at;
    copy_cancel();   /* (the SONG page's delete asks the same way; MODERN: its clear) */
    song_del_at = 0;
    if (!seq_clear_at && !song)
        return 0;
    seq_clear_at = 0;
    seq_msg_due = ctl_modern ? 0 : MSG_NOT_CLEARED;
    seq_msg_ms = 0;
    if (ctl_modern && msg_until)                 /* (MODERN: the question goes, and that is the answer, D-1976) */
        msg_until = fm1_ms;
    return 1;
}

static void song_history_sync(void);
/* SEQ held + GLO (#333, panel.c): one level of undo, and the same again its redo. It takes back the last live take,
 * step record run or clear (eng_undo_begin): the patterns they changed, notes and P-locks, as they were. A take or a run
 * still going ends first. The binary and the editor follow, as after any edit there (each pattern one undo step in the
 * editor; a pattern the take made goes again: PATTERN_OP_DROP). A key handler: state only (D-228) */
static void seq_undo_press(void)
{
    int st, has;
    uint32_t i, m, p;
    sr_stop();
    if (seq_rec)
        seq_rec_off();
    seq_undo_take = 0;
    st = eng_undo_state();
    seq_msg_ms = 1200;
    if (st == ENG_UNDO_NONE || st == ENG_UNDO_BIG) {
        seq_msg_due = st == ENG_UNDO_BIG ? MSG_UNDO_TOO_BIG : MSG_NOTHING_TO_UNDO;
        return;
    }
    if ((ctl_modern ? pl_undo_swap() : eng_undo_swap()) < 0) {
        seq_msg_due = MSG_NOTE_MEMORY_FULL;
        return;
    }
    seq_held = -1;
    if (ctl_modern)
        song_history_sync();
    if (eng_undo_entry(0, &m, &p) >= 0) {
        m1_patch_notes(m);                       /* (every track's patterns and notes into the binary) */
        (void)m1_patch_locks();
    }
    for (i = 0; (has = eng_undo_entry(i, &m, &p)) >= 0; i++)
        if (has) {
            m1_track_pattern_now(m, p);
            m1_locks_now(m, p);
            if (p)                               /* (its own length, rate and swing, as they were too) */
                m1_pattern_op_now(PATTERN_OP_SHAPE, p, m, pl_shape_word(m, p));
        } else
            m1_pattern_op_now(PATTERN_OP_DROP, p, m, 0);
    seq_msg_due = st == ENG_UNDO_REDO ? MSG_REDONE : eng_undo_state() != ENG_UNDO_REDO ? MSG_UNDONE_NO_REDO : ctl_modern ? MSG_UNDONE_M : MSG_UNDONE;
    ui_rows();          /* (the cells) */
}

/* the stored patterns' browser (seq_br_open, below): the cursor's entry (0: closed), the one drawn (0: none), the patch
 * it opened on (pages_gen's low byte) */
static uint16_t seq_br_at, seq_br_shown;
static uint8_t seq_br_gen;
static int seq_br_draw(int full);
/* the EMPTY hint's patch (#1202 G8, D-836): no pattern of any track has a note, and the store holds an entry to load */
static int seq_patch_empty(void)
{
    uint32_t p;
    for (p = 0; p < ENG_PATTERNS; p++)
        if (pl_has_notes(p))
            return 0;
    return pt_on && pl_step(0, 1) != 0u;
}
/* SEQ held + SAVE (#1177): the selected pattern of every track copied to the first empty number after it (round from
 * P02), which is then selected: a track playing the pattern copied takes the copy at once, its pass going on, so an edit
 * reaches the copy and never the original (#1919, D-1574); any other at the switch, as PRESET. A key handler: state only,
 * the bar is the loop's (D-228) */
static uint8_t song_row;                /* (SONG's selected row: below) */
/* Any other input or releasing SAVE cancels. A key's own press also cancels first, so keep the
 * pending destination for this input only. The source and scope must still match on confirmation. */
static void copy_cancel(void)
{
    g1s.copy_was = g1s.copy_ask;
    if (g1s.copy_ask) {                          /* (even before the loop has drawn the question) */
        seq_msg_due = 0;
        seq_msg_ms = 0;
        if (msg_until)
            msg_until = fm1_ms;
    }
    g1s.copy_ask = 0;
}
static void seq_copy_to(int to);
static void seq_copy_press(void) { seq_copy_to(-1); }
/* -1 is LEGACY's next free number. MODERN copies in place, without changing the pattern, song,
 * playing pass or selection. STEPS and TRACKS show the playing number, not a pending cue. */
static void seq_copy_to(int to)
{
    int p = to < 0 ? eng_pattern() : page == PAGE_SONG ? song_row : eng_pattern_playing((uint32_t)seq_module());
    uint32_t q = (uint32_t)to, k;
    char *m = seq_msg_buf;
    if (p < 0 || !eng_steps_count()) {
        seq_msg_due = MSG_NO_STEPS;
        return;
    }
    seq_msg_ms = 1500;
    if (to >= 0) {
        int track = page == PAGE_SEQ ? seq_trk : -1;
        int confirmed = g1s.copy_was == q + 1u && g1s.copy_from == p && g1s.copy_page == page
                     && g1s.copy_track == (uint8_t)track && g1s.copy_gen == eng_generation()
                     && fm1_ms - g1s.copy_t < SEQ_CLEAR_MS;
        const char *result;
        if (song_rec)
            result = MSG_COPY_TAKE_M;
        else if (p == to)
            result = MSG_COPY_SELF;
        else {
            int rc;
            if (!sr_on && !seq_rec)
                eng_undo_begin(0);
            rc = pl_copy_scope((uint32_t)p, q, track, confirmed);
            if (!sr_on && !seq_rec)
                eng_undo_end();
            if (rc == PL_ASK) {
                g1s.copy_ask = (uint8_t)(q + 1u);
                g1s.copy_from = (uint8_t)p;
                g1s.copy_page = (uint8_t)page;
                g1s.copy_track = (uint8_t)track;
                g1s.copy_gen = eng_generation();
                g1s.copy_t = fm1_ms;
                seq_msg_ms = SEQ_CLEAR_MS;
                result = MSG_COPY_ASK_M;
            } else if (rc)
                result = rc == PL_NO_UNDO ? MSG_COPY_UNDO_M : rc == PL_EMPTY ? MSG_COPY_EMPTY_M
                       : rc == PL_PLAYING ? MSG_COPY_PLAYING : MSG_COPY_FULL_M;
            else {
                if (!sr_on && !seq_rec)
                    seq_undo_take = 0;
                result = MSG_COPY_DONE_M;
                ui_rows();
            }
        }
        m = track < 0 ? put(m, MSG_COPY_ALL_M) : put_int(put(m, MSG_COPY_TRACK_M), track + 1);
        put0(put2(put(put2(put(m, " P"), p + 1), ">P"), to + 1), result);
        seq_msg_due = seq_msg_buf;
        return;
    }
    if (!pl_has_notes((uint32_t)p)) {
        put0(put2(put(m, "P"), p + 1), MSG_NOT_COPIED);
        seq_msg_due = m;
        return;
    }
    for (k = 1; k < ENG_PATTERNS; k++)
        if ((q = ((uint32_t)p + k) % ENG_PATTERNS) != 0u && pl_free(q))
            break;
    if (k == ENG_PATTERNS || q >= ENG_PATTERNS) {
        seq_msg_due = MSG_ALL_USED;
        return;
    }
    if (pl_copy((uint32_t)p, q, 1)) {
        seq_msg_due = MSG_FULL_NOT_COPIED;
        return;
    }
    seq_held = -1;
    eng_pattern_set_copy(q, (uint32_t)p);
    m1_pattern_op_now(PATTERN_OP_COPY, (uint32_t)p, q, 0);
    if ((k = pl_link(q)))
        m1_pat_link_now(q, k, pl_hash[q]);
    m1_pattern_now();
    put2(put_ab(put2(put(m, "P"), p + 1), MSG_COPIED_TO, "P"), (int32_t)q + 1);
    seq_msg_due = m;
    ui_rows();
}
/* SEQ held + OCT+ (D-838) / OCT- (D-841, halve), MODERN's EDIT held + K4 SIZE on the track in view alone: the selected
 * pattern of every track doubled (pl_double: twice as long,
 * its steps repeated in the new half) or halved (pl_halve: half as long, rounded down, its notes as they were). Running,
 * it goes on playing (doubled: the playhead in the first half; halved: as after LAST STEP). The bar says DOUBLED: 32 STEPS
 * or HALVED: 8 STEPS (the longest track), or why nothing changed. A key handler: state only, the bar is the loop's
 * (D-228) */
static void seq_resize_press(int halve)
{
    static const char *const why[2][4] = { { MSG_DOUBLE_STEPS, MSG_DOUBLE_NOTES, MSG_DOUBLE_LOCKS, MSG_DOUBLE_FULL },
                                           { MSG_HALVE_STEPS, MSG_HALVE_NOTES, MSG_HALVE_LOCKS, MSG_HALVE_FULL } };
    int p = eng_pattern(), rc;
    uint32_t most = 0, t0, t1;
    if (p < 0 || !eng_steps_count()) {
        seq_msg_due = MSG_NO_STEPS;
        return;
    }
    seq_msg_ms = 1500;
    t0 = ctl_modern ? seq_trk : 0u;              /* (MODERN: the track in view alone, D-838) */
    t1 = ctl_modern ? t0 + 1u : (uint32_t)eng_steps_count();
    rc = halve ? pl_halve((uint32_t)p, &most, t0, t1) : pl_double((uint32_t)p, &most, t0, t1);
    if (rc) {
        seq_msg_due = why[halve != 0][-rc - 1];
        if (rc == -1 && ctl_modern) {            /* (the track in view refused: PAD: 64 STEPS MAX, the reason's words
                                                  * before its colon) */
            const char *r = seq_msg_due;
            char *q = seq_msg_buf;
            seq_name(seq_trk, q);
            while (*q)
                q++;
            *q++ = ':';
            *q++ = ' ';
            while (*r != ':')
                *q++ = *r++;
            *q = 0;
            seq_msg_due = seq_msg_buf;
        }
        return;
    }
    seq_held = -1;
    m1_pattern_op_now(halve ? PATTERN_OP_HALVE : PATTERN_OP_DOUBLE, (uint32_t)p, ctl_modern ? (uint32_t)seq_module() : 0u, ctl_modern);
    if (!ctl_modern)                             /* (MODERN: the SIZE cell and the header's pages, D-1976) */
        seq_say(halve ? MSG_HALVED : MSG_DOUBLED, (int32_t)most, most == 1u ? MSG_STEP_AFTER : MSG_STEPS_AFTER);
    ui_dirty = 2;                                /* (the grid has more or fewer pages of steps now: seq_draw clamps) */
}
/* SEQ held + ALGO / SELECT (D-848), no step held, outside step record: the shown track's pattern (ALGO) or the selected
 * row's notes of it (SELECT: a drum row, the roll's pitch) shifted a step a click, right later, wrapping round its
 * length (pl_rotate); the whole pattern's P-locks go with it, a row's stay on their steps. The bar says SHIFT +1 (a row:
 * BD SHIFT -1), or why nothing changed */
static uint8_t seq_tool_undo;           /* MODERN: EDIT's SHIFT or ROW turned since EDIT went down (its next click joins that
                                         * undo: one undo for the gesture; seq_poll clears it once EDIT is up) */
/* Count successful clicks only. SHIFT and ROW share an undo, not a distance. */
static int16_t shift_total[2];
static uint8_t shift_mod, shift_pat, shift_pitch;
static void seq_shift_turn(int32_t clicks, int row)
{
    int mod = seq_module(), map = seq_map(), rc, note = -1, own = ctl_modern && !sr_on && !seq_rec;   /* (own: its undo; in a
                                                  * run or a take, part of theirs) */
    int32_t d = clampi(clicks, -16, 16);
    uint32_t p, len = 0;
    char m[40], *q = m, num[8];
    if (mod < 0 || !d) {
        if (mod < 0)
            ui_msg(MSG_NO_STEPS, 1000);
        return;
    }
    p = (uint32_t)eng_pattern_playing((uint32_t)mod);
    if (row) {
        note = (int)seq_grid_note(map, seq_row);
        if (map >= 0)
            seq_row_name(map, seq_row, m), q = str_end(m);
        else
            q = seq_note_name(m, (uint32_t)note);
        *q++ = ' ';
    }
    if (own) {
        eng_undo_begin(seq_tool_undo);
        seq_undo_take = 0;
    }
    rc = pl_rotate((uint32_t)mod, p, note, d, &len);
    if (own) {
        eng_undo_end();
        seq_tool_undo |= !rc;
    }
    if (rc) {
        ui_msg(rc == -2 ? MSG_SHIFT_NOTES : rc == -3 ? MSG_SHIFT_LOCKS : MSG_SHIFT_FULL, 1500);
        return;
    }
    m1_pattern_op_now(PATTERN_OP_ROTATE, p, (uint32_t)mod, ((uint32_t)d & 0xFFu) | (uint32_t)(note + 1) << 8);
    if (ctl_modern) {
        if (shift_mod != mod || shift_pat != p) {
            shift_mod = (uint8_t)mod;
            shift_pat = (uint8_t)p;
            shift_total[0] = shift_total[1] = 0;
        }
        if (row && shift_pitch != note) {
            shift_pitch = (uint8_t)note;
            shift_total[1] = 0;
        }
        d = shift_total[row] += d;
    }
    fmt_int(num, d);
    q = put(q, MSG_SHIFT);
    if (d > 0)
        *q++ = '+';
    put0(q, num);
    ui_msg(m, 1000);
    ui_rows();
}

/* K1..K4 on the SEQ page with no step held, outside step record (D-1462): LEN, RATE, SWING and GATE, the rows of the shown
 * track's device page in that order (D-218). K1..K3 set the pattern playing's (#1898): a pattern 2..64 the track has, its
 * own length (a click a step, fast five), rate (a click a rate) and swing level (a click a level, ENG_RT), the bar adding
 * whose (LEN 24 (P03 OWN)); pattern 1, or one the track has not got (it plays its pattern 1), the track's row, as that
 * page turns it, the track's other patterns on the old value keeping it as their own (pl_pin, as a double of pattern 1:
 * D-838). GATE is the track's. A row a macro range sets (the 909 Kit's SHUFFLE and SCALE, D-1061) turns its source's row
 * instead. The bar names it: SWING 62% */
/* K1..K3 on STEPS (LEN, RATE, SWING): what the knob turns, one answer for the turn (seq_track_knob) and the knob row's cell
 * (held_ui.c hv_make), so the cell never shows a row the knob does not turn: TK_OWN the pattern playing's own value (2..64,
 * the track has it; not with track, MODERN's ENV held); TK_SRC the first page row (*pg, row *r) of the module whose macro
 * range sets the track's row (D-944, D-1462: the 909 Kit's SCALE and SHUFFLE, the 808 Kit's PRE-SCALE); TK_SETBY such a
 * module with no page row; else TK_ROW, the track's own row */
#define TK_ROW 0
#define TK_OWN 1
#define TK_SRC 2
#define TK_SETBY 3
static const uint8_t TK_PAR[4] = { STEPS_P_LEN, STEPS_P_RATE, STEPS_P_SWING, STEPS_P_GATE };
static __attribute__((noinline)) int tk_target(uint32_t m, uint32_t k, int track, const ppage_t **pg, uint32_t *r)
{
    int p = eng_pattern_playing(m), src;
    uint32_t d, i;
    *pg = 0;
    if (k > 2u)
        return TK_ROW;
    if (!track && p > 0 && eng_pattern_has(m, (uint32_t)p))
        return TK_OWN;
    if ((src = eng_set_by(m, TK_PAR[k])) < 0)
        return TK_ROW;
    pages_ensure();
    for (d = 0; d < pg_npage && !*pg; d++)
        for (i = 0; i < pg_page[d].nrows && !*pg; i++)
            if (pg_page[d].mod[i] == (uint32_t)src && !(pg_page[d].par[i] & POLY_ROW))
                *pg = &pg_page[d], *r = i;
    return *pg ? TK_SRC : TK_SETBY;
}
/* an edit of the pattern the track plays but has not got, picked from another one it has (D-1990): the pattern made from
 * that first (eng_locks_pattern: its notes, length, rate, swing and locks), into the patch and the editor; a pattern
 * playing its pattern 1 stays as before (its values are the track's) */
static void seq_make_picked(uint32_t m)
{
    int p = eng_pattern_playing(m);
    if (p > 0 && !eng_pattern_has(m, (uint32_t)p) && eng_pattern_slice(m) > 0 && eng_locks_pattern(m) >= 0)
        seq_sync((int)m);
}
static void seq_track_knob(uint32_t k, int32_t clicks, int fast, int fine, int track)   /* (track, MODERN's ENV held: the track's
                                                 * own values, whatever the pattern playing) */
{
    static const uint8_t HI[3] = { TRACK_STEPS, 8, 14 };
    static const char *const NAME[4] = { "LEN", "RATE", "SWING", "GATE" };
    const ppage_t *pg = 0;
    int mod = seq_module(), p, tk;
    uint32_t m, j, r = 0, own;
    uint64_t pin = 0;
    int32_t v;
    char msg[40], t[16], num[16], unit[8], *q;
    if (mod < 0 || k > 3u || !clicks)
        return;
    m = (uint32_t)mod;
    j = TK_PAR[k];
    if (!track && k < 3u)
        seq_make_picked(m);
    p = eng_pattern_playing(m);
    own = (tk = tk_target(m, k, track, &pg, &r)) == TK_OWN;
    put0(t, NAME[k]);
    if (own) {                                   /* (the pattern's own: the bar says whose) */
        uint32_t b = (uint32_t)eng_pattern_rt(m, (uint32_t)p);
        v = clampi((int32_t)(k == 0u ? pl_len(m, (uint32_t)p) : k == 1u ? pl_rate(m, (uint32_t)p) : pl_swing(m, (uint32_t)p))
                   + (k ? (clicks > 0 ? 1 : -1) : clicks * (fast ? 5 : 1)), k == 0u, HI[k]);
        (void)eng_pattern_shape(m, (uint32_t)p, k ? (uint32_t)eng_pattern_len(m, (uint32_t)p) : (uint32_t)v,
                                k == 1u ? (b & 0xF0u) | (uint32_t)v : k == 2u ? (b & 15u) | (uint32_t)v << 4 : b);
        pin = (uint64_t)1u << p;
        v = (int32_t)(k == 2u ? ENG_SWING_PCT((uint32_t)v) : (uint32_t)v) << 16;
    } else {
        if (tk == TK_SETBY) {                    /* (a macro range sets it, its source on no page: SET BY and its name) */
            (void)row_set_by(m, j);
            return;
        }
        if (tk == TK_SRC) {                      /* (a macro range sets it: the first page row of its source) */
            m = pg->mod[r];
            j = pg->par[r];
            caps(t, pg->lab[r], pg->llen[r], 12u);
        } else
            pg = row_find(m, j, &r);
        if (param_turn(k, m, j, clicks, fast, fine, &v, pg ? row_more(pg, r) : 0) < 0)
            return;
        if (k < 3u && m == (uint32_t)mod && v != eng_get_param(m, j))   /* (pattern 1's: the others keep theirs) */
            pin = pl_pin(m, k ? 0u : pl_len(m, 0), k == 1u ? pl_rate(m, 0) : 15u, k == 2u ? pl_swing(m, 0) : 15u);
        eng_knob_param(k, m, j, v);              /* (over 20 ms, #405) */
        m1_patch_param(m, j, v);
        if (pg)
            more_set(row_more(pg, r), v);        /* (the parameters the row also sets, #357) */
        m1_param_now(m, j, v);                   /* (the editor follows: Live) */
    }
    if (pin)
        pl_shapes_now(m, pin);
    if (!pg || !row_name(pg, r, v, num)) {
        value_parts(&DEFS[eng_type(m)], j, v, num, unit);
        if (unit[0] && unit[0] != '%')
            append(num, " ");
        append(num, unit);
    }
    q = put_ab(put(msg, t), " ", num);
    if (own)
        q = put(put2(put(q, MSG_OWN_LEN), p + 1), MSG_OWN_END);
    *q = 0;
    if (!ctl_modern || (page == PAGE_SEQ && lcd_ovl == OVL_HELD && (k + 1u) * 60u > lcd_ovl_kx))   /* (MODERN: STEPS' caps,
                                                 * TRACKS' bars, D-1946, D-1976; a cap a held layer's key side covers: the
                                                 * header says it, the owner 2026-12-20) */
        ui_msg(msg, 1000);
    ui_dirty = m == (uint32_t)mod && k == 0u && !ctl_modern ? 2 : ui_dirty ? ui_dirty : 1;   /* (LEN: more or fewer pages of
                                                 * steps; MODERN: seq_draw clamps the page, only the grid's cells that
                                                 * changed, the header's stack and K1's cell are drawn again, D-1946) */
}
/* SEQ held + K3 on the SEQ page with no step held, outside step record (#1930): the SWING NOTE of the pattern playing, a
 * click right 8THS, left 16THS. Beside SWING (K3), as K3 sets it: a pattern 2..64 the track has, its own (a pattern
 * without its own swing first gets the track's as its own); pattern 1, or one the track has not got, the track's, the
 * track's other patterns on the track's swing keeping the old one as their own (pl_pin). A macro range that sets the
 * track's swing (the 909 Kit's SHUFFLE, D-1061) leaves pattern 1 at 16THS: the bar says SET BY. The bar names it:
 * SWING NOTE 8THS (P03 OWN) */
static void seq_swing_note_on(int mod, int32_t clicks, int track)   /* (track, MODERN's ENV + SEQ + K3 and DEFAULTS 2/2: the
                                                 * track's own, pattern 1's, whatever the pattern playing) */
{
    int p;
    uint32_t m, on = clicks > 0, own, b;
    uint64_t pin = 0;
    char msg[40], *q;
    if (mod < 0 || !clicks)
        return;
    m = (uint32_t)mod;
    if (!track)
        seq_make_picked(m);
    p = eng_pattern_playing(m);
    own = !track && p > 0 && eng_pattern_has(m, (uint32_t)p);
    if (!own && row_set_by(m, STEPS_P_SWING))
        return;
    if (own) {
        b = (uint32_t)eng_pattern_rt(m, (uint32_t)p);
        if (b >> 4 == 15u)
            (void)eng_pattern_shape(m, (uint32_t)p, (uint32_t)eng_pattern_len(m, (uint32_t)p), (b & 15u) | pl_swing(m, 0) << 4);
        (void)eng_swing8_set(m, (uint32_t)p, on);
        pin = (uint64_t)1u << p;
    } else if ((uint32_t)eng_swing8(m, 0) != on) {
        pin = pl_pin(m, 0, 15u, pl_swing(m, 0));
        (void)eng_swing8_set(m, 0, on);
    }
    pl_shapes_now(m, pin);                       /* (the binary, and the editor) */
    if (!own)
        m1_pattern_op_now(PATTERN_OP_SHAPE, 0, m, on << 16);
    q = put(put(msg, MSG_SWING_NOTE), on ? MSG_8THS : MSG_16THS);
    if (own)
        q = put(put2(put(q, MSG_OWN_LEN), p + 1), MSG_OWN_END);
    *q = 0;
    if (!ctl_modern)                             /* (MODERN: EDIT's SWING cap, TRACKS' SWING NOTE bar, D-1945, D-1976) */
        ui_msg(msg, 1000);
    ui_rows();
}
static void seq_swing_note(int32_t clicks) { seq_swing_note_on(seq_module(), clicks, 0); }
/* SEQ held + HOME (#1178): every pattern and song cleared, asked first as the track's clear asks (D-534): HOME again
 * within 3 s, SEQ still held and nothing else pressed or turned meanwhile (seq_all_cancel) */
static uint32_t seq_all_at;             /* fm1_ms | 1 of the press that asked, 0 none */
static uint32_t seq_all_gen;            /* ... the patch then */
static void seq_clear_all(int confirmed)
{
    if (pal_refuse())                            /* (a palette switch waits: no clear, asked or answered) */
        return;
    if (!eng_steps_count()) {
        seq_msg_due = MSG_NO_STEPS;
        return;
    }
    if (confirmed || (seq_all_at && seq_all_gen == pages_gen() && fm1_ms - (seq_all_at & ~1u) < SEQ_CLEAR_MS)) {
        seq_all_at = 0;
        sr_stop();                               /* (the pattern it wrote is gone) */
        seq_held = -1;
        pl_clear_all();
        m1_pattern_op_now(PATTERN_OP_CLEAR_ALL, 0, 0, 0);
        m1_pattern_now();
        seq_msg_due = MSG_ALL_CLEARED;
        seq_msg_ms = 1200;
        ui_rows();
        return;
    }
    if (pl_all_empty()) {
        seq_msg_due = MSG_NOTHING_TO_CLEAR;
        seq_msg_ms = 0;
        return;
    }
    seq_all_at = fm1_ms | 1u;
    seq_all_gen = pages_gen();
    seq_msg_due = MSG_CLEAR_ALL;
    seq_msg_ms = SEQ_CLEAR_MS;
}
static void seq_clear_all_press(void) { seq_clear_all(0); }
#ifdef MT_CONTROLS
static void mt_clear(void) { seq_clear_all(1); }
#endif
/* anything but HOME pressed, anything turned, or SEQ let go, while clear all asks: not cleared */
static void seq_all_cancel(void)
{
    if (!seq_all_at)
        return;
    seq_all_at = 0;
    seq_msg_due = MSG_NOT_CLEARED;
    seq_msg_ms = 0;
}

/* the page is left: the roll's keyboard forgets its keys (REC goes on: it is global, #395); step record ends; the stored
 * patterns' browser closes */
static void seq_leave(void)
{
    ent_keys = 0;
    sr_stop();
    hand_drop();                                 /* (a step in hand stays on its page alone) */
    if (ctl_modern && seq_held >= 0 && !sr_on) { /* MODERN: a white key's step too, its key still down (its release then
                                                  * switches nothing elsewhere) */
        vp_release();
        seq_held = -1;
        seq_lpg = 0;
    }
    seq_br_at = seq_br_shown = 0;
    if (seq_page_armed && page != PAGE_SONG && !ctl_modern) {   /* (MODERN: the footer says ARM, D-1976) */   /* the page armed its track (#582): on the way out the bar says it stays so,
                                                  * the footer's ARM name has a reason (not on the way to the SONG page,
                                                  * the SEQ page's own: said when that is left for another) */
        static char m[32];
        char name[TRACK_NAME_MAX + 8];
        uint32_t t = seq_page_armed - 1u;
        seq_page_armed = 0;
        if ((int)t < eng_steps_count() && seq_mod_armed(eng_steps_module(t))) {
            seq_name(t, name);
            put_ab0(m, name, MSG_STAYS_ARMED);
            seq_msg_due = m;
            seq_msg_ms = 1500;
        }
    }
}

/* a key while the keys are the armed track's keyboard (the panel plays it, the engine records it): its LED */
static void seq_kbd_key(uint32_t n, int down)
{
    if (down)
        ent_keys |= 1u << n;
    else
        ent_keys &= ~(1u << n);
}

/* the device pages' info line: ARM / REC and the armed track's name (the colour: recording or not); 0 when none is armed */
static int seq_arm_label(char *out, int *rec)
{
    int t = seq_armed_trk(), k, more = 0;
    char name[TRACK_NAME_MAX + 8], *q;
    if (t < 0 && ctl_modern && mset_any(eng_arm_mask_get())) {   /* (MODERN: a device armed with no track, ARM DRUM MAP:
                                                  * the footer says it, no message does, D-1976) */
        uint32_t d;
        for (d = 0; d < pg_ndev && !env_armed(d); d++)
            ;
        if (d == pg_ndev)
            return 0;
        *rec = 0;
        caps(put(out, ARM_ON), pg_dev[d].name, pg_dev[d].nlen, 16);   /* (the arm mark for ARM, D-1979) */
        return 1;
    }
    if (t < 0)
        return 0;
    for (k = 0; k < eng_steps_count(); k++)      /* (#582: the other armed tracks counted, "ARM DRUMS +1") */
        more += k != t && seq_mod_armed(eng_steps_module((uint32_t)k));
    seq_name((uint32_t)t, name);
    *rec = seq_rec != 0;                         /* (REC on: the armed tracks record, #395; COUNT-IN until then, #414) */
    q = put_ab(out, seq_cin ? MSG_COUNT_IN " " : *rec ? MSG_FOOT_REC : ctl_modern ? ARM_ON : MSG_FOOT_ARM, name);
    if (more) {
        q = put(q, " +");
        q[0] = (char)('0' + (more > 9 ? 9 : more));
        q[1] = 0;
    } else
        q[0] = 0;
    return 1;
}

static void seq_lrec_poll(void);                /* (live P-lock recording, below) */
/* SEQ held + LFO while REC records (#1900, D-1564), every pass: the notes that start on each recording track's step
 * playing go, with their condition and timing words, so the notes the playhead passes go, notes played meanwhile too; 1
 * when some went (not inlined: its scratch off the main loop's frame) */
static __attribute__((noinline)) uint32_t seq_erase_notes(void)
{
    const uint32_t *ws;
    uint32_t w[TRACK_NOTES_MAX], done = 0;
    int t, n = eng_steps_count(), mod, pos, i, nn, m;
    for (t = 0; t < n; t++)
        if (seq_mod_armed(mod = eng_steps_module((uint32_t)t)) && (pos = eng_steps_pos((uint32_t)mod)) >= 0) {
            nn = eng_steps_notes((uint32_t)mod, &ws);
            for (i = m = 0; i < nn; i++)
                if ((int)(ws[i] & 63u) != pos)
                    w[m++] = ws[i];
            if (m < nn) {
                (void)eng_steps_put_notes((uint32_t)mod, w, (uint32_t)m);
                seq_sync(mod);
                done = 1;
            }
        }
    return done;
}
/* the main loop, every pass (seq_poll): the notes the engine recorded laid over their tracks, and those erased; the
 * transport stopped (PLAY, the editor, MIDI Stop) ends recording (and a count-in), the count-in goes on, else the armed
 * tracks record (seq_rec_sync: another patch, an arm); REC's LED off the page */
static void seq_take(void)
{
    uint32_t m, w, done = 0, join = 0;
    int32_t micro;
    int last = -1;
    while (eng_steps_took(&m, &w, &micro)) {     /* (with the micro timing QUANTIZE kept: D-843) */
        if (pal_refuse())                        /* (a palette switch waits: the note played, nothing recorded) */
            continue;
        if (!seq_rec && seq_undo_take && !join++)
            eng_undo_begin(1);                   /* (a key let go after REC: its note joins the take's undo, #333) */
        eng_steps_overdub_at(m, w, micro);
        if ((int)m != last && last >= 0)
            seq_sync(last);
        last = (int)m;
        done = 1;
    }
    if (join) {
        eng_undo_end();
        if (sr_on)
            eng_undo_begin(0);                   /* (step record's run, its own undo from its first write) */
    }
    if (last >= 0)
        seq_sync(last);
    if (seq_erase && seq_rec && !seq_cin && !pal_refuse())
        done |= seq_erase_notes();
    if (done && page == PAGE_SEQ)
        ui_rows();
    if (sr_on == 2u && eng_transport_running())  /* REC follows the transport (D-801): a start by any means (MIDI Start or
                                                  * Continue from USB, TRS or Bluetooth, FM-1 LINK, play once's downbeat)
                                                  * makes step record a live take at once, with no count-in: the
                                                  * transport runs (D-803; FM-1 LINK's leader's count-in it joins) */
        seq_rec_go(0u);
    if (seq_rec && !eng_transport_running() && eng_once_state() != 1)   /* (not in REC's count-in from a stop, #1893) */
        seq_rec_off();
    if (seq_cin)
        seq_cin_poll();
    else
        seq_lk_poll();
    seq_rec_sync();
    seq_lrec_poll();                             /* (live P-lock recording's sweeps: after REC's state is settled) */
    if (page != PAGE_SEQ)
        fm1_led_key(BTN_REC, seq_rec_lit());
}

/* ---- the LCD */

/* the roll's lowest pitch as the bar shows it (the roll opened first: the bar may come before the grid), 0xFF a drum grid */
static uint8_t seq_bar_lo(void)
{
    int mod = seq_module();
    if (mod < 0 || seq_map() >= 0)
        return 0xFFu;
    seq_roll_aim(mod);
    return seq_roll_lo;
}

/* the top bar on the SEQ page: the track's name, REC / ARM, the roll's pitches (the grid's TRACK line counts the tracks,
 * the rows show the row) */
static void seq_bar(void)
{
    char b[56], name[TRACK_NAME_MAX + 8], *p = b;
    if (!eng_steps_count()) {                    /* (MODERN: its header all the same, each section's one unlit dash, D-1954;
                                                  * the page says why) */
        if (ctl_modern)
            head_draw(1);
        else
            bar_text(MSG_NO_STEPS, C_ACC);
        return;
    }
    seq_name(seq_trk, name);
    if (sr_on) {                                 /* step record (#532): STEP n/16 first, the cursor's step of the pattern's
                                                  * length (#582: it wraps from 16/16 to 1/16) */
        int mod = seq_module();
        p = put(put_int(put(p, MSG_BAR_STEP), (int32_t)sr_k + 1), "/");
        p = put(put_int(p, mod >= 0 ? seq_len(mod) : 16), "  ");
    }
    p = put(p, name);
    if (seq_mod_armed(seq_module()))             /* the track shown is armed (#179): REC records it (#395) */
        p = put(p, seq_rec ? MSG_BAR_REC : MSG_BAR_ARM);
    if (seq_bar_lo() != 0xFFu)                   /* the roll: the pitches shown, C3-G3 (D-809) */
        p = seq_note_name(put(seq_note_name(put(p, " "), seq_roll_lo), "-"), seq_roll_lo + 7u);
    p = seq_pat_text(p);                         /* (after REC / ARM: name REC C3-G3 P03>P04) */
    seq_shown_pat = seq_pat_state();
    seq_shown_mark = seq_bar_mark();
    seq_shown_sr = (uint8_t)(sr_on ? sr_k + 1u : 0u);
    seq_shown_lo = seq_bar_lo();
    seq_shown_ed = (uint8_t)(m1_edited != 0);
    if (ctl_modern) {                            /* MODERN: the device page's header (seq_head); from seq_poll only the
                                                  * sections that changed (a pattern taken: PATTERN 4: 1-16) */
        head_draw(!seq_bar_part);
        return;
    }
    *p = 0;
    bar_dot = seq_shown_ed;                      /* (the patch has changes that are not saved: the edited dot at the bar's
                                                  * left, #1931) */
    bar_text(b, seq_rec ? C_RED : C_ACC);
}

/* ---- P-locks on the FM-1 (#524, the owner's design of 2026-11-01, #519 Q2 and Q11; #1213, the owner's rulings of
 * 2026-11-25): a step held, ALGO pages through the pages of the devices the track drives (its first stop is the step's
 * note on the grid, as before). A device page's stop shows that page as it looks on its own, its rows at the held step's
 * values (seq_lock_follow: the lock view), and K1..K4 lock its rows on the held step, from the lock's value or the row's
 * normal one. Turning a row back to its normal value (or past it) removes the lock. Letting the step go returns to the
 * grid as it was. The locks go into the pattern the track plays (one it has not got is made from pattern 1 first, as an
 * edit of its notes makes it), the running patch (SAVE keeps them) and the editor (LOCKS_NOW). A step with locks has a
 * corner mark on its cells */

/* the pages of the devices the track shown drives (pages_ui.c pg_dev[].track), as pg_page indices into out: their count */
static uint32_t seq_lock_pages(uint16_t *out, uint32_t max)
{
    int mod = seq_module();
    uint32_t d, e, g, n = 0;
    if (mod < 0)
        return 0;
    pages_ensure();
    e = pages_track_device(mod);
    if (e == pg_ndev)
        return 0;
    for (d = 0; d < pg_ndev; d++)
        if (pg_dev[d].track == e)
            for (g = 0; g < pg_dev[d].npg && n < max; g++)
                out[n++] = (uint16_t)(pg_dev[d].pg0 + g);
    return n;
}
/* the page ALGO's stop shows (seq_lpg), 0 the note's stop or none */
static const ppage_t *seq_lock_page(void)
{
    uint16_t l[PG_PAGES];
    uint32_t n = seq_lpg ? seq_lock_pages(l, PG_PAGES) : 0;
    return seq_lpg && seq_lpg <= n ? &pg_page[l[seq_lpg - 1u]] : 0;
}
/* the pattern whose locks the grid shows: the one the track plays, or, when it has not got that one, its pattern 1 or the
 * one it was picked from (D-1990) */
static uint32_t seq_lock_pat(int mod)
{
    int p = eng_pattern_slice((uint32_t)mod);
    return p > 0 ? (uint32_t)p : 0u;
}
/* the lock view (ui.c seq_lv) as the held step and ALGO's stop now ask, before each draw (panel.c panel_draw_now): on a
 * device page's stop that page is put in focus (the focus before it kept) and drawn whole; ALGO to another page moves
 * it as ALGO moves a device page; the step let go (or the stop back on the note, the page left) gives the focus back and
 * the grid drawn whole, at the steps and row it showed (#1213 P3). MODERN keeps the grid: the stop's rows are in the
 * held step's bar (held_ui.c), and step record's cursor is the held step */
static void seq_lock_follow(void)
{
    int hold = seq_held >= 0;
    const ppage_t *pg = page == PAGE_SEQ && hold && !sr_on && !ctl_modern ? seq_lock_page() : 0;
    uint32_t d, g;
    if (!hold)
        seq_lpg = 0;
    if (!pg) {
        if (seq_lv) {
            seq_lv = 0;
            (void)pages_focus(seq_lv_dev, seq_lv_pg);
            ui_full = 1;
        }
        return;
    }
    for (d = 0; d + 1u < pg_ndev && (uint32_t)(pg - pg_page) >= (uint32_t)pg_dev[d].pg0 + pg_dev[d].npg; d++)
        ;
    g = (uint32_t)(pg - pg_page) - pg_dev[d].pg0;
    if (!seq_lv) {
        seq_lv_dev = pg_cur_dev;
        seq_lv_pg = pg_cur_page;
        seq_lv = 1;
        (void)pages_focus(d, g);
        ui_full = 1;
    } else if (pages_focus(d, g)) {
        pages_moved();
        ui_rows();
    }
}
/* another patch became current (panel.c panel_patch_follow, #1339): a step held through the load is let go of there, its
 * key's release switching nothing; the lock view closes on the new patch's home page (seq_lock_follow) */
static void seq_hold_drop(void)
{
    vp_release();
    if (seq_held < 0)
        return;
    seq_held = -1;
    seq_held_tap = 0;
    seq_lv_dev = pages_home();
    seq_lv_pg = 0;
    ui_rows();          /* (the hint line: no step held, #450) */
}
/* row (m, j) of the lock view's page (pages_ui.c row_show): 1 and *v its value when the held step locks it */
static int seq_lock_value(uint32_t m, uint32_t j, int32_t *v)
{
    int mod = seq_module();
    if (!seq_lv || seq_held < 0 || mod < 0)
        return 0;
    return eng_lock_get((uint32_t)mod, seq_lock_pat(mod), (uint32_t)seq_held, m, j, v);
}
/* the held step used (its release switches nothing) and an FX press's switch undone once (a knob turned on it: the step
 * should keep what it had; as seq_grid_held, without putting a note there: a lock needs none) */
static void seq_held_undo(int mod)
{
    seq_held_tap = 0;
    if (seq_held_turned)
        return;
    vp_begin();
    seq_held_turned = 1;
    (void)eng_steps_set_notes((uint32_t)mod, seq_held_notes, seq_held_n);
    seq_sync(mod);
}
/* the lock stops as the device view's two axes (MODERN, D-1932): the step's own four first (STEP, on a drum grid and the
 * piano roll alike, D-1933), then each device the track drives, with its pages. For stop
 * s: its device's place *g among them, its first stop *at and its count of pages *n, its pg_dev index *dev (-1: STEP);
 * *first: device want's first stop. Returns the devices' count, STEP counted */
static uint32_t lock_axes(uint32_t s, uint32_t want, uint32_t *g, uint32_t *at, uint32_t *n, int *dev, uint32_t *first)
{
    int mod = seq_module();
    uint32_t d, e, k = 1, c = 1;
    *g = 0;
    *at = 0;
    *n = 1;
    *dev = -1;
    *first = 0;
    if (mod < 0)
        return 1;
    pages_ensure();
    e = pages_track_device(mod);
    for (d = 0; e < pg_ndev && d < pg_ndev && k < PG_PAGES; d++)
        if (pg_dev[d].track == e && pg_dev[d].npg) {
            if (s >= k && s < k + pg_dev[d].npg) {
                *g = c;
                *at = k;
                *n = pg_dev[d].npg;
                *dev = (int)d;
            }
            if (c == want)
                *first = k;
            k += pg_dev[d].npg;
            c++;
        }
    return c;
}
/* the held step's (or the step in hand's) lock stop as two axes, for the page's header (seq_head, D-1947): its device *dg of
 * *dn (0: STEP, the step's own four), the page *pi of that device's *pn (from 0); its pg_dev index, -1 STEP */
static int seq_lock_where(uint32_t *dg, uint32_t *dn, uint32_t *pi, uint32_t *pn)
{
    uint32_t at, f;
    int dev;
    *dn = lock_axes(seq_lpg, 0, dg, &at, pn, &dev, &f);
    *pi = seq_lpg - at;
    return dev;
}
/* MODERN: SELECT (dev) or ALGO with a step held or in hand, d clicks: the device d on (on its first page) or that device's
 * page d on, as on a device page; both stay at the ends. CLASSIC: ALGO, the next / previous stop of one list (0
 * the note, then the devices' pages) */
static void knob_say(const char *m);           /* (panel.c: a knob that turns nothing says why) */
static __attribute__((noinline)) void seq_lock_step(int32_t d, int dev)   /* (not inlined: its locals off panel_encoders'
                                                 * frame, #1452) */
{
    uint16_t l[PG_PAGES];
    int mod = seq_module(), di;
    uint32_t n = seq_lock_pages(l, PG_PAGES), g, at, cnt, first, ng;
    int32_t s = clampi((int32_t)seq_lpg + (d > 0 ? 1 : -1), 0, (int32_t)n);
    char m[32];
    if (mod < 0 || seq_held < 0)
        return;
    seq_held_undo(mod);
    if (!n) {
        ui_msg("NO DEVICE TO LOCK", 1200);
        return;
    }
    if (ctl_modern) {
        ng = lock_axes(seq_lpg, 0, &g, &at, &cnt, &di, &first);
        if (dev) {
            uint32_t was = g;
            g = (uint32_t)clampi((int32_t)g + d, 0, (int32_t)ng - 1);
            if (g == was)                        /* (at the end, or one device: its page stays) */
                return;
            (void)lock_axes(seq_lpg, g, &g, &at, &cnt, &di, &first);
            s = (int32_t)first;
        } else
            s = clampi((int32_t)seq_lpg + d, (int32_t)at, (int32_t)(at + cnt) - 1);
        if (s == (int32_t)seq_lpg) {
            if (!dev && di < 0)                  /* (ALGO on the step's own four, a stop of one page: SELECT reaches the
                                                  * devices' lock pages, D-2004, D-2020) */
                knob_say(MSG_LOCK_PAGES_M);
            return;
        }
    }
    seq_lpg = (uint8_t)s;
    if (!s)
        put(m, "STEP NOTE")[0] = 0;
    else {
        const ppage_t *pg = &pg_page[l[s - 1u]];
        char t[16];
        caps(t, pg->name, pg->nlen, 12u);
        put(put(m, "LOCK "), t)[0] = 0;
        if (pg->parts > 1u) {
            char num[8], *q = m + str_len(m);
            *q++ = ' ';
            fmt_int(num, pg->part + 1);
            q = put(q, num);
            *q++ = '/';
            fmt_int(num, pg->parts);
            put(q, num)[0] = 0;
        }
    }
    if (!hs_want())                              /* (MODERN: the page's header names the page, D-1947) */
        ui_msg(m, 1200);
    ui_rows();
}
/* ---- a step in hand (MODERN, D-1930): SEL held + white key n on STEPS (a drum grid or the piano roll) takes step n of the
 * 16 shown (OCT under SEL: the next 16) in hand. It stays held with no key down: its bar over the grid (held_ui.c), K1..K4
 * at once, SELECT and ALGO its lock stops, the step's own four first (on the piano roll its whole column framed, a key
 * adding its pitch to the step or deleting it, the owner 2026-12-19). HOME lets it go; so do step record, another step's key, track, pattern or page */
static int hand_on(void) { return seq_held_key == HAND_KEY && seq_held >= 0 && !sr_on && page == PAGE_SEQ; }
static void hand_take(uint32_t n)
{
    int mod = seq_module(), k = seq_pg * 16 + seq_wk(n);
    if (mod < 0 || sr_on || seq_white(n) < 0 || k >= seq_len(mod))
        return;
    if (seq_held >= 0 && !hand_on())             /* (a white key held: its step stays its own) */
        return;
    if (hand_on() && seq_held == k)
        return;
    vp_release();
    seq_held = (int8_t)k;
    seq_held_key = HAND_KEY;
    seq_held_tap = 0;
    seq_held_turned = 1;                         /* (no FX press to undo) */
    seq_hold_ms = fm1_ms;
    seq_lpg = 0;                                 /* (no top-bar toast: the frame and its bar show it, D-1945) */
    sr_k = (uint8_t)k;                           /* (the cursor on it: one current step, the owner 2026-12-20, D-2024) */
    ui_rows();
}
static void hand_drop(void)
{
    if (song_hand >= 0) {                        /* (SONG's entry in hand: HOME, another page) */
        song_hand = -1;
        ui_rows();
    }
    if (seq_held_key != HAND_KEY)
        return;
    seq_held_key = 0;
    if (seq_held >= 0 && !sr_on) {
        vp_release();
        seq_held = -1;
        seq_lpg = 0;
        ui_rows();
    }
}
/* An explicit erase (unlike turning a manual lock back to normal) clears both layers and cuts a curve crossing the step. */
static int seq_unlock(uint32_t mod, uint32_t p, uint32_t pos, uint32_t m, uint32_t j)
{
    int had = eng_lock_get(mod, p, pos, m, j, 0);
    if (had)
        (void)eng_lock_drop(mod, p, pos, m, j);
    /* Keep the two results distinct for the live erase receipt. */
    return had | (eng_motion_clear(mod, p, m, j, pos * 8u, pos * 8u + 8u, 1) ? 2 : 0);
}
/* SEQ held + REC twice with a step in hand (seq_clear_press, D-1949): its locks on the stop shown go; on its own four, all
 * its locks */
static __attribute__((noinline)) void hand_unlock(void)
{
    uint16_t l[PG_PAGES];
    const ppage_t *pg;
    int mod = seq_module();
    uint32_t n = seq_lock_pages(l, PG_PAGES), i, k, p, gone = 0;
    if (mod < 0 || seq_held < 0)
        return;
    p = seq_lock_pat(mod);
    vp_begin();
    for (i = seq_lpg ? seq_lpg - 1u : 0u; i < (seq_lpg ? (uint32_t)seq_lpg : n); i++) {
        pg = &pg_page[l[i]];
        for (k = 0; k < pg->nrows && k < 4u; k++)
            if (pg->mod[k] < (uint32_t)eng_nmodules() && !(pg->par[k] & POLY_ROW))
                gone |= seq_unlock((uint32_t)mod, p, (uint32_t)seq_held, pg->mod[k], pg->par[k]);
    }
    vp_end();
    if (gone) {
        (void)m1_patch_locks();
        m1_locks_now((uint32_t)mod, p);
    }
    if (!gone)                                   /* (cleared: the knob row's frames go, D-1976) */
        seq_msg_due = MSG_NO_LOCKS_M;
    ui_rows();
}

/* row k of lock stop pg at value v as the messages and MODERN's bar name it: its label, its value and unit (LEVEL 0.50);
 * the text's end */
static char *lock_text(char *o, const ppage_t *pg, uint32_t k, int32_t v)
{
    char num[16], unit[8];
    caps(o, pg->lab[k], pg->llen[k], 12u);
    value_parts(&DEFS[eng_type(pg->mod[k])], pg->par[k], v, num, unit);
    return put_ab(put(put(str_end(o), " "), num), unit[0] ? " " : "", unit);
}
/* K1..K4 (knob k) with a step held on a lock page: its row locked on the step, from the lock's value or the normal one;
 * its bar on the lock view moves in place (pages_draw) */
static __attribute__((noinline)) void seq_lock_turn(uint32_t k, int32_t clicks, int fast)   /* (not inlined: #1452) */
{
    const ppage_t *pg;
    int mod = seq_module(), had, p, made;
    uint32_t m, j;
    int32_t normal, cur = 0, v;
    char msg[40], t[16];
    if (mod < 0 || seq_held < 0 || !(pg = seq_lock_page()) || k >= pg->nrows)
        return;
    m = pg->mod[k];
    j = pg->par[k];
    seq_held_undo(mod);
    if (pages_lock_turn(pg, k, 0, 1, 0, &v) < 0) {
        ui_msg("THIS ROW CANNOT LOCK", 1200);
        return;
    }
    vp_begin();
    made = !eng_pattern_has((uint32_t)mod, (uint32_t)eng_pattern_playing((uint32_t)mod));
    if ((p = eng_locks_pattern((uint32_t)mod)) < 0)
        return;
    if (made)                                    /* (a pattern made from pattern 1: its notes into the patch and the editor) */
        seq_sync(mod);
    normal = eng_get_param(m, j);
    had = eng_lock_get((uint32_t)mod, (uint32_t)p, (uint32_t)seq_held, m, j, &cur);
    if (!had)
        cur = normal;
    (void)pages_lock_turn(pg, k, cur, clicks, fast, &v);
    caps(t, pg->lab[k], pg->llen[k], 12u);
    if (had && (v == normal || (cur > normal) != (v > normal))) {   /* back to the normal value, or past it: no lock */
        (void)eng_lock_set((uint32_t)mod, (uint32_t)p, (uint32_t)seq_held, m, j, 0, 0, 0);
        put_ab0(msg, t, ": NO LOCK");
    } else if (v == cur)
        return;
    else {
        if (eng_lock_set((uint32_t)mod, (uint32_t)p, (uint32_t)seq_held, m, j, row_more(pg, k), v, 1) < 0) {
            if (eng_delay_pins(m, j, row_more(pg, k)))
                delay_cut_msg();
            else
                ui_msg("NO ROOM FOR MORE LOCKS", 1500);
            return;
        }
        *lock_text(put(msg, "LOCK "), pg, k, v) = 0;
    }
    if (!m1_patch_locks()) {                     /* (the patch would outgrow the FM-1's bytes: the edit is undone) */
        if (had)
            (void)eng_lock_set((uint32_t)mod, (uint32_t)p, (uint32_t)seq_held, m, j, 0, cur, 1);
        else
            (void)eng_lock_set((uint32_t)mod, (uint32_t)p, (uint32_t)seq_held, m, j, 0, 0, 0);
        ui_msg("PATCH FULL", 1500);
        return;
    }
    m1_locks_now((uint32_t)mod, (uint32_t)p);
    if (!hs_want())                              /* (MODERN: the cap shows the lock, D-1944) */
        ui_msg(msg, 1200);
    pg_row_dirty |= (uint8_t)(1u << k);
    ui_rows();
}

/* Live recording (#2131; web/src/live-locks.ts). A pause ends interpolation, not the hold. The engine keeps
 * each touched row latched independently of the four physical knobs, even after a page change. */
#define LREC_MS 250u
#define LREC_ERASE 2u
#define LREC_MOTION 4u
#define LREC_DUE 8u
typedef struct {
    uint32_t ms, gen;
    int32_t v;                                  /* last turn */
    uint8_t pg, mod, m, j, pat, pos, on, pass;
    uint16_t tick;
    union {
        struct {
            uint32_t visited[2];                 /* distinct steps, even across wrap or a skipped poll */
            uint8_t steps, cut;                  /* erase progress and committed changes: locks 1, motion 2 */
        };
        /* A is the retained anchor, B the previous turn. Keep B even when compressed out: a replacement at tick can
         * make it necessary again. On advancing, reset the anchor to B (1), the new turn (2), or keep it (0). */
        struct {
            uint8_t reset;
            uint16_t a, b;
            int32_t av, bv;
            float lo, hi;
        };
    };
} lrec_t;
static lrec_t seq_lrec[4] UI_POOL;

static void seq_lrec_end(lrec_t *s)
{
    if ((s->on & LREC_DUE) && s->gen == eng_generation()) {
        if (s->on & LREC_MOTION)
            eng_motion_monitor(s->mod, s->m, s->j, 0, 0);
        m1_locks_now(s->mod, s->pat);
    }
    s->on = 0;
}

static int lrec_point(lrec_t *s, uint32_t t, int32_t v, int link, const uint8_t *also)
{
    return eng_lock_set(s->mod, s->pat, (t >> 3) | ENG_MOTION | (link ? ENG_JOIN : 0u), s->m, s->j | ((t & 7u) << 5), also, v, 1);
}

/* A new turn extends the overdub and, unless the knob paused or jumped, the smooth segment. */
static int lrec_motion(lrec_t *s, uint32_t t, int32_t v, const uint8_t *also)
{
    uint32_t b, span, age;
    if (eng_motion_splice(s->mod, s->pat, s->m, s->j, t) < 0)
        return -1;
    if (!(s->on & LREC_DUE))
        s->b = (uint16_t)t;
    else if (t != s->tick) {
        if (s->reset) {
            s->a = s->reset == 2u ? s->tick : s->b;
            s->av = s->reset == 2u ? s->v : s->bv;
            s->lo = -0x1p32f;                   /* wider than any difference of two Q16 values */
            s->hi = 0x1p32f;
        }
        s->b = s->tick;
        s->bv = s->v;
    }
    b = s->b;
    s->reset = 2u;
    if (t > b && !eng_motion_stepped(s->m, s->j)) {
        const def_t *d = &DEFS[eng_type(s->m)];
        float range = (float)DEF_TOP(d, s->j) - def_pmin(d, s->j), delta = (float)v - s->bv;
        span = t - b;
        age = b - s->a;
        if (delta >= range / 8 || delta <= -range / 8) {
            if (lrec_point(s, b, s->bv, 0, also) < 0)
                return -1;
        } else {
            s->reset = 1u;
            if (age && s->a < b) {
                /* The new endpoint's actual slope must pass every omitted turn within range/2048, without
                 * crossing a reversal. Repeating this intersection in the same eighth leaves it unchanged. */
                float rise = (float)s->bv - s->av, tol = range / 2048;
                float lo = (rise - tol) / age, hi = (rise + tol) / age, slope = ((float)v - s->av) / (age + span);
                if (lo > s->lo) s->lo = lo;
                if (hi < s->hi) s->hi = hi;
                if (rise * delta >= 0 && slope >= s->lo && slope <= s->hi) {
                    s->reset = 0;
                    (void)eng_lock_drop(s->mod, s->pat, (b >> 3) | ENG_MOTION, s->m, s->j | ((b & 7u) << 5));
                }
            }
            if (s->reset && lrec_point(s, b, s->bv, 1, also) < 0)
                return -1;
        }
    }
    return lrec_point(s, t, v, 0, also);
}

/* One turn is atomic, including the boundary points of an overdub. Keep the pattern's list on this
 * frame only; on refusal restore only this row, including its outgoing bits and page extras. */
static __attribute__((noinline)) int seq_lrec_write(lrec_t *s, uint32_t tick, int32_t v)
{
    uint8_t was[7u * ENG_PAT_LOCKS];
    uint32_t pos = tick >> 3;
    uint32_t mod = s->mod, m = s->m, j = s->j, k = (uint32_t)(s - seq_lrec);
    int p, n = 0, rc = 0, had, made = !eng_pattern_has(mod, (uint32_t)eng_pattern_playing(mod));
    int32_t cur = 0;
    const uint8_t *also;
    if ((p = eng_locks_pattern(mod)) < 0)
        return 0;
    if (made)
        seq_sync((int)mod);
    s->pat = (uint8_t)p;
    s->pos = (uint8_t)pos;
    pages_ensure();
    also = row_more(&pg_page[s->pg], k);
    had = !(s->on & LREC_MOTION) && eng_lock_get(mod, p, pos, m, j, &cur);
    if ((s->on & LREC_MOTION) && (s->on & LREC_DUE) && s->tick == tick && s->v == v)
        return 1;
    n = eng_locks_list(mod, p, was, sizeof was);
    if (s->on & LREC_MOTION)
        rc = lrec_motion(s, tick, v, also);
    else if (!(rc = seq_unlock(mod, p, pos, m, j)))
        return 1;
    if (rc < 0 || !m1_patch_locks()) {
        (void)eng_motion_clear(mod, p, m, j, 0, (uint32_t)eng_steps_len(mod) * 8u, 0);
        for (int i = 0; i < n; i++) {
            const uint8_t *x = was + 7 * i;
            if ((x[0] & ENG_MOTION) && x[1] == m && (x[2] & 31u) == j)
                (void)eng_lock_set(mod, p, x[0], m, x[2], also, rd32(x + 3), 1);
        }
        if ((s->on & (LREC_DUE | LREC_MOTION)) == (LREC_DUE | LREC_MOTION))
            eng_motion_latch(mod, p, m, j, s->tick);
        if (!(s->on & LREC_MOTION))
            (void)eng_lock_set(mod, p, pos, m, j, also, cur, had);
        ui_msg(rc < 0 ? "NO ROOM FOR MORE LOCKS" : "PATCH FULL", 1500);
        return 0;
    }
    /* Resizing the lock section moves the device names and row labels. Both the turn's message
     * and the next header comparison (including a playhead erase) need the new addresses. */
    pages_ensure();
    s->tick = (uint16_t)tick;
    s->v = v;
    s->on |= LREC_DUE;
    if (s->on & LREC_MOTION) {
        eng_motion_latch(mod, p, m, j, tick);
        eng_motion_monitor(mod, m, j, v, 1);
    } else
        s->cut |= (uint8_t)rc;
    return 1;
}
/* the armed Steps track that records the device in focus: a device page while REC records, the device one the track
 * drives (seq_lock_pages), the track playing; -1 none (help_ui.c hc_live_rec) */
static int seq_lrec_track(void)
{
    uint32_t e;
    int mod;
    if (!seq_rec || seq_cin || (page != 0u && !home_view()) || pg_cur_dev >= pg_ndev || (e = pg_dev[pg_cur_dev].track) >= pg_ndev
        || (mod = pg_track_mod(e)) < 0 || !seq_mod_armed(mod) || eng_steps_pos((uint32_t)mod) < 0)
        return -1;
    return mod;
}
/* K1..K4 (knob k, clicks, fast) on the device page in focus (panel.c panel_encoders): 1 when live P-lock recording took
 * the turn (2: an erase, LFO in MODERN or SEQ in LEGACY), 0 when it is the row's normal turn */
static __attribute__((noinline)) int seq_lrec_turn(uint32_t k, int32_t clicks, int fast)   /* (not inlined: its locals off
                                                     * panel_encoders' frame, #1452) */
{
    const ppage_t *pg = pages_now();
    lrec_t *s = &seq_lrec[k & 3u];
    int mod, pos, erase = (int)(panel_held >> (ctl_modern ? BTN_LFO : BTN_SEQ) & 1u);
    uint32_t m, j, tick;
    int32_t v;
    char msg[40], t[16];
    if (k >= 4u || !pg || k >= pg->nrows || (mod = seq_lrec_track()) < 0 || pages_lock_turn(pg, k, 0, 1, 0, &v) < 0)
        return 0;
    pos = eng_steps_pos((uint32_t)mod);
    tick = (uint32_t)pos * 8u + eng_motion_phase(mod);
    m = pg->mod[k];
    j = pg->par[k];
    /* A second click on an active row is still the same hold, even past a loop boundary. */
    if (s->gen != eng_generation() || !s->on || s->mod != mod || s->m != m || s->j != j
        || s->pat != eng_pattern_playing(mod) || !(s->on & LREC_ERASE) != !erase
        || (ctl_modern && erase ? pg != &pg_page[s->pg]
                                : fm1_ms - s->ms >= LREC_MS || s->pass != (uint8_t)eng_motion_pass(mod))) {
        seq_lrec_end(s);
        s->gen = eng_generation();
        s->mod = (uint8_t)mod;
        s->m = (uint8_t)m;
        s->j = (uint8_t)j;
        s->pass = (uint8_t)eng_motion_pass(mod);
        s->on = erase ? LREC_ERASE : LREC_MOTION;
        if (erase)
            s->visited[0] = s->visited[1] = s->steps = s->cut = 0;
        if ((s->on & LREC_MOTION) && !m1_motion_ready()) {
            s->on = 0;
            ui_msg(MSG_OLD_ROW, 1500);
            return 1;
        }
        if (!eng_motion_get(mod, m, j, &s->v) && !eng_lock_get(mod, seq_lock_pat(mod), pos, m, j, &s->v))
            s->v = eng_get_param(m, j);
    } else if (ctl_modern && erase)
        return 2;
    s->pg = (uint8_t)(pg - pg_page);
    s->ms = fm1_ms;
    v = s->v;
    if (!erase)
        (void)pages_lock_turn(pg, k, v, clicks, fast, &v);
    if (!seq_lrec_write(s, tick, v)) {
        if ((s->on & LREC_MOTION) && (s->on & LREC_DUE)) {   /* resume at the last accepted turn */
            s->reset = 2u;
            s->b = s->tick;
            eng_motion_monitor(mod, m, j, s->v, 1);
        } else
            seq_lrec_end(s);
        return erase ? 2 : 1;
    }
    if (home_view() || (ctl_modern && erase)) {   /* the cap changes now; seq_lrec_poll reports all rows together */
        ui_rows();
        return erase ? 2 : 1;
    }
    caps(t, pg->lab[k], pg->llen[k], 12u);
    if (erase)
        put_ab0(put(msg, "ERASE "), t, " LOCKS");
    else
        *lock_text(put(msg, "LOCK "), pg, k, s->v) = 0;
    ui_msg(msg, 1200);
    return erase ? 2 : 1;
}
/* A turn starts on the current step, not at step one. With several knobs show the coverage
 * common to them (the last knob started) and the kinds of edits removed across those rows. */
static void lrec_feedback(uint32_t rows, uint32_t steps, uint32_t cut, int ended)
{
    char msg[40], *q = msg;
    uint32_t k;
    lrec_t *s = 0;
    for (k = 0; k < 4u; k++)
        if (rows >> k & 1u) {
            s = &seq_lrec[k];
            *q = q == msg ? 'K' : '+';
            q++;
            *q++ = (char)('1' + k);
        }
    *q = 0;
    if (!(rows & (rows - 1u))) {
        const ppage_t *pg = &pg_page[s->pg];
        k = (uint32_t)(s - seq_lrec);
        caps(msg, pg->lab[k], pg->llen[k], 12u);
        fit(msg, &FONT_S, 58u);                   /* leave room for " 64/64:" on the first line */
    }
    q = put_int(append(msg, " "), (int32_t)steps);
    q = put_int(put(q, "/"), seq_len(s->mod));
    put_ab0(q, ": ", !ended ? "HOLD LFO" : !cut ? "NO CHANGE" : cut == 1u ? "CUT LOCKS"
            : cut == 2u ? "CUT MOTION" : "CUT LOCKS+MOTION");
    ui_msg(msg, ended ? 1500u : 60000u);
}
/* A pause ends the smooth segment, not the latched value. An erase stays on the page where it began. */
static void seq_lrec_poll(void)
{
    uint32_t k, rows = 0, steps = TRACK_STEPS, cut = 0, show = 0;
    int pos, ended = 0;
    for (k = 0; k < 4u; k++) {
        lrec_t *s = &seq_lrec[k];
        if (!s->on)
            continue;
        int erasing = ctl_modern && (s->on & LREC_ERASE);
        if (s->gen != eng_generation() || !seq_rec || seq_cin || !seq_mod_armed(s->mod)
            || (erasing ? (home_view() ? panel_held != ((1u << BTN_HOME) | (1u << BTN_LFO))
                                       : page != 0u || panel_held != (1u << BTN_LFO)) || pages_now() != &pg_page[s->pg]
                        : fm1_ms - s->ms >= LREC_MS)
            || (pos = eng_steps_pos(s->mod)) < 0 || eng_pattern_playing(s->mod) != s->pat
            || ((s->on & LREC_MOTION) && s->pass != (uint8_t)eng_motion_pass(s->mod))
            || ((s->on & LREC_ERASE) && pos != s->pos && !seq_lrec_write(s, (uint32_t)pos * 8u, s->v))) {
            seq_lrec_end(s);
            if (erasing) {
                ui_rows();
                if (s->gen != eng_generation() || pages_now() != &pg_page[s->pg])
                    continue;
                ended = 1;
            }
        }
        if (erasing) {
            uint32_t *seen = &s->visited[s->pos >> 5], bit = 1u << (s->pos & 31u);
            if (s->on && !(*seen & bit)) {
                *seen |= bit;
                s->steps++;
                show = 1;
            }
            rows |= 1u << k;
            cut |= s->cut;
            if (steps > s->steps)
                steps = s->steps;
        }
    }
    if (show || ended || (rows && !msg_until))
        lrec_feedback(rows, steps, cut, ended);
}

/* The grid (the owner, 2026-10-23): a drum track's Drum map rows, or a melodic track's piano roll (#241), on the page's 16
 * steps at once, drawn in place against what is on the LCD (seq_grid_*), so a hit, a step or a row pick redraws only its
 * cells or two names, the playhead its two columns, a scroll of the roll its rows (names and the cells that changed):
 *   y  26  the page's steps, rate, swing (as for any track)
 *   y  44  8 rows of 19 px: the row's name (8 characters, 46 px; the selected row ivory on coral; the roll: its pitch,
 *          C4, C#4 ..., a C row's name and empty cells tinted) and 16 cells of 10 x 15 (11 px apart, 2 px more between
 *          beats): empty = the panel colour (a beat's first a shade lighter, the step playing grey), a hit = ivory, an
 *          accent = coral, a chance fills it part way up, a note going on through the step (the roll) dim and joined to
 *          the cell before, past the length = nothing
 *   y  40  the roll's markers over the top row, y 192 under the bottom row (a note sounds on that step above / below)
 *   y 196  the playhead: a coral tick under its column; y 199 step record's cursor, a sky tick (its column's empty cells
 *          tinted sky, #532)
 *   y 202  TRACK n/m, ARMED, MUTED
 *   y 222  the hint line */
static uint8_t seq_foot_due;            /* MODERN: the grid's ground went over the footer since seq_frame drew it */
#define HV_DEF (HL_NB + 1u)             /* held_ui.c: the STEPS page's own knobs, nothing held (D-1946) */
#define HV_SONG (HL_NB + 2u)            /* .. MODERN's SONG page's (song_caps) */
#define HV_BAND 0x100u                  /* .. hb_draw: as the STEPS page's knob row */
#define SEQ_KROW_Y 36u                  /* MODERN's STEPS: the knob row under the header (D-1946): its band .. */
#define SEQ_KROW_H 31u                  /* .. 31 px, its sliders 29 */
static uint32_t hb_draw(uint32_t b, const uint8_t *it, uint32_t n, uint32_t y0, uint32_t w, int draw);
static __attribute__((noinline)) uint32_t hv_krow_sig(void);
static uint32_t hv_krow(void);
static void hv_krow_cells(int whole);
static uint32_t hv_fours(uint32_t b, uint32_t *at);
static uint32_t seq_caps_sig;           /* .. what it shows as drawn (0: not drawn) */
/* MODERN's STEPS and SONG: the knob row is part of the page, the grid under it (D-1946) */
static int seq_caps_on(void) { return ctl_modern && ((page == PAGE_SEQ && !seq_lv && !seq_br_at) || page == PAGE_SONG) && seq_module() >= 0; }
#define GRID_X 52u
#define GRID_Y (ctl_modern ? 70u : 44u)  /* (MODERN: under the header and the knob row, D-1946) */
#define GRID_RH 19u
#define GRID_CW 10u
#define GRID_CH 15u
#define GRID_NAME_W 46u
#define GRID_TICK_Y (GRID_Y + GRID_RH * ENG_DRUM_ROWS)
#define GRID_NONE 0xFEu                 /* a cell not drawn yet */
#define GRID_HUSH (GRID_NONE | GRID_CUR) /* MODERN: every cell under the empty roll's PRESS REC TO WRITE NOTES */
#define GRID_PAST 0xFFu                 /* past the track's length */
#define GRID_TIE 0x7Cu                  /* a note going on through the step (no hit has chance code 31) */
#define GRID_TINT 0x04u                 /* an empty cell of a C row (the roll) */
#define C_BEAT 0x31C8u                  /* a beat's first empty cell */
#define C_CROW 0x2987u                  /* the roll's C rows: an empty cell, its name's ground */
#define C_CBEAT 0x3A49u                 /* ... a beat's first */
#define C_BAR 0x4A8Au                   /* a bar's first empty cell (the time signature's, seq_grid_groups) */
#define C_CBAR 0x52CBu                  /* ... in a C row of the roll */
#define C_CUR 0x3AEFu                   /* step record's cursor (#532): its column's empty cells (a dark sky) */
#define GRID_CUR 0x100u                 /* a cell's code: in step record's cursor column */
#define GRID_CUR_Y (GRID_TICK_Y + 3u)   /* the cursor's tick: 2 px under the playhead's */
#define GRID_LOCK 0x200u                /* a cell's code: its step has P-locks (#524): a gold corner mark, top right */
#define GRID_DRONE 0x400u               /* a cell's code: a drone starts there (#384): the tie's band comes in at its left */
#define GRID_COND 0x800u                /* a cell's code: its note has a trig condition (#674): a sky corner mark, top left */
#define GRID_TIME_SHIFT 12u             /* a cell's code, bits 12..15: its note's (ratchet - 1) x 3 + micro timing (0 none, 1
                                         * early, 2 late: #675, #677), or GRID_FLAM (a flam: its micro timing not shown):
                                         * the hit cut in as many slices (a flam: one cut a quarter in), a lilac foot left
                                         * (early) or right (late) */
#define GRID_FLAM 15u                   /* ... the code of a flam (format 73): past every ratchet's x micro timing's */
static uint16_t seq_grid_cell[ENG_DRUM_ROWS][16];  /* the cells as drawn (seq_grid_state's codes) */
static int8_t seq_grid_row = -1, seq_grid_tick = -2; /* the selected row, the playhead's column as drawn (-1 none) */
static int8_t seq_grid_cur = -2;        /* step record's cursor column as drawn (-1 none) */
static uint8_t seq_grid_lo = 0xFFu;     /* the roll's lowest pitch as drawn (0xFF: a drum grid's names) */
static uint8_t seq_grid_rm;             /* the drum grid's rows drawn muted (bit r: row r, #1510) */
static uint8_t seq_grid_of;             /* .. drawn with a feel offset's mark (bit r) */
static int16_t seq_grid_hf = -1, seq_grid_ff = -1;   /* MODERN: the held cell's frame, the dotted one where its note came
                                                      * from (row * 16 + column), as drawn; -1 none */
static uint8_t seq_grid_ok;             /* the grid is on the LCD (else the next draw is a whole one) */
static uint32_t seq_grid_mark;          /* the roll's markers as drawn: bit c a note above the window on column c, bit 16 + c
                                         * one below */
static char seq_grid_text[3][48] UI_POOL;   /* the info, track and hint lines as drawn (pages_ui.c UI_POOL) */

/* The time signature's groups on the page shown (seq_grid_groups; modules.ts meterSteps, the same rule): a beat and a bar
 * in steps at the track's rate (0: a step does not divide it), and the page's first step's place in its bar, counted from
 * the pattern's first step. The columns are 11 px apart, with up to 2 px more before each beat (each bar when a beat is
 * one step; 1 px when more than 5 such columns, none past 8, so the page stays 240 px wide). A change redraws the grid
 * whole. Three bytes, the rest worked out when drawn (RAM headroom) */
static uint8_t seq_gq[3];
static uint32_t seq_gk(uint32_t i)               /* column i: 2 starts a bar, 1 a beat, 0 neither */
{
    uint32_t k = seq_gq[2] + i;
    return seq_gq[1] && k % seq_gq[1] == 0u ? 2u : seq_gq[0] && k % seq_gq[0] == 0u ? 1u : 0u;
}
static uint32_t seq_grid_x(uint32_t i)
{
    uint32_t c, n = 0, at = 0, kind = seq_gq[0] >= 2u ? 1u : 2u;   /* (the gaps before the beats, else the bars) */
    for (c = 1; c < 16u; c++)
        if (seq_gk(c) >= kind) {
            n++;
            at += c <= i;
        }
    return GRID_X + 11u * i + at * (n <= 5u ? 2u : n <= 8u ? 1u : 0u);
}
/* the groups for track `mod` from step k0; nonzero when they changed (a bar is a whole number of beats, so the page's
 * place in its bar fixes both) */
static int seq_grid_groups(int mod, int32_t k0)
{
    int32_t ht = eng_steps_ht((uint32_t)mod);
    uint32_t bt = 2u * eng_beat_ticks(), br = 2u * eng_bar_ticks(), beat, bar, ph;
    beat = ht > 0 && bt % (uint32_t)ht == 0u ? bt / (uint32_t)ht : 0u;
    bar = ht > 0 && br % (uint32_t)ht == 0u ? br / (uint32_t)ht : 0u;
    ph = bar ? (uint32_t)k0 % bar : 0u;
    if (beat == seq_gq[0] && bar == seq_gq[1] && ph == seq_gq[2])
        return 0;
    seq_gq[0] = (uint8_t)beat;
    seq_gq[1] = (uint8_t)bar;
    seq_gq[2] = (uint8_t)ph;
    return 1;
}

/* a cell's code: GRID_PAST, GRID_TIE, else bit 0 a hit, bit 1 its accent, bits 2..6 its chance code (an empty cell:
 * GRID_TINT in a C row), bit 7 the step playing; GRID_CUR in step record's cursor column. w: the note word starting
 * there, 1 a note through it, 0 none */
static uint32_t seq_grid_state(uint32_t w, int k, int32_t len, int pos, int tint, int cur)
{
    uint32_t s = 0;
    if (k >= len)
        return GRID_PAST;
    if (w == 1u)
        return GRID_TIE;                         /* (a tie looks the same in the cursor's column: its tick shows it) */
    if (cur && !w)
        return GRID_CUR | (tint ? GRID_TINT : 0u);
    if (w) {
        uint32_t ch = (w >> 26) & 31u;
        s = 1u | (((w >> 19) & 127u) == ACCENT_VEL ? 2u : 0u) | (ch > 19u ? 0u : ch) << 2;   /* (a condition: GRID_COND) */
    } else if (tint)
        s = GRID_TINT;
    return s | (k == pos && (!(s & 1u) || s >> 2) ? 0x80u : 0u);   /* (a full hit looks the same under the playhead) */
}

/* MODERN's frames around cells (seq_grid_frame: c is row * 16 + column, + GRID_COLUMN the column whole): pixel x, y on
 * frame c's edge, solid (top and bottom 2 px, the sides 1) or dotted (every third pixel) */
#define GRID_COLUMN 0x80                         /* seq_grid_frame: + the column, framed whole */
static int seq_grid_on_frame(int c, int dotted, uint32_t x, uint32_t y)
{
    uint32_t fx, fy, w = GRID_CW + 2u, h;
    if (c < 0)
        return 0;
    fx = seq_grid_x((uint32_t)c & 15u) - 1u;
    fy = GRID_Y + GRID_RH * ((uint32_t)c >> 4 & 7u) - 2u;
    h = GRID_CH + 4u + (c & GRID_COLUMN ? GRID_RH * (ENG_DRUM_ROWS - 1u) : 0u);
    if (x - fx >= w || y - fy >= h)
        return 0;
    if (dotted)
        return ((x == fx || x == fx + w - 1u) && (y - fy) % 3u == 0u) || ((y == fy || y == fy + h - 1u) && (x - fx) % 3u == 0u);
    return x == fx || x == fx + w - 1u || y < fy + 2u || y >= fy + h - 2u;
}
/* .. on a frame as drawn (seq_grid_hf, seq_grid_ff) */
static int seq_grid_framed(uint32_t x, uint32_t y)
{
    return seq_grid_on_frame(seq_grid_hf, 0, x, y) || seq_grid_on_frame(seq_grid_ff, 1, x, y);
}
/* a gap's band beside a cell, x0..x1 - 1 on row y.., in colour col; the pixels of the frames drawn left as they are (a
 * whole redraw draws the frames over the gaps: never a frame's pixel cleared and drawn again, D-1946) */
static void seq_grid_gap(uint32_t x0, uint32_t x1, uint32_t y, uint16_t col)
{
    uint32_t x, j, a;
    for (x = x0; x < x1; x++)
        for (j = a = 0; j <= GRID_CH; j++)
            if (j == GRID_CH || seq_grid_framed(x, y + j)) {
                if (j > a)
                    lcd_fill(x, y + a, 1, j - a, col);
                a = j + 1u;
            }
}
/* the colour of cell code s's empty part in column i (the cuts through its hit) */
static uint16_t seq_grid_empty(uint32_t s, uint32_t i)
{
    return (s & GRID_CUR) ? C_CUR : (s & 0x80u) ? C_HINT : (s & 0x7Fu) == GRID_TINT
           ? (seq_gk(i) == 2u ? C_CBAR : seq_gk(i) ? C_CBEAT : C_CROW)
           : seq_gk(i) == 2u ? C_BAR : seq_gk(i) ? C_BEAT : C_TRACK;
}
/* a cell painted as code s (was: as drawn); a tie also fills the gap to the cell before, which a cell no longer tied clears */
static void seq_grid_paint(uint32_t r, uint32_t i, uint32_t s, uint32_t was)
{
    uint32_t x = seq_grid_x(i), y = GRID_Y + GRID_RH * r, fill;
    uint16_t empty = seq_grid_empty(s, i);
    if (i && (s == GRID_TIE || was == GRID_TIE)) {
        uint32_t gx = seq_grid_x(i - 1u) + GRID_CW;
        if (seq_grid_hf < 0 && seq_grid_ff < 0)
            lcd_fill(gx, y, x - gx, GRID_CH, s == GRID_TIE ? C_DIM : C_BG);
        else
            seq_grid_gap(gx, x, y, s == GRID_TIE ? C_DIM : C_BG);
    }
    if (s == GRID_PAST || s == GRID_TIE) {
        lcd_fill(x, y, GRID_CW, GRID_CH, s == GRID_TIE ? C_DIM : C_BG);
        return;
    }
    fill = (s & 1u) ? GRID_CH * (100u - 5u * ((s >> 2) & 31u)) / 100u : 0u;
    if (fill < GRID_CH)
        lcd_fill(x, y, GRID_CW, GRID_CH - fill, empty);
    if (fill)
        lcd_fill(x, y + GRID_CH - fill, GRID_CW, fill, (s & 2u) ? C_ACC : C_FG);
    if (s & GRID_COND) {                         /* a trig condition (#674): a corner of 4, 3, 2, 1 px */
        lcd_fill(x, y, 4, 1, P_SKY);
        lcd_fill(x, y + 1u, 3, 1, P_SKY);
        lcd_fill(x, y + 2u, 2, 1, P_SKY);
        lcd_fill(x, y + 3u, 1, 1, P_SKY);
    }
    if (s & GRID_DRONE)                          /* a drone (#384): tied round the loop onto its own step */
        lcd_fill(x, y + GRID_CH / 2u - 2u, 3, 5, C_DIM);
    if (s & GRID_LOCK) {                         /* a step with P-locks (#519 Q11): a corner of 4, 3, 2, 1 px */
        lcd_fill(x + GRID_CW - 4u, y, 4, 1, P_GOLD);
        lcd_fill(x + GRID_CW - 3u, y + 1u, 3, 1, P_GOLD);
        lcd_fill(x + GRID_CW - 2u, y + 2u, 2, 1, P_GOLD);
        lcd_fill(x + GRID_CW - 1u, y + 3u, 1, 1, P_GOLD);
    }
    if (s >> GRID_TIME_SHIFT) {                  /* a ratchet: thin cuts through the hit; micro timing: a foot of 3 x 2 px */
        uint32_t v = s >> GRID_TIME_SHIFT, rt = v / 3u + 1u, k;
        if (v == GRID_FLAM)                      /* (a flam: its grace hit a quarter of the cell) */
            lcd_fill(x + GRID_CW / 4u, y + GRID_CH - fill, 1, fill, empty);
        else {
            for (k = 1; k < rt; k++)
                lcd_fill(x + GRID_CW * k / rt, y + GRID_CH - fill, 1, fill, empty);
            if (v % 3u && ctl_modern)            /* (MODERN: a lilac edge the cell's height, left early, right late, so
                                                  * it shows on a short hit too: the owner 2026-12-20, D-2022) */
                lcd_fill(v % 3u == 1u ? x : x + GRID_CW - 2u, y, 2, GRID_CH, P_LILAC);
            else if (v % 3u)
                lcd_fill(v % 3u == 1u ? x : x + GRID_CW - 3u, y + GRID_CH - 2u, 3, 2, P_LILAC);
        }
    }
}

/* the roll's marker of column i (#241): a small triangle over the top row (up) or under the bottom row (down), pointing
 * at notes outside the window on that step; on: drawn, else cleared */
#define MARK_UP_Y (GRID_Y - (ctl_modern ? 3u : 4u)) /* y 40..42: under the info line (MODERN: 67..69, under the knob row) */
#define MARK_DN_Y (GRID_Y + GRID_RH * 7u + GRID_CH) /* y 192..194: over the playhead's tick */
static void seq_grid_mark_paint(uint32_t i, int down, int on)
{
    uint32_t x = seq_grid_x(i), y = down ? MARK_DN_Y : MARK_UP_Y, k;
    if (!on) {
        lcd_fill(x + 2u, y, 6, 3, C_BG);
        return;
    }
    for (k = 0; k < 3u; k++) {                   /* rows 2, 4, 6 px wide (down: 6, 4, 2) */
        uint32_t w = 2u + 2u * (down ? 2u - k : k);
        lcd_fill(x + 5u - w / 2u, y + k, w, 1, C_DIM);
    }
}

/* drum grid row r's feel offset (D-844) is not 0: a mark left of its name, in both layouts, so an offset is never out of
 * sight (owner, 2026-12-14). dispatch_diff.c's builds (CTL_FROZEN, CLASSIC as 1.43) leave it out: their screens compare
 * as before */
#ifndef CTL_FROZEN
static int seq_grid_off(int map, uint32_t r)
{
    return map >= 0 && seq_row_off(seq_rl_first() + r) != 0;
}
#else
#define seq_grid_off(map, r) 0
#endif
/* the cursor's tick (step record's; MODERN's cursor at rest and SONG's, D-1998): off the old column, onto column c (-1 none) */
static void grid_cur_tick(int c)
{
    if (c == seq_grid_cur)
        return;
    if (seq_grid_cur >= 0)
        lcd_fill(seq_grid_x((uint32_t)seq_grid_cur), GRID_CUR_Y, GRID_CW, 2, C_BG);
    if (c >= 0)
        lcd_fill(seq_grid_x((uint32_t)c), GRID_CUR_Y, GRID_CW, 2, P_SKY);
    seq_grid_cur = (int8_t)c;
}
/* MODERN's band under the grid (D-1999): the track in view, its name with the arm circle (REC while it records), MUTED and
 * the keys' octave after it, dim when muted; under it a dash per track, the one in view lit, as the header draws its
 * dashes. Drawn only when what it shows changed (seq_band_sig, as drawn; the grid's whole redraw draws it), the line's
 * field edge to edge, nothing cleared first */
#define BAND_Y 227u                     /* (under the cursor's tick: the 13 rows to the foot) */
static uint32_t seq_band_sig;
static __attribute__((noinline)) void seq_band(int mod)
{
    char t[40], *q;
    uint32_t n = seq_track_span(), at = (uint32_t)seq_track_key(seq_trk), w, x, a = seq_mod_armed(mod), muted = eng_steps_muted((uint32_t)mod),
             sig = n | at << 8 | a << 16 | (uint32_t)seq_rec << 17 | muted << 18 | (uint32_t)(octave + 4) << 20;
    if (seq_grid_ok && sig == seq_band_sig)
        return;
    seq_band_sig = sig;
    seq_name(seq_trk, t);
    q = str_end(t);
    if (a)
        q = put(q, seq_rec ? " REC" : " " ARM_ON);
    if (muted)
        q = put(q, " MUTED");
    *q = 0;
    if (octave) {
        *q++ = ' ';
        oct_text(q);
    }
    text_bc(&FONT_XS, 6, BAND_Y, t, muted ? C_DIM : C_FG, C_BG, 234u, TA_LEFT);
    w = n < 5u ? (42u - 2u * n) / n : 6u;        /* (the dash row, a dash per track 2 px apart, as the header's; its gaps
                                                  * the ground the grid's whole redraw left) */
    for (x = 0; x < n; x++) {
        uint16_t ink = x == at ? P_SAND : P_DARK;
#ifdef MT_CONTROLS
        if (mt_ordinal((int)x) < 0)
            ink = C_BG;
#endif
        lcd_fill(6u + x * (w + 2u), BAND_Y + FONT_XS.h, w, 240u - BAND_Y - FONT_XS.h, ink);
    }
}
/* the frame around cell c (row * 16 + column), outside it: solid, or dotted (a dot every third pixel), in colour col */
static void seq_grid_frame(int c, int dotted, uint16_t col)
{
    uint32_t x = seq_grid_x((uint32_t)c & 15u) - 1u, y = GRID_Y + GRID_RH * ((uint32_t)c >> 4 & 7u) - 2u, w = GRID_CW + 2u,
             h = GRID_CH + 4u + (c & GRID_COLUMN ? GRID_RH * (ENG_DRUM_ROWS - 1u) : 0u), i;
    uint32_t s = dotted ? 3u : 240u, t = dotted ? 1u : 2u;   /* (solid: each side one fill, top and bottom 2 px) */
    for (i = 0; i < w; i += s) {
        lcd_fill(x + i, y, dotted ? 1u : w, t, col);
        lcd_fill(x + i, y + h - t, dotted ? 1u : w, t, col);
    }
    for (i = 0; i < h; i += s) {
        lcd_fill(x, y + i, 1, dotted ? 1u : h, col);
        lcd_fill(x + w - 1u, y + i, 1, dotted ? 1u : h, col);
    }
}

/* what a frame's pixel x, y covers: a tie's band in the gap before a tied cell, else the ground */
static uint16_t seq_grid_under(uint32_t x, uint32_t y)
{
    uint32_t r = (y - GRID_Y) / GRID_RH, i;
    if (y < GRID_Y || r >= ENG_DRUM_ROWS || (y - GRID_Y) % GRID_RH >= GRID_CH)
        return C_BG;
    for (i = 1; i < 16u; i++)
        if (x >= seq_grid_x(i - 1u) + GRID_CW && x < seq_grid_x(i))
            return seq_grid_cell[r][i] == GRID_TIE ? C_DIM : C_BG;
    return C_BG;
}
/* frame c's (dotted or not) pixels on n pixels from x, y along a row (horiz) or a column that the frames nh (solid) and
 * nf (dotted) do not cover: what is under them, a fill per run of one colour */
static void seq_grid_unframe(int c, int dotted, uint32_t x, uint32_t y, uint32_t n, int horiz, int nh, int nf)
{
    uint32_t j, a = 0, px, py;
    uint16_t col = 0, cj;
    int on = 0, e;
    for (j = 0; j <= n; j++) {
        px = horiz ? x + j : x;
        py = horiz ? y : y + j;
        e = j < n && seq_grid_on_frame(c, dotted, px, py) && !seq_grid_on_frame(nh, 0, px, py) && !seq_grid_on_frame(nf, 1, px, py);
        cj = e ? seq_grid_under(px, py) : 0u;
        if (on && (!e || cj != col)) {
            lcd_fill(horiz ? x + a : x, horiz ? y : y + a, horiz ? j - a : 1u, horiz ? 1u : j - a, col);
            on = 0;
        }
        if (e && !on) {
            on = 1;
            a = j;
            col = cj;
        }
    }
}
/* MODERN: the frames as drawn (seq_grid_hf solid, seq_grid_ff dotted) to nh, nf: the old ones' pixels the new ones do not
 * cover back to what is under them, then the new ones; a pixel on both never cleared and drawn again (D-1946) */
static void seq_grid_reframe(int nh, int nf)
{
    int f[2] = {seq_grid_hf, seq_grid_ff};
    uint32_t k, fx, fy, w = GRID_CW + 2u, h, y;
    for (k = 0; k < 2u; k++) {
        if (f[k] < 0)
            continue;
        fx = seq_grid_x((uint32_t)f[k] & 15u) - 1u;
        fy = GRID_Y + GRID_RH * ((uint32_t)f[k] >> 4 & 7u) - 2u;
        h = GRID_CH + 4u + (f[k] & GRID_COLUMN ? GRID_RH * (ENG_DRUM_ROWS - 1u) : 0u);
        for (y = 0; y < 2u; y++) {               /* (the top and bottom edges, then the sides between them) */
            seq_grid_unframe(f[k], (int)k, fx, fy + y, w, 1, nh, nf);
            seq_grid_unframe(f[k], (int)k, fx, fy + h - 1u - y, w, 1, nh, nf);
        }
        seq_grid_unframe(f[k], (int)k, fx, fy + 2u, h - 4u, 0, nh, nf);
        seq_grid_unframe(f[k], (int)k, fx + w - 1u, fy + 2u, h - 4u, 0, nh, nf);
    }
    if (nf >= 0)
        seq_grid_frame(nf, 1, P_SKY);
    if (nh >= 0)
        seq_grid_frame(nh, 0, P_SKY);
}

/* row r's name at the left (a drum row muted, #1510: dim; a feel offset: the mark left of it) */
static __attribute__((noinline)) void seq_grid_name(int map, uint32_t r, int muted)
{
    char name[16];
    int sel = r == seq_row;
    uint16_t bg = C_BG;
    if (map >= 0)
        seq_row_name(map, r, name);
    else {
        uint32_t note = seq_grid_note(map, r);
        seq_note_name(name, note)[0] = 0;
        bg = note % 12u ? C_BG : C_CROW;
    }
    name[8] = 0;
    text_bc(&FONT_S, 4, GRID_Y + GRID_RH * r, name, sel ? C_BG : muted ? C_DIM : C_FG, sel ? (muted ? C_DIM : C_ACC) : bg, GRID_NAME_W, TA_LEFT);
#ifndef CTL_FROZEN
    if (seq_grid_off(map, r) || (seq_grid_of >> r & 1u))   /* (drawn, or there to clear: no pixel more otherwise) */
        lcd_fill(1, GRID_Y + GRID_RH * r + 2u, 2, GRID_CH - 4u, seq_grid_off(map, r) ? P_LILAC : C_BG);
#endif
}

/* a text line of the grid page, drawn when it is not on the LCD as it is */
static void seq_grid_line(uint32_t n, uint32_t y, const char *s, uint16_t fg, uint32_t field)
{
    uint32_t i;
    for (i = 0; s[i] && s[i] == seq_grid_text[n][i]; i++)
        ;
    if (seq_grid_ok && s[i] == seq_grid_text[n][i])
        return;
    for (i = 0; s[i] && i < sizeof seq_grid_text[n] - 1u; i++)
        seq_grid_text[n][i] = s[i];
    seq_grid_text[n][i] = 0;
    text_bc(&FONT_S, 8, y, s, fg, C_BG, field, TA_LEFT);
}

/* the ground of a whole redraw: the page's colour everywhere but under the 128 cells, which seq_grid_draw paints whole
 * next (a cell is always painted edge to edge: seq_grid_paint), so their pixels go out once (a whole SEQ page was the
 * ground and then the cells over it) */
static void seq_grid_gaps(void)                  /* .. its gaps around the cells, at the columns as they are now */
{
    uint32_t i, r, x1 = seq_grid_x(15) + GRID_CW;
    lcd_fill(x1, GRID_Y, 240u - x1, GRID_TICK_Y - GRID_Y, C_BG);          /* right of the last cell */
    for (i = 0; i + 1u < 16u; i++)                                        /* the gaps between the columns */
        lcd_fill(seq_grid_x(i) + GRID_CW, GRID_Y, seq_grid_x(i + 1u) - seq_grid_x(i) - GRID_CW, GRID_TICK_Y - GRID_Y, C_BG);
    for (r = 0; r < ENG_DRUM_ROWS; r++)                                   /* the gaps under each row of cells */
        lcd_fill(seq_grid_x(0), GRID_Y + GRID_RH * r + GRID_CH, x1 - seq_grid_x(0), GRID_RH - GRID_CH, C_BG);
}
static void seq_grid_ground(void)
{
    uint32_t y0 = ctl_modern ? SEQ_KROW_Y + SEQ_KROW_H : bar_h();
    lcd_fill(0, y0, 240, GRID_Y - y0, C_BG);     /* the info line's band (MODERN: under the knob row, which seq_frame draws
                                                  * over itself, never cleared first: D-1946) */
    lcd_fill(0, GRID_Y, seq_grid_x(0), GRID_TICK_Y - GRID_Y, C_BG);       /* the names' column */
    seq_grid_gaps();
    lcd_fill(0, GRID_TICK_Y, 240, 240u - GRID_TICK_Y, C_BG);              /* the playhead, the track and hint lines */
}

static void seq_grid_draw(int full, int mod, int map, const char *info)
{
    uint32_t cell[ENG_DRUM_ROWS][16], note[ENG_DRUM_ROWS], r, i, mark = 0, locked = 0, hit = 0;
    uint32_t lo = map >= 0 ? 0xFFu - seq_rl_first() / ENG_DRUM_ROWS : seq_roll_lo;   /* (a drum grid: 0xFF less its bank) */
    uint8_t tim[ENG_DRUM_ROWS][16];              /* each hit's GRID_TIME_SHIFT code (#675, #677) */
    const uint32_t *ws;
    int nn = eng_steps_notes((uint32_t)mod, &ws), j, pos = eng_steps_pos((uint32_t)mod), tick;
    int32_t len = seq_len(mod), k0 = seq_pg * 16;
    int remark, moved = 0, hush;
    uint32_t tx = seq_grid_tick >= 0 ? seq_grid_x((uint32_t)seq_grid_tick) : 240u;   /* (the ticks' columns before a move) */
    uint32_t cx = seq_grid_cur >= 0 ? seq_grid_x((uint32_t)seq_grid_cur) : 240u;
    if (seq_grid_groups(mod, k0)) {              /* (the time signature's groups moved: the columns too, a whole redraw;
                                                  * MODERN, the grid on the LCD: the cells' columns alone, the names, the
                                                  * lines and the knob row left as they are, D-1946) */
        if (ctl_modern && !full && seq_grid_ok)
            moved = 1;
        else
            full = 1;
    }
    remark = !full && (!seq_grid_ok || moved);   /* the markers' columns unknown: each drawn or cleared */
    if (moved) {                                 /* (the markers' and the frames' band over the cells, the gaps, the old
                                                  * ticks: every cell is painted edge to edge next) */
        lcd_fill(GRID_X - 1u, SEQ_KROW_Y + SEQ_KROW_H, 241u - GRID_X, GRID_Y - SEQ_KROW_Y - SEQ_KROW_H, C_BG);
        seq_grid_gaps();
        if (tx < 240u)
            lcd_fill(tx, GRID_TICK_Y, GRID_CW, 3, C_BG);
        if (cx < 240u && seq_grid_x((uint32_t)seq_grid_cur) != cx) {   /* (the cursor's tick: only where its column moved) */
            lcd_fill(cx, GRID_CUR_Y, GRID_CW, 2, C_BG);
            seq_grid_cur = -2;
        }
        for (r = 0; r < ENG_DRUM_ROWS; r++)
            for (i = 0; i < 16u; i++)
                seq_grid_cell[r][i] = GRID_NONE;
        seq_grid_hf = seq_grid_ff = -1;
        seq_grid_tick = -2;
        seq_grid_mark = 0;
    }
    if (full || !seq_grid_ok) {
        if (full)
            seq_grid_ground();
        for (r = 0; r < ENG_DRUM_ROWS; r++)
            for (i = 0; i < 16u; i++)
                seq_grid_cell[r][i] = GRID_NONE;
        seq_grid_row = -1;
        seq_grid_hf = seq_grid_ff = -1;
        seq_grid_tick = -2;
        seq_grid_cur = -2;
        seq_grid_mark = 0;
        seq_grid_ok = 0;
    }
    for (r = 0; r < ENG_DRUM_ROWS; r++) {        /* the page's notes, by row, from one pass over the track's notes */
        note[r] = seq_grid_note(map, r);
        for (i = 0; i < 16u; i++)
            cell[r][i] = 0;
        memset(tim[r], 0, sizeof tim[r]);
    }
    for (j = 0; j < nn; j++) {
        int k = (int)(ws[j] & 63u) - k0, c;
        uint32_t pn = (ws[j] >> 12) & 127u;
        if (map < 0 && (pn < lo || pn > lo + 7u))    /* the roll: a note above / below the window, on the steps it sounds */
            for (c = 0; c < 16; c++)
                if (k0 + c < len && (c == k || eng_note_through(ws[j], (uint32_t)(k0 + c), (uint32_t)len)))
                    mark |= 1u << (c + (pn < lo ? 16 : 0));
        for (r = 0; r < ENG_DRUM_ROWS; r++)
            if (((ws[j] >> 12) & 127u) == note[r]) {
                if (k >= 0 && k < 16 && cell[r][k] <= 1u)
                    cell[r][k] = ws[j];
                else if (k >= 0 && k < 16 && ENG_IS_TIME(ws[j]) && !((cell[r][k] ^ ws[j]) & 0x7F03Fu) && !eng_note_drone(cell[r][k]))
                    tim[r][k] = (uint8_t)(ENG_TIME_RATCHET(ws[j]) == ENG_HITS_FLAM ? GRID_FLAM :
                                          (ENG_TIME_RATCHET(ws[j]) - 1u) * 3u + (ENG_TIME_MICRO(ws[j]) < 0 ? 1u : ENG_TIME_MICRO(ws[j]) > 0 ? 2u : 0u));
                for (c = 0; c < 16; c++)         /* (the steps it goes on through, across the loop point too: #384) */
                    if (!cell[r][c] && eng_note_through(ws[j], (uint32_t)(k0 + c), (uint32_t)len))
                        cell[r][c] = 1u;
            }
    }
    if (!ctl_modern)                             /* (MODERN: the header's pattern and its dashes say it, H-A) */
        seq_grid_line(0, 26, info, C_FG, 224);
    {                                            /* the steps with P-locks (#524): bit i; and those with a hit shown */
        uint32_t lp = seq_lock_pat(mod);
        for (i = 0; i < 16u; i++)
            if (k0 + (int)i < len && eng_locks_step((uint32_t)mod, lp, (uint32_t)(k0 + (int)i)))
                locked |= 1u << i;
        for (r = 0; r < ENG_DRUM_ROWS; r++)
            for (i = 0; i < 16u; i++)
                if (cell[r][i] > 1u)
                    hit |= 1u << i;
    }
    hush = ctl_modern && map < 0 && !nn && !sr_on && !seq_rec && !hand_on();   /* MODERN: the empty roll says where notes
                                                 * come from, where its cells would be, until it has a note, step record
                                                 * starts, a take records or a step is selected (the owner, 2026-12-20,
                                                 * D-2043) */
    if (hush != (seq_grid_cell[0][0] == GRID_HUSH)) {
        if (!hush)                               /* (gone: the words' band, the cells painted whole over it next) */
            lcd_fill(GRID_X, GRID_Y + 56u, 240u - GRID_X, 38u, C_BG);
        else {
            lcd_fill(GRID_X, GRID_Y, 240u - GRID_X, GRID_TICK_Y - GRID_Y, C_BG);
            text_bc(&FONT_M, GRID_X, GRID_Y + 56u, "PRESS REC", C_DIM, C_BG, 240u - GRID_X, TA_CENTER);
            text_bc(&FONT_M, GRID_X, GRID_Y + 76u, "TO WRITE NOTES", C_DIM, C_BG, 240u - GRID_X, TA_CENTER);
        }
        for (r = 0; r < ENG_DRUM_ROWS; r++)
            for (i = 0; i < 16u; i++)
                seq_grid_cell[r][i] = (uint16_t)(hush ? GRID_HUSH : GRID_NONE);
    }
    for (r = 0; r < ENG_DRUM_ROWS; r++) {
        int tint = map < 0 && note[r] % 12u == 0u, rm = (map >= 0 && eng_steps_row_muted((uint32_t)mod, note[r]))
                                                       || (ctl_modern && eng_steps_muted((uint32_t)mod));   /* (MODERN: a muted
                                                  * track's row names grey too, the feedback audit) */
        int of = seq_grid_off(map, r);
        if (!seq_grid_ok || ((int)r == seq_grid_row) != (r == seq_row) || lo != seq_grid_lo || (seq_grid_rm >> r & 1u) != (uint32_t)rm
            || (seq_grid_of >> r & 1u) != (uint32_t)of) {
            seq_grid_name(map, r, rm);
            seq_grid_rm = (uint8_t)(rm ? seq_grid_rm | 1u << r : seq_grid_rm & ~(1u << r));
            seq_grid_of = (uint8_t)(of ? seq_grid_of | 1u << r : seq_grid_of & ~(1u << r));
        }
        for (i = 0; i < 16u; i++) {
            uint32_t s = seq_grid_state(cell[r][i], k0 + (int)i, len, pos, tint, (sr_on || ctl_modern) && k0 + (int)i == sr_k);
            if ((locked >> i & 1u) && s != GRID_PAST && s != GRID_TIE && (hit >> i & 1u ? cell[r][i] > 1u : r == seq_row))
                s |= GRID_LOCK;                  /* (on the step's hits; a step without one: the selected row's cell) */
            if (s != GRID_PAST && cell[r][i] > 1u && eng_note_drone(cell[r][i]))
                s |= GRID_DRONE;
            if (s != GRID_PAST && cell[r][i] > 1u && ((cell[r][i] >> 26) & 31u) == ENG_NOTE_COND)
                s |= GRID_COND;
            if (s != GRID_PAST && cell[r][i] > 1u)
                s |= (uint32_t)tim[r][i] << GRID_TIME_SHIFT;
            if (s != seq_grid_cell[r][i] && !hush) {
                seq_grid_paint(r, i, s, seq_grid_cell[r][i]);
                seq_grid_cell[r][i] = (uint16_t)s;
            }
        }
    }
    {                                            /* MODERN: the held cell framed, a dotted frame where its note came from */
        int k = vp_k(), hk = -1, fk = -1;
        if (ctl_modern && k >= k0 && k < k0 + 16 && !hush)
            hk = map < 0 ? GRID_COLUMN + k - k0 : (int)seq_row * 16 + k - k0;
        if (ctl_modern && hk >= 0 && vp_from >= k0 && vp_from < k0 + 16 && vp_from != k)
            fk = (map < 0 && !vp_pitches() ? GRID_COLUMN : (int)seq_row * 16) + vp_from - k0;
        if (hk != seq_grid_hf || fk != seq_grid_ff) {
            seq_grid_reframe(hk, fk);
            seq_grid_hf = (int16_t)hk;
            seq_grid_ff = (int16_t)fk;
        }
    }
    seq_grid_row = (int8_t)seq_row;
    seq_grid_lo = (uint8_t)lo;
    if (mark != seq_grid_mark || remark) {       /* the markers: only the columns that changed */
        for (i = 0; i < 32u; i++)
            if (((mark ^ seq_grid_mark) >> i & 1u) || remark)
                seq_grid_mark_paint(i & 15u, i >= 16u, (int)(mark >> i & 1u));
        seq_grid_mark = mark;
    }
    tick = pos >= k0 && pos < k0 + 16 ? pos - k0 : -1;
    if (tick != seq_grid_tick) {                 /* the playhead's tick: off the old column, onto the new */
        if (seq_grid_tick >= 0)
            lcd_fill(seq_grid_x((uint32_t)seq_grid_tick), GRID_TICK_Y, GRID_CW, 3, C_BG);
        if (tick >= 0)
            lcd_fill(seq_grid_x((uint32_t)tick), GRID_TICK_Y, GRID_CW, 3, C_ACC);
        seq_grid_tick = (int8_t)tick;
    }
    grid_cur_tick((sr_on || ctl_modern) && sr_k >= k0 && sr_k < k0 + 16 ? sr_k - k0 : -1);
    seq_shown_pos = (int8_t)pos;
    if (ctl_modern) {
        seq_band(mod);
        if (sr_on)
            (void)seq_map();                     /* keep the row list refreshed as in the step record hint below */
    } else {
        char line[64], *p, *q;
        p = put_int(put(line, "TRACK "), (int32_t)seq_trk + 1);
        *p++ = '/';
        p = put_int(p, eng_steps_count());
        if (seq_armed_trk() == (int)seq_trk)    /* the track line's marks: ARMED (#179), MUTED */
            p = put(p, "  ARMED");
        if (eng_steps_muted((uint32_t)mod))
            p = put(p, "  MUTED");
        /* the hints where they fit (#231; the track shown is armed: #395; step record's, #532) */
        q = put_ab(p, "  ", sr_on ? HINT(ROW_SR_ACCENT) : HINT(ROW_TRACK));
        put_ab0(q, "  ", !sr_on ? HINT(ROW_CLEAR) : seq_map() >= 0 && drum_key_row(seq_rl_n, 9) >= 0 ? HINT(ROW_SR_BACK_SEL)
            : HINT(ROW_SR_BACK));                /* (black key 10 a drum row: SEL + black key 10 the step back) */
        if (text_w(&FONT_S, line, -1) > 224u)
            *q = 0;
        if (text_w(&FONT_S, line, -1) > 224u)
            *p = 0;
        seq_grid_line(1, 202, line, C_DIM, 224);
    }
    /* CLASSIC's hint line (FONT_S, at most 228 px: export-defs checks it), in the controls table's words (controls.ts
     * HINTS, #553): a step held, its knobs; a patch with no notes in any pattern while the store holds an entry, how to
     * fill it (#1202 G8: before the roll's, not before step record's, a live take's or a held step's); a track of more
     * than 16 steps, OCT's pages (#490); else SEL's SONG page. MODERN has none: the controls sheet teaches (D-1942) */
    if (!ctl_modern) {
        const char *hint;
        if (sr_on)
            hint = map >= 0 ? HINT_STEP_RECORD : sr_preview ? HINT_STEP_ROLL : HINT_STEP_SILENT;
        else if (seq_play_keys() && (seq_kbd() || seq_held >= 0 || !seq_patch_empty()))
            hint = seq_kbd() ? HINT_LIVE : HINT_ROLL;
        else if (seq_held >= 0)
            hint = HINT_HELD_DRUM;
        else if (map >= 0 && seq_rec && seq_mod_armed(mod))
            hint = len > 16 ? HINT_DRUM_REC_LONG : HINT_DRUM_REC;
        else if (seq_patch_empty())
            hint = HINT_EMPTY;
        else if (map >= 0)
            hint = len > 16 ? HINT_DRUM_LONG : HINT_DRUM;
        else
            hint = HINT_ROLL;
        seq_grid_line(2, 222u, hint, C_HINT, 228);
    }
    seq_foot_due |= (uint8_t)full;               /* (its ground went over the footer: ui.c view_draw, seq_frame) */
    seq_grid_ok = 1;
}

/* the page: the info line (y 26: the page's steps of the track's length, its rate and swing when not straight; in step
 * record on the roll the cursor's step's notes, sr_info), then the grid (seq_grid_draw, above) */
static __attribute__((noinline)) void seq_draw(int full)
{
    char line[64], *p;                           /* (sr_info: 57 characters at most) */
    int mod = seq_module(), map = seq_map();
    int32_t len;
    seq_clamp();
    if (seq_br_at) {                             /* the stored patterns' browser instead of the grid */
        if (seq_br_draw(full))
            return;
        full = 1;                                /* (it closed: the grid over it) */
    }
    if (mod < 0) {
        seq_grid_ok = 0;
        if (full) {
            lcd_fill(0, bar_h(), 240, 240u - bar_h(), C_BG);   /* (MODERN: the owner's words, no hint line, D-1971) */
            text_bc(&FONT_M, 10, 56, ctl_modern ? "Patch has no SEQ" : "This patch has no Steps module.", C_FG, C_BG, 224, TA_LEFT);
            text_bc(&FONT_S, 10, 80, ctl_modern && !editor_live() ? MSG_TRACK_BTN " + black key: add track" : "Add one in the editor.",
                    C_DIM, C_BG, 224, TA_LEFT);
            if (!ctl_modern)
                text_bc(&FONT_S, 10, 222, HINT_NO_TRACK, C_HINT, C_BG, 224, TA_LEFT);
        }
        return;
    }
    if (map < 0)
        seq_roll_aim(mod);
    if (ctl_modern) {                            /* the header and knob row replace the info line, even in step record */
        seq_grid_draw(full, mod, map, 0);
        return;
    }
    if (sr_on && map < 0) {                      /* step record on the roll: the cursor's step's notes (D-1577) */
        sr_info(mod, line);
        seq_grid_draw(full, mod, map, line);
        return;
    }
    len = seq_len(mod);
    p = put_int(line, seq_pg * 16 + 1);          /* 1-16 OF 32  RATE 1/16  SW 66% */
    *p++ = '-';
    p = put_int(p, seq_pg * 16 + 16 < len ? seq_pg * 16 + 16 : len);
    p = put(p, " OF ");
    p = put_int(p, len);
    p = put(p, "  RATE ");
    {                                            /* (the pattern's own rate and swing, else the track's) */
        uint32_t b = (uint32_t)eng_pattern_rt((uint32_t)mod, (uint32_t)eng_pattern_slice((uint32_t)mod));
        int32_t sw = b >> 4 != 15u ? (int32_t)ENG_SWING_PCT(b >> 4) : (eng_get_param((uint32_t)mod, STEPS_P_SWING) + 32768) >> 16;
        p = put_param(p, &DEFS[T_STEPS], STEPS_P_RATE, (b & 15u) != 15u ? (int32_t)(b & 15u) << 16 : eng_get_param((uint32_t)mod, STEPS_P_RATE));
        if (sw > 50) {                           /* (and the SWING NOTE it plays, #1930: SW 68% 8THS) */
            p = put(p, "  SW ");
            p = put_int(p, sw);
            p = put_ab(p, "% ", eng_swing8((uint32_t)mod, (uint32_t)eng_pattern_slice((uint32_t)mod)) ? MSG_8THS : MSG_16THS);
        }
    }
    *p = 0;
    seq_grid_draw(full, mod, map, line);
}

/* ---- the SONG page (#375; the owner, 2026-10-27: D-541, D-544): SEL tapped on the SEQ page. A song's entries, one a row
 * (03  P12  +5  X4: its number, pattern, shift, repeat count past 1), an END row after the last; the patch plays its songs
 * or its selected pattern.
 *   SELECT          the cursor (an entry, or END)
 *   K1              the entry's pattern; on END: adds an entry (the selected pattern, no shift); FX held: a copy of the
 *                   entry inserted before it
 *   K2              the entry's shift, -12..+12 semitones (a track that plays a Drum map is never shifted)
 *   K3              the entry's repeat count, x1, x2, x4, x8 (D-1566)
 *   K4              right: the song plays (from the switch, its first entry), left: the pattern again
 *   ALGO            the song, 1..8 (while one plays, that one plays)
 *   LFO             while the song shown plays: the cursor's entry plays next, from the switch (where the longest
 *                   track's pass ends, #1899); on the entry cued: the cue goes
 *   SEQ held + REC  deletes the entry, asked first (REC again within 3 s), as the track clear
 *   PRESET          the pattern, as on the SEQ page
 *   SEL / HOME      back to the SEQ page
 * The entry the selected track plays is marked (a coral triangle and number, #582; stopped: none, the bar says SONG n
 * STOPPED), and the bar names the entry cued (SONG 1 PLAYS, NEXT 05); only the rows that changed are redrawn. Edits go
 * into the running patch (SAVE keeps them) and to the editor (SONG_NOW, PATTERN_NOW). */
#define SONG_ROWS 8u
#define SONG_Y 44u
#define SONG_RH 19u
static uint8_t song_sel;                /* the song shown (0..ENG_SONGS - 1) */
static uint8_t song_cur, song_top;      /* the cursor (an entry, or the song's length: END), the first row shown (MODERN:
                                         * song_cur, the entry PLAY starts from, in the dotted frame, 0 the first: D-1983) */
/* LEGACY: cache the values that determine each line, not 48 bytes of formatted text per line. */
static uint32_t song_drawn[SONG_ROWS + 3u] UI_POOL;
static uint8_t song_ok;                 /* the page is on the LCD as last drawn */
static int16_t song_shown_play = -2;    /* the entry playing as drawn */
static int16_t song_shown_run = -1;     /* the transport and the entry cued as the bar last said them (song_bar_key) */
                                        /* song_del_at: SEQ held + REC: fm1_ms | 1 of the press that asked, 0 none */
static uint8_t song_del_k;              /* ... the entry it asked for (MODERN: the song, SEQ + REC clearing it) */
/* MODERN's SONG: rows select patterns, columns address entries. */
static uint8_t song_row;                /* the selected row: a pattern (0..63); the grid shows the eight it is among */
static uint8_t song_cx, song_pg;        /* the cursor, a place (ALGO, one a click, D-1998); the 16 entries on screen, its
                                         * (song_to) */
static int8_t song_held = -1;           /* the entry whose white key is down (the knob row's while it is), -1 none */
static uint8_t song_hkey;               /* .. that key */
static uint8_t song_used;               /* .. a knob turned meanwhile: its release switches nothing */
static uint8_t song_pen;                /* the first empty column's TIMES, in the pattern byte's top bits */
static int8_t song_pen_sh;              /* .. its SHIFT */
#define SONG_UNDO_HELD 0x1000u          /* one white key held across several knob edits */
#define SONG_UNDO_SAVE 0x0800u          /* one SAVE hold across several entry copies */
#define SONG_UNDO_KEYS 0x4000u          /* song_undo's key for the white keys' switches: one after another, one undo */
#define SONG_UNDO_TAKE 0x2000u          /* .. for a take's entries (song_take_add): the whole take one undo */
static uint8_t song_rec0;               /* a take (song_rec): the song's length when it began (ENG_SONG_LEN: another patch) */
static uint8_t song_seen;               /* .. the passes counted (eng_song_passes) as it last saw them */
static uint8_t song_mark;               /* song_cur, the entry PLAY starts from, is framed even when it is the first (a take
                                         * PLAY ended: its first entry); the start uses it up */
static uint32_t song_tgen;              /* .. the patch it began in (eng_generation) */

static int song_len(void) { return eng_song_len(song_sel); }
/* MODERN's SONG: the cursor on place k, its 16 on screen (D-1998) */
static void song_to(int k)
{
    song_cx = (uint8_t)k;
    song_pg = (uint8_t)(k / 16);
}
static int song_key(uint32_t n, int side);
/* the entry the selected track plays in the song shown, -1 when that song does not play or the transport is stopped
 * (#582: stopped, no marker) */
static int song_playing(void)
{
    int mod = seq_module();
    return mod >= 0 && eng_song() == song_sel + 1 && eng_transport_running() ? eng_song_entry((uint32_t)mod) : -1;
}
/* PLAY on the SONG page (#596, panel.c play_toggle): where the start plays from, as the Song Position it sends (sixteenths
 * from the song's top, at most 16383): the cursor's entry's start on the selected track, while the song shown is the one
 * that plays (K4) and the cursor is on an entry after the first; else 0, the top (Start). MODERN: the entry in the dotted
 * frame (song_cue_key), which the start uses up */
static uint32_t song_play_spp(void)
{
    int mod = seq_module(), t;
    song_mark = 0;
    if (page != PAGE_SONG || mod < 0 || eng_song() != song_sel + 1 || !song_cur || song_cur >= song_len())
        return 0;
    t = eng_song_ticks(song_sel, song_cur);
    if (ctl_modern)                              /* (MODERN: the start uses the mark up, D-1983) */
        song_cur = 0;
    return t <= 0 ? 0u : (uint32_t)t / 6u < 16383u ? (uint32_t)t / 6u : 16383u;
}
/* MODERN's SONG page: STEPS' grid one level up. A row per pattern, eight at a time (the
 * eight the selected row is among: song_bank), a column per entry, 16 a page (white key n is column n, as on STEPS), every
 * place to the 64th. An entry is a hit on its pattern's row, cut as a ratchet's hit for 2 and 4 times, a comb for 8, with
 * the lilac foot of a shift (left: down, right: up). The selected row's name is coral; an entry held or in hand has STEPS'
 * frame; the entry playing has the playhead's lit column and a coral tick as long as the passes it has begun; an entry
 * cued, or stopped the one PLAY starts from, STEPS' dotted frame. Beside the names: a coral mark, the
 * pattern playing; a dotted one, the pattern queued. Entries on patterns off the eight: the roll's markers. A pattern no
 * track has: its name dim. The cells are STEPS' (seq_grid_cell: the two pages are never on screen together) */
#define SONG_COMB GRID_LOCK             /* a song cell's code: its entry plays 8 times (a comb: 8 cuts do not fit 10 px) */
static uint8_t song_bank = 0xFFu;       /* the first of the eight patterns the grid shows, as drawn (0xFF none) */
static uint8_t song_has;                /* .. the rows whose pattern a track has, as drawn (bit r) */
static uint8_t song_rows = 0xFFu;       /* .. the rows marked: playing | queued << 4 (8: none) */
static uint8_t song_tw = 0xFFu;         /* .. the playhead's tick: its coral part, px */
static uint32_t song_shown_sig;         /* .. what plays, its pass, the cue and the queue as drawn (song_sig) */
static uint16_t song_undo_key;          /* the last edit's group: a knob and entry, or SONG_UNDO_* */
/* the page about to open (panel.c, SEL tapped on the SEQ page): the song playing, else the last one shown */
static void song_prep(void)
{
    if (eng_song())
        song_sel = (uint8_t)(eng_song() - 1);
    song_cur = song_top = 0;
    song_del_at = 0;
    song_ok = 0;
    song_bank = 0xFFu;
    song_undo_key = 0;
    song_cx = song_pg = song_mark = 0;
    song_hand = song_held = -1;
    song_row = (uint8_t)(eng_pattern() < 0 ? 0 : eng_pattern());
}
/* the song's entries changed: into the running binary and to the editor */
static void song_sync(void)
{
    m1_patch_patterns();
    m1_song_now(song_sel);
}
/* MODERN: EDIT + OCT- undoes one group. A zero key starts an edit of its own. song_done after it. */
static void song_undo(uint32_t key)
{
    eng_undo_song_begin(key && key == song_undo_key && eng_undo_song() == song_sel && eng_undo_state() == ENG_UNDO_UNDO);
    song_undo_key = (uint16_t)key;
}
static void song_done(int changed)
{
    eng_undo_end();
    if (changed)
        song_sync();
    ui_rows();
}
/* MODERN's SONG: the eight patterns the grid shows, those the selected row is among */
static uint32_t song_bank_now(void) { return song_row & 56u; }
/* the pattern store (#901, patlink.c) on the SEQ page: the selected pattern kept as a copy in it (FX held + SAVE, #1202
 * P1: a new entry no patch links, which nothing frees), or its entries loaded into the selected pattern one by one (SEL
 * held + PRESET). SEL's release then opens nothing (as after the pen) */
static uint16_t seq_pl_at;              /* the stored entry the last load took (pl_step goes on from it), 0 none */
static const char *const SEQ_PL_KEPT[] = { "PATTERN STORE FULL", "PATTERN NOT SAVED", "", "KEPT AS: " };   /* (pl_keep + 2) */
static int seq_pl_pattern(void)
{
    seq_pen_ms = fm1_ms | 1u;
    if (eng_pattern() < 0 || !eng_steps_count()) {
        ui_msg("NO STEPS MODULE", 1000);
        return -1;
    }
    return eng_pattern();
}
static void seq_pattern_keep(void)
{
    char got[PT_NAME + 1u], m[40], *q;
    int p = seq_pl_pattern(), rc;
    if (p < 0)
        return;
    rc = pl_keep((uint32_t)p, got);
    q = put(m, pt_on ? SEQ_PL_KEPT[rc + 2] : MSG_NO_PATTERN_STORE);
    if (rc > 0)
        q = put(q, got);
    q[0] = 0;
    ui_msg(m, 1500);
    ui_rows();
}
/* the bar after stored entry `got` loaded into pattern p (pl_load_entry's rc) */
static void seq_pl_said(int p, int rc, const char *got)
{
    char m[40], *q;
    seq_held = -1;
    q = rc == 1 ? m : put(put_int(put(m, "P"), p + 1), ": ");
    q = put(q, rc ? SEQ_PL_LOADED[rc + 2] : got);
    q[0] = 0;
    ui_msg(m, 1500);
    ui_rows();          /* (the cells of the pattern loaded) */
}
static void seq_pattern_load(int32_t d)
{
    char got[PT_NAME + 1u];
    int p = seq_pl_pattern();
    if (p < 0)
        return;
    if (!seq_pl_at)
        seq_pl_at = (uint16_t)pl_link((uint32_t)p);
    for (; d; d += d > 0 ? -1 : 1)
        seq_pl_at = (uint16_t)pl_step(seq_pl_at, d);
    seq_pl_said(p, pl_load_entry((uint32_t)p, seq_pl_at, got), got);
}

/* the stored patterns' browser (#1202 G8): SEQ held + SEL on the SEQ page opens it (no store: NO PATTERN STORE; an empty
 * one: NO STORED PATTERNS). The page shows the store's entries in the store's order (pl_step: by id) instead of the grid,
 * from the one the selected pattern links (else the first): the pattern it loads into and the cursor's place (LOAD INTO
 * P03  3/12), then a row an entry, as the store names it (KEPT after a kept copy), the cursor's row highlighted, eight
 * rows a page. PRESET moves the cursor (round), SEL loads its entry into the selected pattern (pl_load_entry: patterns 2..64
 * link it, pattern 1 copies it; the bar as SEL held + PRESET's: P03: NAME, PATCH FULL, LOCKS LEFT OUT: OTHER LAYOUT), HOME
 * closes it without loading. Any other button, a key or another knob closes it without loading and then does its own job
 * (panel.c), as do leaving the page and another patch. The releases of the buttons it took do nothing */
static void seq_br_close(void)
{
    if (!seq_br_at)
        return;
    seq_br_at = seq_br_shown = 0;
    ui_dirty = 2;
}
static void seq_br_open(void)
{
    pt_info_t in;
    int p = seq_pl_pattern();
    uint32_t id;
    if (p < 0)
        return;
    if (!pt_on) {
        seq_msg_due = MSG_NO_PATTERN_STORE;
        return;
    }
    id = pl_link((uint32_t)p);
    if (!id || id > PT_ID_MAX || pt_stat(id, &in))
        id = pl_step(0, 1);
    if (!id) {
        seq_msg_due = MSG_NO_STORED_PATTERNS;
        seq_msg_ms = 1500;
        return;
    }
    sr_stop();
    seq_held = -1;
    seq_br_at = (uint16_t)id;
    seq_br_shown = 0;
    seq_br_gen = (uint8_t)pages_gen();
    ui_dirty = 2;
}
static void seq_br_step(int32_t d)
{
    for (; d && seq_br_at; d += d > 0 ? -1 : 1)
        seq_br_at = (uint16_t)pl_step(seq_br_at, d);
    ui_rows();
}
static void seq_br_load(void)
{
    char got[PT_NAME + 1u];
    uint32_t id = seq_br_at;
    int p;
    seq_br_close();
    if (!id || (p = seq_pl_pattern()) < 0)
        return;
    seq_pl_at = (uint16_t)id;                    /* (SEL held + PRESET goes on from it) */
    seq_pl_said(p, pl_load_entry((uint32_t)p, id, got), got);
}
/* the browser on the SEQ page (seq_draw): whole, or nothing when the cursor is as drawn. 0: it closed (another patch, the
 * store emptied) */
static int seq_br_draw(int full)
{
    char t[48], *q;
    pt_info_t in;
    pt_hdr_t h;
    uint32_t loc, n = 0, k = 0, row, id;
    int p = eng_pattern();
    if (seq_br_gen != (uint8_t)pages_gen() || p < 0 || !pt_on
        || (pt_stat(seq_br_at, &in) && !(seq_br_at = (uint16_t)pl_step(seq_br_at, 1)))) {
        seq_br_at = seq_br_shown = 0;
        return 0;
    }
    if (!full && seq_br_shown == seq_br_at)
        return 1;
    if (full || !seq_br_shown)
        lcd_fill(0, BAR_H, 240, 240u - BAR_H, C_BG);
    pt_ensure();
    for (loc = 0; !pt_iter(&loc, &h); loc += pt_size(h.len))   /* (the entries, and those before the cursor: one walk) */
        if (PT_LIVE(h.magic)) {
            n++;
            k += h.id < seq_br_at;
        }
    q = put2(put(t, MSG_BR_INTO), p + 1);
    q = put_int(put(q, "  "), (int32_t)k + 1);
    q = put_int(put(q, "/"), (int32_t)n);
    q[0] = 0;
    text_bc(&FONT_S, 8, 26, t, C_FG, C_BG, 224, TA_LEFT);
    for (id = seq_br_at, row = k % SONG_ROWS; row && id; row--)   /* (the page's first entry) */
        id = pl_before(id);
    for (row = 0; row < SONG_ROWS; row++, id = id ? pl_after(id) : 0u) {
        uint32_t y = SONG_Y + SONG_RH * row;
        if (!id || pt_stat(id, &in)) {
            lcd_fill(0, y, 240, SONG_RH, C_BG);
            continue;
        }
        q = put(t, in.name);
        if (in.kept)
            q = put(q, MSG_BR_KEPT);
        q[0] = 0;
        text_bc(&FONT_S, 8, y, t, id == seq_br_at ? C_BG : C_FG, id == seq_br_at ? C_ACC : C_BG, 224, TA_LEFT);
    }
    text_bc(&FONT_S, 8, 222, HINT(BROWSE), C_HINT, C_BG, 228, TA_LEFT);
    seq_br_shown = seq_br_at;
    seq_grid_ok = 0;                             /* (the grid is not on the LCD) */
    return 1;
}
/* the patch's pattern p (0..63): running, every track takes it where the longest track's pass ends, else at once; a song
 * playing is left then (MODERN). Said in the bar: PATTERN 03, NEXT while it waits (MODERN: said again when it starts,
 * seq_pat_wait), COPY OF 01 where the track has not got it. MODERN: a track that has not got p plays the pattern in view,
 * the one its grid shows, and takes p at once (eng_pattern_set_view, D-1990): COPY OF 03 */
static void seq_pattern_to(int p)
{
    char m[32], *q;
    int mod, nx;
    if (ctl_modern)
        eng_pattern_set_view((uint32_t)p);
    else
        eng_pattern_set((uint32_t)p);
    if (ctl_modern && eng_song())               /* (MODERN: SEQ + a black key on STEPS or TRACKS leaves the song at the end of
                                                 * the pass) */
        eng_song_set(0);
    m1_patch_patterns();
    m1_pattern_now();
    mod = seq_module();
    nx = eng_transport_running() && (mod < 0 || eng_pattern_queued((uint32_t)mod) >= 0);
    if (ctl_modern)
        seq_pat_wait = (uint8_t)(nx ? p + 1 : 0);
    q = put(put2(put(m, "PATTERN "), p + 1), !ctl_modern && eng_song() ? " (SONG PLAYS)" : nx ? " NEXT" : "");
    if (ctl_modern && p > 0 && mod >= 0 && !eng_pattern_has((uint32_t)mod, (uint32_t)p))
        q = put2(put(q, ": COPY OF "), eng_pattern_slice((uint32_t)mod) + 1);   /* (the pattern in view; while a song plays,
                                                 * the one in view at the switch, D-1990) */
    else if (!eng_song() && p > 0 && mod >= 0 && !eng_pattern_has((uint32_t)mod, (uint32_t)p))
        q = put(q, ": COPY OF 01");             /* (#582: a pattern the track has not got plays its pattern 1, and an edit
                                                 * makes it from that first) */
    q[0] = 0;
    ui_msg(m, 1000);
    ui_rows();
}
/* PRESET on the SEQ or SONG page (CLASSIC): the patch's pattern, d patterns on (SEL held on the SEQ page with the store
 * on: a stored pattern into it) */
static void seq_pattern_step(int32_t d)
{
    int p = eng_pattern(), b = p;
    if (page == PAGE_SEQ && pt_on && (panel_held >> BTN_PEN & 1u)) {
        seq_pattern_load(d);
        return;
    }
    if (p < 0 || !eng_steps_count()) {
        ui_msg("NO STEPS MODULE", 1000);
        return;
    }
    p = clampi(b + d, 0, ENG_PATTERNS - 1);
    if (p != b)
        seq_pattern_to(p);
}
/* Only a held or selected entry gets a frame and takes over the header. The cursor alone never selects a copy source. */
static int song_target(void)
{
    int t = song_held >= 0 ? song_held : song_hand;
    return t < song_len() ? t : -1;
}
/* The knobs and their readouts follow the held or selected entry, else the cursor. A take owns its entries. */
static int song_knob_entry(void)
{
    if (song_held >= 0 || song_hand >= 0)
        return song_target();
    return !song_rec && song_cx < song_len() ? song_cx : -1;
}
static void song_knobs_m(const int32_t *st, int n)
{
    int t = song_knob_entry(), e, w, to, d, x;
    if (st[5])
        knob_say(t >= 0 ? MSG_ENTRY_BARS_M : MSG_BARS_M);
    if (song_hand >= 0 && t >= 0) {
        if (st[0]) {                             /* SELECT walks a selection, not a bare cursor */
            t = clampi(t + st[0], 0, n - 1);
            song_hand = (int8_t)t;
            song_to(t);
        }
    } else if (song_held < 0) {
        int prepare = !song_rec && song_cx == n;
        song_row = (uint8_t)clampi((int32_t)song_row + st[0] + (prepare ? st[2] : 0), 0, ENG_PATTERNS - 1);
        if (prepare) {                          /* first empty column: prepare, never write */
            song_pen_sh = (int8_t)clampi(song_pen_sh + st[3], -ENG_SHIFT_MAX, ENG_SHIFT_MAX);
            song_pen = (uint8_t)(clampi((song_pen >> 6) + st[4], 0, 3) << 6);
        }
    }
    if (t >= 0 && (st[2] | st[3] | st[4]) && !pal_refuse()) {
        e = eng_song_get(song_sel, (uint32_t)t);
        w = (e & 63) | clampi(((e >> 6) & 3) + st[4], 0, 3) << 6
            | (clampi((int8_t)(e >> 8) + st[3], -ENG_SHIFT_MAX, ENG_SHIFT_MAX) & 0xFF) << 8;
        to = clampi(t + st[2], 0, n - 1);
        if (w != e || to != t) {
            uint32_t group = song_held >= 0 ? SONG_UNDO_HELD : (st[2] ? 1u : st[3] ? 2u : 3u) << 8;
            song_undo(group | (uint32_t)t);
            for (d = to > t ? 1 : -1; t != to; t += d) {   /* slide each neighbour once, then put the moving entry back */
                x = eng_song_get(song_sel, (uint32_t)(t + d));
                (void)eng_song_put(song_sel, (uint32_t)t, (uint32_t)x & 0xFFu, (int8_t)(x >> 8));
            }
            (void)eng_song_put(song_sel, (uint32_t)t, (uint32_t)w & 0xFFu, (int8_t)(w >> 8));
            song_undo_key = (uint16_t)(group | (uint32_t)t);
            if (song_held >= 0)
                song_held = (int8_t)t;
            else if (song_hand >= 0)
                song_hand = (int8_t)t;
            if (st[2])
                song_to(t);
            song_done(1);
        }
    }
    if (st[1]) {                                 /* ALGO: the cursor a place a click, round the places to one after the
                                                  * last (the 64th: the last) */
        n = n < (int)ENG_SONG_LEN ? n + 1 : n;
        song_to((song_cx + n * 8 + st[1]) % n);
    }
    ui_rows();
}
/* the knobs on the SONG page (panel.c panel_encoders): st[0..6] = SELECT, ALGO, K1..K4, PRESET */
static void song_knobs(int32_t *st)
{
    int n = song_len(), changed = 0, e;
    if (ctl_modern) {
        song_knobs_m(st, n);
        return;
    }
    if ((st[2] | st[3] | st[4] | st[5] | st[6] | (eng_song() ? st[1] : 0)) && pal_refuse())
        st[1] = st[2] = st[3] = st[4] = st[5] = st[6] = 0;
    if (st[1]) {                                 /* ALGO: the song (while one plays, this one) */
        song_sel = (uint8_t)(((int32_t)song_sel + ENG_SONGS * 8 + st[1]) % ENG_SONGS);
        song_cur = song_top = 0;
        if (eng_song() && eng_song() != song_sel + 1) {
            eng_song_set(song_sel + 1u);
            m1_patch_patterns();
            m1_pattern_now();
        }
        n = song_len();
        header_draw();
    }
    if (st[0])
        song_cur = (uint8_t)clampi((int32_t)song_cur + st[0], 0, n);
    if (st[2]) {
        if (song_cur >= n) {                     /* END: a new entry, the selected pattern (#582: as PRESET picked it; it
                                                  * was the last entry's) */
            if (n < ENG_SONG_LEN && !eng_song_put(song_sel, (uint32_t)n, (uint32_t)eng_pattern(), 0))
                changed = 1;
            else if (n >= ENG_SONG_LEN)
                ui_msg("SONG FULL: 64 ENTRIES", 1000);
        } else if (panel_held >> BTN_ACC & 1u) { /* FX held: a copy before it (the 303's INS) */
            if (!eng_song_insert(song_sel, song_cur))
                changed = 1;
            else
                ui_msg("SONG FULL: 64 ENTRIES", 1000);
        } else {
            e = eng_song_get(song_sel, song_cur);
            changed = !eng_song_put(song_sel, song_cur, (uint32_t)clampi((e & 63) + st[2], 0, ENG_PATTERNS - 1) | (e & 0xC0), (int8_t)(e >> 8));
        }
    }
    if ((st[3] || st[4]) && song_cur < song_len()) {   /* K2: the shift; K3: the repeat count (x1, x2, x4, x8: D-1566) */
        e = eng_song_get(song_sel, song_cur);
        changed |= !eng_song_put(song_sel, song_cur, (uint32_t)(e & 63) | (uint32_t)clampi(((e >> 6) & 3) + (st[4] > 0) - (st[4] < 0), 0, 3) << 6,
                                 clampi((int8_t)(e >> 8) + st[3], -ENG_SHIFT_MAX, ENG_SHIFT_MAX));
    }
    if (st[5]) {                                 /* K4: the song plays (right) or the pattern (left) */
        uint32_t want = st[5] > 0 ? song_sel + 1u : 0u;
        if ((int)want != eng_song()) {
            eng_song_set(want);
            m1_patch_patterns();
            m1_pattern_now();
            if (!ctl_modern)                     /* (MODERN: SONG or SONG OFF in the header, D-1976) */
                ui_msg(want ? "SONG PLAYS" : "PATTERN PLAYS", 1000);
            header_draw();
        }
    }
    if (st[6])
        seq_pattern_step(st[6]);
    if (changed)
        song_sync();
    ui_rows();
}
/* MODERN's SONG, the keys alone, STEPS' drum grid one level up (the owner, 2026-12-18, D-1982): black key n picks row n, a
 * pattern of the eight shown, and changes nothing in the song. White key n, entry n of the 16 on screen, is held as a step
 * is: while it is down the knob row is its entry's; let go with no knob turned, it switches (song_key_up) */
static void song_white(uint32_t n)
{
    int k = song_key(n, 0);
    if (seq_white(n) < 0 || song_rec)            /* (in a take a white key does nothing, D-1995) */
        return;
    song_hand = -1;                              /* (a white key held takes over from the entry in hand, as on STEPS) */
    song_held = (int8_t)k;
    song_hkey = (uint8_t)n;
    song_used = 0;
    if (song_undo_key & SONG_UNDO_HELD)
        song_undo_key = 0;
    ui_rows();
}
static void song_black(uint32_t n)
{
    int b = seq_black(n);
    uint32_t p = song_bank_now() + (uint32_t)b;
    if (b < 0 || b >= (int)ENG_DRUM_ROWS || p >= ENG_PATTERNS)
        return;
    song_row = (uint8_t)p;
    if (song_rec) {                              /* (a take: its pattern plays next, where the longest track's pass ends;
                                                  * the pattern playing's own key takes the choice back, D-1995) */
        eng_pattern_set(p);
        m1_patch_patterns();
        m1_pattern_now();
    }
    ui_rows();
}
/* .. a white key let go unused: its column's entry switched. It plays the selected row's pattern: deleted, the later ones
 * close up. It plays another: it plays the selected row's, its shift and times kept. Past the last: entries up to it
 * added, all the selected row's with the SHIFT and TIMES the knob row says a new one gets. Switches one after another
 * are one undo (D-1987) */
static void song_key_up(uint32_t n)
{
    int k = song_held, len = song_len(), e;
    if (k < 0 || n != song_hkey)
        return;
    song_held = -1;
    if (song_used || pal_refuse()) {             /* (a palette switch waits: the entry stays) */
        ui_rows();
        return;
    }
    song_to(k);
    song_undo(SONG_UNDO_KEYS);
    if (k < len) {
        e = eng_song_get(song_sel, (uint32_t)k);
        if ((e & 63) == (int)song_row) {
            (void)eng_song_delete(song_sel, (uint32_t)k);
            if (song_hand >= k)
                song_hand = -1;
        } else
            (void)eng_song_put(song_sel, (uint32_t)k, song_row | ((uint32_t)e & 0xC0u), (int8_t)(e >> 8));
    } else
        for (; len <= k; len++)
            (void)eng_song_put(song_sel, (uint32_t)len, song_row | song_pen, song_pen_sh);
    song_done(1);
}
/* SEL held + white key n on SONG: entry n in hand, the same key again lets it go (STEPS' hand_take, D-1930) */
static void song_hand_take(uint32_t n)
{
    int k = song_key(n, 0);
    if (seq_white(n) < 0 || k >= song_len() || song_rec)
        return;
    song_held = -1;
    song_hand = (int8_t)(song_hand == k ? -1 : k);
    song_to(k);
    ui_rows();
}
/* the song shown on (the patch plays it, the editor told); an empty one: no song, the pattern plays (D-2045) */
static void song_turn_on(void)
{
    eng_song_set(song_len() ? song_sel + 1u : 0u);
    if (!song_len())                             /* (stopped: the pattern picked at once, not after a pass of the song's) */
        eng_pattern_set((uint32_t)eng_pattern());
    m1_patch_patterns();
    m1_pattern_now();
}
/* MODERN's SONG: SEQ held + white key n, entry n plays next and the song is on. Running, it is cued (the same key on the
 * entry cued takes the cue back); stopped, it is the entry PLAY starts from (the same key again: the first). At the end
 * of the longest track's pass (D-1573); the grid's dotted marks say what comes. SEQ held + black key n: song n
 * (song_pick) */
static void song_cue_key(uint32_t n)
{
    int k = song_key(n, 0), on = eng_song() == song_sel + 1;
    if (seq_white(n) < 0 || k >= song_len() || song_rec)   /* (in a take SEQ + a key does nothing, D-1995) */
        return;
    song_mark = 0;
    if (!eng_transport_running())
        song_cur = (uint8_t)(on && song_cur == k ? 0 : k);
    if (!on)
        song_turn_on();
    if (eng_transport_running())
        (void)eng_song_cue(on && eng_song_cued() == k ? -1 : k);
    ui_rows();
}
/* SEQ held + black key n on SONG (D-1983): song n, shown and on. Stopped, PLAY starts it from its
 * first entry (or the dotted frame); running, it starts from its first entry where the longest track's pass ends, SONG 3
 * NEXT. The key of the song that is on, again: the song off, and the pattern of the entry playing loops (stopped: of the
 * entry PLAY would have started from) */
static void song_show(uint32_t s);
static void song_pick(uint32_t s)
{
    int mod = seq_module(), e;
    uint32_t p;
    if (s >= ENG_SONGS || song_rec)              /* (in a take SEQ + a key does nothing, D-1995) */
        return;
    if (eng_song() == s + 1u) {                  /* (again: the song off, SONG 1 OFF) */
        if (eng_transport_running())
            p = mod >= 0 ? (uint32_t)eng_pattern_playing((uint32_t)mod) : (uint32_t)eng_pattern();
        else
            p = (e = eng_song_get(s, song_cur < eng_song_len(s) ? song_cur : 0u)) >= 0 ? ENG_SONG_PAT((uint32_t)e) : (uint32_t)eng_pattern();
        song_show(s);
        eng_pattern_set(p);
        eng_song_set(0);
    } else {
        song_show(s);
        eng_song_set(s + 1u);
        if (eng_transport_running()) {           /* (stopped: the header says SONG 3 already, D-1976) */
            char *q = put(seq_msg_buf, "SONG ");
            *q++ = (char)('1' + s);
            put0(q, " NEXT");
            ui_msg(seq_msg_buf, 1000);
        }
    }
    m1_patch_patterns();
    m1_pattern_now();
    ui_rows();
}
/* song s shown on SONG (another: its cursor on the first place, nothing in hand), nothing framed to start from */
static void song_show(uint32_t s)
{
    if (song_sel != s) {
        song_sel = (uint8_t)s;
        song_cx = song_pg = 0;
        song_hand = song_held = -1;
    }
    song_cur = song_mark = 0;
}
static void patterns_where(uint32_t ms);       /* (panel.c) */
/* MODERN: panel.c handles plain PRESET on STEPS and TRACKS before this fallback. On SONG, browse without starting; SEQ + a black key
 * does that (D-1997). In a take PRESET does nothing (D-1996) */
static void seq_level(int32_t d)
{
    uint32_t n = page == PAGE_SONG ? ENG_SONGS : (uint32_t)eng_steps_count();
    if (page != PAGE_SONG && n < 2u) {
        if (n)
            patterns_where(1000);
        return;
    }
    if (page != PAGE_SONG)
        seq_select((seq_trk + n * 8u + (uint32_t)d) % n);
    else if (!song_rec) {
        song_show((song_sel + n * 8u + (uint32_t)d) % n);
        ui_rows();
    }
}
/* SEQ + black picks a song on SONG, a pattern on STEPS or TRACKS. */
static void song_loop_key(uint32_t n)
{
    int b = seq_bk(n);
    if (b < 0 || seq_black(n) >= (int)ENG_DRUM_ROWS)
        return;
    if (page == PAGE_SONG)
        song_pick((uint32_t)b);
    else if (eng_steps_count() && b < (int)ENG_PATTERNS)
        seq_pattern_to(b);
}
/* SAVE + black: groups of eight under OCT. SONG starts at the bank of the highlighted row. */
static void seq_copy_key(uint32_t n)
{
    int b = seq_bk(n);
    if (b < 0 || seq_black(n) >= (int)ENG_DRUM_ROWS)
        return;
    if (page == PAGE_SONG)
        b += (int)song_bank_now();
    if (b < ENG_PATTERNS)
        seq_copy_to(b);
}
/* MODERN's SONG records a take of the patterns played (the owner, 2026-12-18: D-1995). The take ends: REC again (the
 * pattern loops on, the song off); PLAY or any stop (the song on, its entry in the dotted frame the take's first, so PLAY
 * plays the take back); the page left or another patch (as REC again). A count-in still running is dropped (seq_rec_off) */
static void song_take_end(void)
{
    song_rec = 0;
    eng_song_rec(0);
    song_undo_key = 0;
    seq_rec_off();
    if (!eng_transport_running() && song_len() > (int)song_rec0) {
        song_turn_on();
        song_cur = song_rec0;
        song_mark = 1;
    }
}
/* History can restore a different song than the one on screen. Sync the restored one without changing playback. */
static void song_history_sync(void)
{
    int s = eng_undo_song();
    if (song_rec)
        song_take_end();
    if (s < 0)
        return;
    song_undo_key = 0;
    if (s == song_sel) {
        int n = song_len();
        song_hand = song_held = -1;
        if (song_cx > n)
            song_to(n);
        if (song_cur >= n)
            song_cur = song_mark = 0;
    }
    m1_patch_patterns();
    m1_song_now((uint32_t)s);
}
/* .. a pass begun: an entry of pattern p after the last. The take's last two entries alike become one that plays twice as
 * often (1, 2, 4, 8 times: 3 passes are 2x then 1x; D-1982's rule), never with an entry from before the take. Every entry
 * joins the take's first one's undo. A song of 64 entries ends it: SONG FULL */
static void song_take_add(uint32_t p)
{
    int len = song_len(), e;
    song_rec = 3;
    song_undo(SONG_UNDO_TAKE);
    if (eng_song_put(song_sel, (uint32_t)len, p, 0)) {
        song_done(0);
        seq_msg_due = "SONG FULL: 64 ENTRIES";
        song_take_end();
        return;
    }
    for (len++; len - 2 >= (int)song_rec0 && (e = eng_song_get(song_sel, (uint32_t)len - 1u)) == eng_song_get(song_sel, (uint32_t)len - 2u)
                && (e & 0xC0) != 0xC0; len--) {
        (void)eng_song_put(song_sel, (uint32_t)len - 2u, ((uint32_t)e & 0xFFu) + 0x40u, 0);
        (void)eng_song_delete(song_sel, (uint32_t)len - 1u);
    }
    song_to(len - 1);
    song_done(1);
}
/* REC on SONG (bind_edges): a take begins, or REC again ends it. The take goes after the last entry. Stopped, the
 * selected row's pattern starts after COUNT-IN's bars, its first pass the first entry (1: panel.c then starts the
 * transport, COUNT-IN off); running, the take begins where the pass playing ends, a song playing left there with its
 * pattern looping on. While notes record (REC from another page), REC ends that, as on every page */
static int song_take_tap(void)
{
    int run = eng_transport_running();
    if (seq_rec) {
        seq_rec_press();
        return 0;
    }
    if (song_rec) {
        song_take_end();
        return 0;
    }
    song_rec0 = (uint8_t)song_len();
    if (song_rec0 >= ENG_SONG_LEN) {
        seq_msg_due = "SONG FULL: 64 ENTRIES";
        return 0;
    }
    song_hand = song_held = -1;
    song_to(song_rec0);
    song_undo_key = 0;
    song_tgen = eng_generation();
    song_seen = (uint8_t)eng_song_passes();      /* (before the count: only passes that begin after it are counted) */
    eng_song_rec(1);
    song_rec = (uint8_t)(run ? 2u : 1u);
    if (!run || eng_song()) {
        eng_pattern_set(run ? (uint32_t)eng_pattern_playing((uint32_t)seq_module()) : song_row);
        eng_song_set(0);
        m1_patch_patterns();
        m1_pattern_now();
    }
    ui_rows();
    if (run || !seq_count_start())
        return !run;
    seq_cin_go(cfg.count_in);
    return 0;
}
/* every pass (song_poll): the take's passes. The transport started: the first entry, the pattern it starts with; then one
 * entry for each pass of the longest track that begins, the pattern it begins with. The count and its pattern come in one
 * word the audio side writes on the other core (eng_song_passes), so neither can be read without the other */
static void song_take_poll(void)
{
    uint32_t w, k;
    if (!song_rec)
        return;
    if (song_tgen != eng_generation())
        song_rec0 = ENG_SONG_LEN;
    if (page != PAGE_SONG || song_rec0 == ENG_SONG_LEN || (!eng_transport_running() && eng_once_state() != 1)) {
        song_take_end();
        return;
    }
    if (!eng_transport_running())                /* (COUNT-IN's bars) */
        return;
    if (song_rec == 1u) {
        song_take_add((uint32_t)eng_pattern());
        return;
    }
    w = eng_song_passes();
    for (k = (w - song_seen) & 0xFFu; k && song_rec; k--)
        song_take_add(w >> 8 & 63u);
    song_seen = (uint8_t)w;
}
/* SEQ held + REC on the SONG page: the entry at the cursor deleted, asked first (as seq_clear_press). MODERN: the whole
 * song cleared (CLEAR SONG 1? REC AGAIN), as STEPS' pattern is; one undo */
static void song_del_press(void)
{
    char num[4];
    uint32_t k = ctl_modern ? song_sel : song_cur;
    if (song_rec || pal_refuse())                /* (in a take: nothing to clear, D-1995; a palette switch waits: nothing) */
        return;
    if (!ctl_modern && song_cur >= song_len()) {
        seq_msg_due = "NO ENTRY HERE";
        return;
    }
    put2(num, song_cur + 1);
    if (song_del_at && song_del_k == k && fm1_ms - (song_del_at & ~1u) < SEQ_CLEAR_MS) {
        song_del_at = 0;
        if (ctl_modern) {                        /* (MODERN: undoable, D-1987; the grid empties, the question goes) */
            song_undo(0);
            while (song_len())
                (void)eng_song_delete(song_sel, 0);
            song_cur = song_mark = song_cx = song_pg = 0;
            song_hand = song_held = -1;
            if (msg_until)
                msg_until = fm1_ms;
            song_done(1);
            return;
        }
        (void)eng_song_delete(song_sel, song_cur);
        song_sync();
        put_ab0(put(seq_msg_buf, "ENTRY "), num, " DELETED");
        seq_msg_due = seq_msg_buf;
        seq_msg_ms = 1200;
        ui_rows();
        return;
    }
    song_del_at = fm1_ms | 1u;
    song_del_k = (uint8_t)k;
    if (ctl_modern) {
        num[0] = (char)('1' + song_sel);
        num[1] = 0;
        put_ab0(put(seq_msg_buf, MSG_CLEAR "SONG "), num, MSG_REC_AGAIN);
    } else
        put_ab0(put(seq_msg_buf, "DELETE ENTRY "), num, MSG_REC_AGAIN);
    seq_msg_due = seq_msg_buf;
    seq_msg_ms = SEQ_CLEAR_MS;
}
/* LFO on the SONG page (#1899): while the song shown plays, the cursor's entry plays next, on every track together where
 * the longest track's pass ends (the engine's switch); LFO on the entry cued takes the cue back */
static void song_cue_press(void)
{
    if (eng_song() != song_sel + 1 || !eng_transport_running()) {
        seq_msg_due = ctl_modern ? MSG_CUE_IDLE_M : MSG_CUE_IDLE;
        return;
    }
    if (song_cur >= song_len()) {
        seq_msg_due = "NO ENTRY HERE";
        return;
    }
    if (eng_song_cued() == song_cur) {
        (void)eng_song_cue(-1);
        seq_msg_due = MSG_CUE_OFF;
    } else {
        (void)eng_song_cue(song_cur);
        put2(put(seq_msg_buf, MSG_CUE_NEXT), song_cur + 1);
        seq_msg_due = seq_msg_buf;
    }
}
/* what the SONG bar says of the transport and the entry cued (song_poll redraws it when that changes) */
static int16_t song_bar_key(void) { return (int16_t)((eng_transport_running() != 0) | (eng_song_cued() + 1) << 1); }
static void song_bar(void)
{
    char b[40], *p = b;
    p = put(p, MSG_SONG);
    *p++ = (char)('1' + song_sel);
    song_shown_run = song_bar_key();
    if (ctl_modern) {                            /* MODERN: the device page's header (seq_head) */
        head_draw(1);
        return;
    }
    p = put(p, eng_song() == song_sel + 1 ? (song_shown_run & 1 ? MSG_SONG_RUNS : MSG_SONG_STOPPED) : eng_song() ? " (SONG " : " (PATTERN P");
    if (eng_song() && eng_song() != song_sel + 1) {
        *p++ = (char)('0' + eng_song());
        p = put(p, " PLAYS)");
    } else if (!eng_song())
        p = put(put2(p, eng_pattern() + 1), ")");
    else if (eng_song_cued() >= 0)               /* (SONG 1 PLAYS, NEXT 05) */
        p = put2(put(p, MSG_SONG_NEXT), eng_song_cued() + 1);
    *p = 0;
    bar_text(b, C_ACC);
}
/* a text line of the page, drawn when it is not on the LCD as it is (cur: the cursor's colours). mark < 0: a plain line
 * at x 8; else an entry's (or END's) row: a marker column, then the text at x 18; mark 1 the entry playing (#582): a
 * filled triangle and its number in the accent colour (on the cursor's bar both in the bar's text colour) */
#define SONG_TX 10u                     /* the row's text, from the field's left (x 8) */
static void song_line(uint32_t n, uint32_t y, const char *s, uint16_t fg, int cur, uint32_t field, int mark, uint32_t key)
{
    uint32_t i, r;
    key = key << 2 | (uint32_t)cur | (uint32_t)(mark > 0) << 1;
    if (song_ok && song_drawn[n] == key)
        return;
    song_drawn[n] = key;
    if (mark < 0) {
        text_bc(&FONT_S, 8, y, s, cur ? C_BG : fg, cur ? C_ACC : C_BG, field, TA_LEFT);
        return;
    }
    for (r = 0; r < FONT_S.h; r++) {             /* (a scanline at a time, as text_bcn: the row never blinks) */
        uint16_t *row = lcd_line, bg = cur ? C_ACC : C_BG, ink = cur ? C_BG : fg, acc = cur ? C_BG : C_ACC;
        uint32_t px = SONG_TX, num = 0;
        int32_t k;
        for (i = 0; i < field; i++)
            row[i] = bg;
        if (mark > 0)                            /* the triangle: 5 px wide, 9 high, on the digits' height */
            for (i = 0; i < 5u; i++)
                if (r >= 2u + i && r <= 10u - i)
                    row[1u + i] = acc;
        if (r == 0u)
            scr_pend(SONG_TX, text_w(&FONT_S, s, -1), FONT_S.h, s, -1);
        for (k = 0; s[k]; k++) {
            uint32_t c = (uint8_t)s[k], j;
            const fglyph_t *g;
            int32_t nb;
            uint8_t gi = c >= 0x20u && c < 0x7Fu ? FONT_S.map[c - 0x20u] : 255u;
            uint16_t col;
            if (c - 1u < 4u) {                   /* a knob (font_bc.c knob_row) */
                knob_row(row, field, &FONT_S, r, c - 1u, px);
                if ((px += KNOB_ADV(&FONT_S)) >= field)
                    break;
                continue;
            }
            if (gi == 255u)
                continue;
            num += c >= '0' && c <= '9' && num == (uint32_t)k;   /* (the leading digits: the entry's number) */
            col = mark > 0 && (uint32_t)k < num ? acc : ink;
            g = &FONT_S.g[gi];
            nb = glyph_row(g, r);
            for (j = 0; nb >= 0 && j < g->w; j++) {
                uint32_t a = glyph_a(FONT_S.bits, (uint32_t)nb + j), at = px + (uint32_t)((int32_t)j + g->x);
                if (a && at < field)
                    row[at] = mix565(col, bg, a + (a > 7u ? 1u : 0u));
            }
            px += g->adv;
            if (px >= field)
                break;
        }
        lcd_line_out(8, y + r, field);
    }
}
/* MODERN's SONG: the pass the entry playing is on, from 1 (0: nothing of the song shown plays) */
static int song_pass(void)
{
    int k = song_playing();
    /* The remaining passes still belong to the old count when TIMES is turned down during playback. */
    return k < 0 ? 0 : clampi((int)ENG_SONG_REP((uint32_t)eng_song_get(song_sel, (uint32_t)k) & 0xFFu) - eng_song_left(), 1, 8);
}
/* .. what the grid marks of what plays (song_grid): the entry and its pass, the pattern playing and the one queued (the
 * selected track's), the entry cued; one word, to see a change (song_poll) */
static uint32_t song_sig(void)
{
    int mod = seq_module(), run = mod >= 0 && eng_transport_running();
    return run ? ((uint32_t)song_playing() & 0x7Fu) | (uint32_t)song_pass() << 7 | ((uint32_t)eng_pattern_playing((uint32_t)mod) & 0x7Fu) << 11
                     | ((uint32_t)eng_pattern_queued((uint32_t)mod) & 0x7Fu) << 18 | ((uint32_t)eng_song_cued() & 0x7Fu) << 25
               : 0xFFFFFFFFu;
}
/* K1..K3 show the entry being edited, or the values prepared for a new one. K4 shows its duration or the whole song's. */
static void hv_put(uint32_t k, const char *c, const char *a, const char *b, int32_t n);
static void hv_at(uint32_t f, uint32_t bip);
static void song_caps(void)
{
    char v[8], *p = v;
    int t = song_knob_entry(), e = t >= 0 ? eng_song_get(song_sel, (uint32_t)t) : (int)(song_row | song_pen | (uint32_t)(uint8_t)song_pen_sh << 8),
        sh = (int8_t)(e >> 8), a, b;
    if (t >= 0) {
        put2(v, t + 1);
        hv_at((uint32_t)t * 200u / (uint32_t)(song_len() > 1 ? song_len() - 1 : 1), 0);
        hv_put(0, 0, "ENTRY", v, 0);
    } else {
        put2(put(v, "P"), (e & 63) + 1);
        hv_at((uint32_t)(e & 63) * 200u / 63u, 0);
        hv_put(0, 0, "PATTERN", v, 0);
    }
    if (sh > 0)
        *p++ = '+';
    fmt_int(p, sh);
    hv_at((uint32_t)(sh + ENG_SHIFT_MAX) * 100u / ENG_SHIFT_MAX, 1);
    hv_put(1, 0, "SHIFT", v, 0);
    fmt_int(v, (int32_t)ENG_SONG_REP((uint32_t)e & 0xFFu));
    append(v, "X");
    hv_at((uint32_t)((e >> 6) & 3) * 200u / 3u, 0);
    hv_put(2, 0, "TIMES", v, 0);
    a = t >= 0 ? eng_song_ticks(song_sel, (uint32_t)t) : 0;   /* (BARS: 96 ticks a bar; a part of one in tenths) */
    b = eng_song_ticks(song_sel, (uint32_t)(t >= 0 ? t + 1 : song_len())) - a;
    fmt_int(v, b / 96);
    p = str_end(v);
    if (b % 96) {
        *p++ = '.';
        *p++ = (char)('0' + (b % 96) * 10 / 96);
    }
    *p = 0;
    hv_at(0, 0);
    hv_put(3, 0, "BARS", v, 0);
}
/* a pattern some track has (its name in ink; else dim: the tracks play their pattern 1 there, D-542) */
static int song_pattern_used(uint32_t p)
{
    uint32_t t;
    for (t = 0; t < (uint32_t)eng_steps_count(); t++)
        if (eng_pattern_has((uint32_t)eng_steps_module(t), p))
            return 1;
    return 0;
}
/* MODERN's SONG body (the comment over song_bank): whole, or only what changed since it was drawn */
static __attribute__((noinline)) void song_grid(int full)
{
    int n = song_len(), play = song_playing(), pass = song_pass(), mod = seq_module(), run = mod >= 0 && eng_transport_running();
    int k0 = song_pg * 16, tick, k, pl = run ? eng_pattern_playing((uint32_t)mod) : -1, t = song_target(), hk = -1,
        q = run && !eng_song() ? eng_pattern_queued((uint32_t)mod) : -1,
        cue = eng_song() != song_sel + 1 ? -1 : run ? eng_song_cued() : (song_cur || song_mark) && song_cur < n ? song_cur : -1,
        rec = song_rec == 3u ? n - 1 : -1;
    uint32_t lo = song_bank_now(), sel = song_row - lo, r, i, has = 0, mark = 0, rp, rq, tw;
    char name[8];
    if (rec >= 0)                                /* (a take: the entry it writes has the playhead's column, D-1995) */
        play = rec;
    if (seq_gq[0] != 4u || seq_gq[1] != 16u || seq_gq[2]) {   /* (a gap every 4 columns: the white keys' dots) */
        seq_gq[0] = 4;
        seq_gq[1] = 16;
        seq_gq[2] = 0;
        full = 1;
    }
    if (full || !song_ok) {
        if (full)
            seq_grid_ground();
        for (r = 0; r < ENG_DRUM_ROWS; r++)
            for (i = 0; i < 16u; i++)
                seq_grid_cell[r][i] = GRID_NONE;
        seq_grid_hf = seq_grid_ff = -1;
        seq_grid_tick = seq_grid_cur = -2;
        seq_grid_mark = 0;
        song_bank = 0xFFu;
        song_rows = 0xFFu;
        song_tw = 0xFFu;
    }
    seq_grid_ok = 0;                             /* (STEPS draws its grid whole when it comes back) */
    for (r = 0; r < ENG_DRUM_ROWS; r++)
        has |= (uint32_t)song_pattern_used(lo + r) << r;
    for (r = 0; r < ENG_DRUM_ROWS; r++)          /* the names: the selected row coral; a pattern no track has dim */
        if (lo != song_bank || (sel == r) != ((uint32_t)seq_grid_row == r) || ((has ^ song_has) >> r & 1u)) {
            put2(put(name, "P"), (int32_t)(lo + r) + 1);
            text_bc(&FONT_S, 4, GRID_Y + GRID_RH * r, name, sel == r ? C_BG : (has >> r & 1u) ? C_FG : C_DIM, sel == r ? C_ACC : C_BG,
                    GRID_NAME_W, TA_LEFT);
        }
    for (i = 0; i < 16u; i++) {                  /* the cells: every place to the 64th (past the last entry an empty one) */
        uint32_t row = 0xFFu, code = 0, s;
        k = k0 + (int)i;
        if (k < n) {
            int w = eng_song_get(song_sel, (uint32_t)k), ti = (w >> 6) & 3, sh = (int8_t)(w >> 8);
            if ((uint32_t)(w & 63) < lo)
                mark |= 1u << i;
            else if ((uint32_t)(w & 63) > lo + 7u)
                mark |= 1u << (16u + i);
            else {
                row = (uint32_t)(w & 63) - lo;
                code = 1u | (uint32_t)((ti < 3 ? ((1 << ti) - 1) * 3 : 0) + (sh < 0 ? 1 : sh > 0 ? 2 : 0)) << GRID_TIME_SHIFT
                       | (ti == 3 ? SONG_COMB : 0u);
            }
            if (k == t)                          /* (the entry held or in hand: its cell in STEPS' frame, off the eight
                                                  * its column) */
                hk = row != 0xFFu ? (int)(row * 16u + i) : GRID_COLUMN + (int)i;
        }
        for (r = 0; r < ENG_DRUM_ROWS; r++) {
            s = r == row ? code : k == play ? 0x80u : k == (int)song_cx ? GRID_CUR : 0u;   /* (the cursor's column under the
                                                  * entry playing's, D-2001) */
            if (s == seq_grid_cell[r][i])
                continue;
            seq_grid_paint(r, i, s & ~SONG_COMB, seq_grid_cell[r][i] & ~SONG_COMB);
            if (s & SONG_COMB) {
                uint32_t c, x = seq_grid_x(i);
                for (c = 1; c < GRID_CW; c += 2u)
                    lcd_fill(x + c, GRID_Y + GRID_RH * r, 1, GRID_CH, seq_grid_empty(s & ~SONG_COMB, i));
            }
            seq_grid_cell[r][i] = (uint16_t)s;
        }
    }
    if (mark != seq_grid_mark)                   /* the roll's markers: an entry above or below the eight */
        for (i = 0; i < 32u; i++)
            if ((mark ^ seq_grid_mark) >> i & 1u)
                seq_grid_mark_paint(i & 15u, i >= 16u, (int)(mark >> i & 1u));
    seq_grid_mark = mark;
    tick = play >= k0 && play < k0 + 16 ? play - k0 : -1;
    tw = tick < 0 ? 0u : rec >= 0 ? GRID_CW + 1u : GRID_CW * (uint32_t)pass / ENG_SONG_REP((uint32_t)eng_song_get(song_sel, (uint32_t)play) & 0xFFu);
    if (tick != seq_grid_tick || tw != song_tw) {   /* the playhead's tick: as long as the passes begun, the rest dim; a
                                                  * take's, red and whole */
        if (seq_grid_tick >= 0 && tick != seq_grid_tick)
            lcd_fill(seq_grid_x((uint32_t)seq_grid_tick), GRID_TICK_Y, GRID_CW, 3, C_BG);
        if (tick >= 0) {
            i = tw > GRID_CW ? GRID_CW : tw;
            lcd_fill(seq_grid_x((uint32_t)tick), GRID_TICK_Y, i, 3, tw > GRID_CW ? C_RED : C_ACC);
            lcd_fill(seq_grid_x((uint32_t)tick) + i, GRID_TICK_Y, GRID_CW - i, 3, C_HINT);
        }
        seq_grid_tick = (int8_t)tick;
        song_tw = (uint8_t)tw;
    }
    grid_cur_tick(song_cx >= k0 && song_cx < k0 + 16 ? song_cx - k0 : -1);
    rp = pl >= (int)lo && pl < (int)lo + 8 ? (uint32_t)pl - lo : 8u;
    rq = q >= (int)lo && q < (int)lo + 8 && q != pl ? (uint32_t)q - lo : 8u;
    if ((rp | rq << 4) != song_rows)             /* beside the names: coral, the pattern playing; dotted, the one queued */
        for (r = 0; r < ENG_DRUM_ROWS; r++)
            if ((rp == r) != ((song_rows & 15u) == r) || (rq == r) != ((uint32_t)song_rows >> 4 == r)) {
                lcd_fill(1, GRID_Y + GRID_RH * r + 1u, 2, GRID_CH - 2u, rp == r ? C_ACC : C_BG);
                if (rq == r)
                    for (i = 1; i < GRID_CH - 1u; i += 3u)
                        lcd_fill(1, GRID_Y + GRID_RH * r + i, 2, 1, C_FG);
            }
    song_rows = (uint8_t)(rp | rq << 4);
    tick = cue >= k0 && cue < k0 + 16 ? GRID_COLUMN + cue - k0 : -1;
    if (hk != seq_grid_hf || tick != seq_grid_ff) {   /* the entry in hand: STEPS' frame; the entry cued (running) or PLAY
                                                  * starts from (stopped): its column's dotted one */
        seq_grid_reframe(hk, tick);
        seq_grid_hf = (int16_t)hk;
        seq_grid_ff = (int16_t)tick;
    }
    seq_grid_row = (int8_t)sel;
    song_bank = (uint8_t)lo;
    song_has = (uint8_t)has;
    song_shown_play = (int16_t)play;
    song_shown_sig = song_sig();
    song_ok = 1;
}
static __attribute__((noinline)) void song_draw(int full)
{
    char t[40], num[8], *p;
    int n, play = song_playing();
    uint32_t r;
    if (!eng_steps_count()) {
        song_ok = 0;
        if (full) {
            lcd_fill(0, bar_h(), 240, 240u - bar_h(), C_BG);
            text_bc(&FONT_M, 10, 56, "This patch has no Steps module.", C_FG, C_BG, 224, TA_LEFT);
        }
        return;
    }
    if (ctl_modern) {
        song_grid(full);
        return;
    }
    if (full) {
        lcd_fill(0, bar_h(), 240, 240u - bar_h(), C_BG);
        song_ok = 0;
    }
    n = song_len();
    if (song_cur > n)
        song_cur = (uint8_t)n;
    if (song_cur < song_top)
        song_top = song_cur;
    if (song_cur >= song_top + SONG_ROWS)
        song_top = (uint8_t)(song_cur - SONG_ROWS + 1u);
    fmt_int(num, n);                             /* 12 ENTRIES  K4: PATTERN / SONG */
    p = put_ab(t, num, n == 1 ? " ENTRY" : " ENTRIES");
    put0(p, eng_song() == song_sel + 1 ? "  " KN4 " LEFT: PATTERN" : "  " KN4 " RIGHT: SONG");
    song_line(SONG_ROWS, 26, t, C_FG, 0, 224, -1, (uint32_t)n * 2u + (eng_song() == song_sel + 1));
    for (r = 0; r < SONG_ROWS; r++) {
        int k = song_top + (int)r;
        uint32_t key = 0;                       /* blank, 1 END, 2 FULL, else entry number and its two bytes */
        p = t;
        if (k < n) {                             /* 03  P12  +5 (the entry playing: a triangle before it, song_line) */
            int e = eng_song_get(song_sel, (uint32_t)k), sh = (int8_t)(e >> 8);
            key = ((uint32_t)k + 1u) << 16 | (uint32_t)e;
            p = put2(p, k + 1);
            p = put2(put(p, "  P"), (e & 63) + 1);
            p = put(p, "  ");
            if (sh > 0)
                *p++ = '+';
            p = put_int(p, sh);
            if (e & 0xC0) {                      /* (its repeat count: X2, X4, X8) */
                p = put_int(put(p, "  X"), (int32_t)ENG_SONG_REP((uint32_t)e & 0xFFu));
            }
        } else if (k == n) {
            key = n < (int)ENG_SONG_LEN ? 1u : 2u;
            p = put(p, key == 1u ? "END   " KN1 ": ADD" : "END   FULL");
        }
        *p = 0;
        song_line(r, SONG_Y + SONG_RH * r, t, k > n ? C_BG : k == n ? C_DIM : C_FG, k == song_cur, 120, k < n && k == play, key);
    }
    /* (FONT_S, the controls table's words: controls.ts HINTS, #553; while the song shown plays, LFO's cue in the delete's
     * place, D-1491; song_poll redraws as play starts or stops) */
    song_line(SONG_ROWS + 1u, 202, HINT_SONG_1, C_DIM, 0, 224, -1, 0);
    song_line(SONG_ROWS + 2u, 222, play >= 0 ? HINT_SONG_2_RUNS : HINT_SONG_2, C_HINT, 0, 228, -1, play >= 0);
    song_shown_play = (int16_t)play;
    song_ok = 1;
}
/* MODERN's SONG keys, STEPS' drum grid one level up (seq_leds; the owner, 2026-12-17: "illuminate according to the X0X
 * entry rules that we have for pattern"): black key b is row b's pattern, bright for the selected row (with entries or
 * not), dim for the others the song has entries on; white key n, entry n of the 16 on screen, lit when it plays the
 * selected row's pattern; the entry playing is the playhead (mid on a key not lit, a lit key dark). Written on change */
static void song_leds(void)
{
    static const uint8_t BK[8] = {1, 3, 5, 8, 10, 13, 15, 17},   /* black key b's key, white key w's (seq_black, seq_white) */
        WK[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26};
    int n = song_len(), k0 = song_pg * 16, pos = song_rec == 3u ? n - 1 : song_playing(), k;   /* (a take: the entry it writes) */
    uint32_t lo = song_bank_now(), sel = song_row, lv[3] = {0, 0, 0}, p;
    lv[0] = 1u << BK[sel - lo];
    for (k = 0; k < n; k++) {
        p = (uint32_t)eng_song_get(song_sel, (uint32_t)k) & 63u;
        if (p - lo < ENG_DRUM_ROWS && p != sel)  /* (another row's black key: dim) */
            lv[2] |= 1u << BK[p - lo];
        if ((uint32_t)(k - k0) < 16u && (p == sel) != (k == pos))   /* (its white key on screen: the selected row's lit, the
                                                                      * playhead mid, both dark) */
            lv[p == sel ? 0 : 1] |= 1u << WK[k - k0];
    }
    if (song_led_ok && !memcmp(lv, song_led, sizeof lv))
        return;
    keys_light(lv[0], lv[1], lv[2]);
    memcpy(song_led, lv, sizeof lv);
    song_led_ok = 1;
}
/* every pass (seq_poll): the SONG page's marker follows the entry playing (MODERN: the grid's marks, song_sig); a delete
 * asked in vain ends; a pattern picked starts (seq_pat_wait) */
static void song_poll(void)
{
    int mod = seq_module();
    if (song_undo_key == SONG_UNDO_SAVE && !(panel_held >> HL_BTN[HL_SAVE] & 1u))
        song_undo_key = 0;
    if (song_del_at && fm1_ms - (song_del_at & ~1u) >= SEQ_CLEAR_MS)
        song_del_at = 0;
    if (seq_pat_wait && mod >= 0 && eng_pattern_queued((uint32_t)mod) < 0) {   /* (MODERN: the pattern picked starts, said
                                                  * for a second on STEPS and TRACKS) */
        if (eng_pattern_playing((uint32_t)mod) == seq_pat_wait - 1 && (page == PAGE_SEQ || page == PAGE_ENV)) {
            put2(put(seq_msg_buf, "PATTERN "), seq_pat_wait);
            ui_msg(seq_msg_buf, 1000);
        }
        seq_pat_wait = 0;
    }
    if (page == PAGE_SONG && (ctl_modern ? song_sig() != song_shown_sig : song_playing() != song_shown_play) && !ui_dirty)
        ui_dirty = 1;
    if (ctl_modern && page == PAGE_SONG && perf_stage < 2u)
        song_leds();
    if (!ctl_modern && page == PAGE_SONG && song_shown_run >= 0 && song_shown_run != song_bar_key()
        && (!msg_until || fm1_ms >= msg_until))
        header_draw();                           /* (PLAY or stop: SONG n PLAYS / STOPPED, #582; an entry cued or begun,
                                                  * #1899; not over a message) */
}

/* the main loop, every pass: the LEDs, and the cells when the playhead moved */
static void seq_poll(void)
{
    static int8_t kbd_was = -1;
    int mod;
    song_take_poll();                            /* (before REC's light: SONG's take, D-1995) */
    if (!(panel_held >> BTN_EDIT & 1u)) {
        seq_tool_undo = 0;
        shift_mod = 0xff;
    }
    if (vp_undo == 1u && !vp_group())
        vp_undo = 0;
    seq_take();
    if (seq_caps_on() && seq_caps_sig && !ui_dirty && hv_krow_sig() != seq_caps_sig)
        ui_dirty = 1;                            /* (the knob row's source or values changed: EDIT, GLO held, D-1946) */
    if (seq_msg_due) {
        ui_msg(seq_msg_due, seq_msg_ms ? seq_msg_ms : 800u);
        seq_msg_due = 0;
        seq_msg_ms = 0;
    }
    if (seq_clear_at && fm1_ms - (seq_clear_at & ~1u) >= SEQ_CLEAR_MS)
        seq_clear_at = 0;                        /* (the clear asked in vain: its message ends with it) */
    if (seq_all_at && fm1_ms - (seq_all_at & ~1u) >= SEQ_CLEAR_MS)
        seq_all_at = 0;                          /* (clear all asked in vain) */
    if (seq_fill == 2u && !eng_fill_on())
        seq_fill = 0;                            /* (a latched fill reached the end of the pass or a stop, #1903) */
    song_poll();
    if (page == PAGE_SEQ && eng_steps_count()) {
        static uint8_t seq_cells_pl = 0xFFu;     /* the playing pattern the cells were last asked to show */
        uint8_t pl = (uint8_t)seq_pat_state();
        if (pl != seq_cells_pl) {                /* (the track took another pattern, a queued one at once while stopped:
                                                  * its cells and the roll's markers too, not only the bar) */
            if (seq_cells_pl != 0xFFu)
                ui_rows();
            seq_cells_pl = pl;
        }
    }
    if (page == PAGE_SEQ && !seq_lv && eng_steps_count() && (seq_pat_state() != seq_shown_pat || seq_bar_mark() != seq_shown_mark
        || seq_shown_sr != (uint8_t)(sr_on ? sr_k + 1u : 0u) || seq_shown_lo != seq_bar_lo()
            || seq_shown_ed != (uint8_t)(m1_edited != 0)) && !ui_yielding
        && !(msg_until && (int32_t)(fm1_ms - msg_until) < 0)) {
        seq_bar_part = 1;
        header_draw();                           /* (a pattern taken at the end of a pass, a song's next entry, REC ended
                                                  * by PLAY or a stop (#395), step record's cursor, the roll's pitches,
                                                  * the edited dot: the bar, once a message on it is over) */
        seq_bar_part = 0;
    }
    if (page != PAGE_SEQ) {
        kbd_was = -1;
        return;
    }
    if (seq_armed_gen != pages_gen())            /* another patch while the page shows: its track armed (#395) */
        seq_arm_shown(0);
    if (sr_on && (sr_gen != eng_generation() || sr_trk != seq_trk || seq_module() < 0))
        sr_stop();                               /* (another patch, track: step record ends, D-808) */
    if (sr_on && (int32_t)sr_k >= seq_len(seq_module())) {
        sr_k = 0;                                /* (the pattern got shorter under the cursor) */
        ui_rows();
    }
    if (seq_kbd() != kbd_was) {                  /* REC on / off on the armed roll, a stop: its keyboard or the roll */
        kbd_was = (int8_t)seq_kbd();
        ent_keys = 0;
        vp_release();
        seq_held = -1;
        ui_rows();      /* (the hint line) */
    }
    mod = seq_module();
    if (mod >= 0 && seq_map() < 0)
        seq_roll_aim(mod);
    if (!ctl_modern || perf_stage < 2u)
        seq_leds();
    if (mod >= 0 && !seq_lv && eng_steps_pos((uint32_t)mod) != seq_shown_pos && !ui_dirty)
        ui_dirty = 1;                            /* (the playhead; the lock view shows no grid) */
}

/* ---- MODERN (#552 stage 2, the clean slate the owner approved on 2026-12-14; controls-layout.ts MODERN). A held step
 * keeps the grid in view. K1 moves, K2 sets velocity, K3 length, K4 chance and conditions, FX ratchet, OCT- + K1
 * micro timing. On a selected roll step, hold a lit pitch to edit or copy just that note. SELECT and ALGO reach
 * device pages where K1..K4 lock parameters for the entire step; the bar names each
 * control's job with its value (held_ui.c hs_*). In step record the cursor's step is the held step (vp_hold). The track's
 * defaults (ENV): a page of four values drawn as a device page (pages_ui.c pages_now, head_layout: vp_kind, vp_page,
 * vp_head; menu.c and pages_ui.c ask vp_value, vp_bar, vp_step for its SWING NOTE row). SEQ + REC twice clears; LFO
 * + a key during a take erases as it plays; EDIT + OCT, undo and redo. Only the
 * MODERN layout's bindings call them (panel.c) */

/* the page of values on show (the track's defaults), 0 none */
static uint32_t vp_kind(void) { return ctl_modern && page == PAGE_ENV; }
/* step record's cursor stands for the held step while seq_* edit it (seq_held: the step; 1 none) */
static int vp_hold(void)
{
    if (!sr_on || seq_held >= 0)
        return 0;
    seq_held = (int8_t)sr_k;
    seq_held_turned = 1;                         /* (no FX press to undo) */
    seq_held_tap = 0;
    return 1;
}
static void vp_unhold(int h)
{
    vp_end();
    if (h)
        seq_held = -1;
}
/* Only keys pressed as pitches can toggle on release. Neither a selection key released late nor a SAVE
 * destination is a pitch. Overlapping taps are one chord, each key with its own release. */
static void vp_pitch(uint32_t n, int down, int tap)
{
    uint32_t bit = 1u << n;
    if (down)
        vp_keys |= bit;
    else {
        if (!(vp_keys & bit))
            return;
        if (tap)
            sr_pitch_edit(seq_module(), n, (uint32_t)seq_held);
        vp_keys &= ~bit;
        if (!vp_keys)
            vp_release();
    }
    ui_rows();
}
/* Read the note without moving focus: the caps show a held pitch even before it has been edited.
 * Only without a key down may the roll fall back to the step's longest note. */
static uint32_t vp_word(int mod, int k)
{
    int map = seq_map();
    uint32_t w;
    if (mod < 0 || k < 0)
        return 0;
    uint32_t keys = vp_pitches();
    if (keys && map < 0) {
        int32_t p = 53 + 12 * octave;
        if (keys & (keys - 1u))
            return 0;
        for (w = keys; !(w & 1u); w >>= 1)
            p++;
        return eng_steps_note((uint32_t)mod, (uint32_t)k, (uint32_t)clampi(p, 0, 127));
    }
    w = eng_steps_note((uint32_t)mod, (uint32_t)k, seq_grid_note(map, seq_row));
    return w || map >= 0 ? w : sr_step_main(mod, (uint32_t)k);
}
static void vp_scope(char *out, uint32_t w)
{
    if (!vp_pitches())
        put0(out, "ALL NOTES");
    else if (w)
        *seq_note_name(out, NW_NOTE(w)) = 0;
    else
        put0(out, "NO TARGET");
}
static int vp_ready(void)
{
    if (sr_on && seq_map() >= 0) {
        if (!sr_keys || !(panel_held & 3u))
            return vp_word(seq_module(), seq_held) != 0;
        seq_msg_due = MSG_RELEASE_PITCH_M;
        return 0;
    }
    if (!vp_pitches())
        return 1;
    if (vp_word(seq_module(), vp_k())) {
        if (sr_on)
            sr_skip |= SR_EDIT;
        return 1;
    }
    seq_msg_due = MSG_ONE_PITCH_M;
    return 0;
}
static int vp_k(void) { return sr_on && seq_held < 0 ? (int)sr_k : seq_held; }

#define SR_ SETTING_ROW
static const ppage_t VP_PG[2] = {
    {"TRACKS", 8, 0, 2, 0, 4, {0}, {STEPS_P_LEN, STEPS_P_RATE, STEPS_P_SWING, STEPS_P_GATE}, {6, 4, 5, 4},
     {"LENGTH", "RATE", "SWING", "GATE"}, {0}},
    {"TRACKS", 8, 1, 2, 0, 4, {SR_, SR_, SR_, SR_}, {MR_SWING_NOTE, MR_COUNT, MR_COUNT, MR_CLEAR_ALL}, {10, 0, 0, 9},
     {"SWING NOTE", "", "", "CLEAR ALL"}, {0}}};
#undef SR_
static const ppage_t *vp_page(void)
{
    uint32_t k;
    if (!vp_kind())
        return 0;
    if (df_pg)
        return &VP_PG[1];
    pg_vp = VP_PG[0];                            /* (the track's own rows) */
    for (k = 0; k < PG_ROWS; k++)
        pg_vp.mod[k] = (uint8_t)eng_steps_module(seq_trk);
    return &pg_vp;
}
/* TRACKS and the grids share SEQ's clear hint. The first REC closes the key side and asks as usual. */
static void seq_trk_head(head_t *h);
static void vp_head(head_t *h)
{
    /* A queued song's NEXT message spans SEQ release. Sign it against the song, not the temporary clear hint. */
    if (hl_showing(HL_SEQ) && !(page == PAGE_SONG && msg_until) && !sr_on && !song_rec && !seq_br_at && pal_next == PAL_NONE && seq_module() >= 0) {
        h->clear = h->ns = 1;
        if (page == PAGE_SONG) {
            put2(put(h->a, "P"), song_row + 1);
            h->nd = 8;
            h->cd = song_row & 7u;
            fmt_int(put(h->b, MSG_CLEAR "SONG "), song_sel + 1);
        } else {
            int hand = hand_on();
            if (hand) {
                put2(put(h->a, "STEP "), seq_held + 1);
                h->nd = 1;
            } else
                seq_trk_head(h);
            *clear_target(h->b, seq_module(), hand, seq_lpg) = 0;
        }
        return;
    }
    if (page != PAGE_ENV) {
        seq_head(h);
        return;
    }
    seq_trk_head(h);
    h->ng = 1;
    h->cg = 0;
    h->ns = 2;
    h->cs = df_pg;
    put0(h->b, VP_PG[0].name);
}
/* MODERN's STEPS and SONG (H-A): the header whole (whole) or its sections that changed, when no message has its band;
 * the footer, whole when foot > 0 or the page's ground went over it (foot < 0: none). Not inlined: one copy, off the
 * grid's frame */
static __attribute__((noinline)) void seq_frame(int whole, int foot)
{
    if (foot >= 0 && seq_br_at)                  /* (the stored patterns' browser has the screen) */
        return;
    if (whole)
        head_draw(1);
    else if (head_free())
        head_draw(0);
    if (foot >= 0 && seq_caps_on()) {            /* (STEPS: the knob row, when it changed or its ground went; no footer) */
        uint32_t sg = hv_krow_sig();
        if (foot || seq_foot_due || sg != seq_caps_sig) {
            hv_krow_cells(foot || seq_foot_due || !seq_caps_sig);   /* (a knob's click: its cell alone, D-1946) */
            (void)hb_draw(hv_krow() | HV_BAND, 0, 0, SEQ_KROW_Y, 240u, 1);
            seq_caps_sig = sg;
        }
    } else if (foot >= 0)
        foot_draw(foot || seq_foot_due);
    if (foot >= 0)
        seq_foot_due = 0;
}
/* the header's first level on TRACKS (and on STEPS with no Steps track): the track in view, a dash per track; muted: dim,
 * with MUTED */
static void seq_trk_head(head_t *h)
{
    int mod = eng_steps_module(seq_trk);
    h->mode = HM_DEV;
    h->nd = (uint8_t)seq_track_span();
    h->cd = mod >= 0 ? (uint8_t)seq_track_key(seq_trk) : 0u;
    seq_name(seq_trk, h->a);                     /* (no set word: H-A) */
    if (mod >= 0 && eng_steps_muted((uint32_t)mod)) {
        h->off = 1;
        append(h->a, " MUTED");
    }
}
/* the header's second section (seq_head): name (PATTERN 3, SONG 1 OFF; from its space k on, its first letter there, its
 * short form: P3, S1 OFF), then the places on screen, PATTERN 3: 17-32. Where it fits, its width as with the widest
 * digits, so ALGO's pages redraw that section alone; where it does not fit beside the first section: P3: 17-32 (D-1975) */
static void seq_head_b(head_t *h, char *name, uint32_t k, int from, int to)
{
    char r[16], *q;
    int32_t room = 240 - 14 * 2 - 12 - 2 * (int32_t)LK_AD - (int32_t)text_w(&FONT_H, h->a, -1), w;
    q = put(r, ": ");
    fmt_int(q, from);
    q += str_len(q);
    *q++ = '-';
    fmt_int(q, to);
    put_ab0(h->b, name, ": 00-00");
    w = (int32_t)text_w(&FONT_H, h->b, -1);
    put_ab0(h->b, name, r);
    if (w <= room)
        h->bmin = (uint8_t)w;
    else if ((int32_t)text_w(&FONT_H, h->b, -1) > room) {
        name[k] = name[0];
        put_ab0(h->b, name + k, r);
    }
}
/* MODERN's STEPS and SONG header (pages_ui.c head_layout, H-A, D-1942, D-1999). As a device page's, SELECT's and ALGO's
 * things alone (SEQ held names the patterns on the keys; the track is in the band under the grid, seq_band): the
 * selected row by its name (KICK, C3; SONG: P02), a gold dash per row (a drum list's rows; the roll's and SONG's eight on
 * screen), the selected one lit > the pattern in view and the steps on screen (PATTERN 1: 1-16, the owner 2026-12-18; in
 * step record STEP 05/16; SONG: SONG 1: 1-16, dim with OFF while the pattern plays instead, REC in a take), a sky dash
 * per 16 steps, the page on screen (the cursor's) lit. SONG, an entry held or in hand: ENTRY 05, a gold dash per entry
 * on screen, its own lit (SELECT then picks the next entry) */
static void seq_head(head_t *h)
{
    int mod = seq_module();
    char *q;
    h->mode = HM_DEV;
    h->ns = 1;
    if (page == PAGE_SONG) {                     /* (P02 > SONG 1: 1-16; ENTRY 05 > SONG 1: 1-16) */
        int n = song_len(), k0 = song_pg * 16, t = song_target();
        if (t >= 0) {
            put2(put(h->a, "ENTRY "), t + 1);
            h->nd = (uint8_t)clampi(n - k0, 0, 16);
            h->cd = (uint8_t)(t >= k0 && t < k0 + 16 ? t - k0 : 0xFF);
        } else {
            put2(put(h->a, "P"), song_row + 1);
            h->nd = 8;
            h->cd = song_row & 7u;
        }
        {
            char s[16];
            q = put(s, "SONG ");
            *q++ = (char)('1' + song_sel);
            *q = 0;
            if (song_rec)                        /* (a take, D-1995: SONG 1 REC) */
                put0(q, " REC");
            else if (eng_song() != song_sel + 1) {
                h->off = 2;
                put0(q, MSG_OFF);
            }
            h->ng = (uint8_t)(n < (int)ENG_SONG_LEN ? n / 16 + 1 : 4);   /* (ALGO's: a sky dash per 16 entries, the page
                                                  * on screen lit) */
            h->cg = song_pg;
            seq_head_b(h, s, 4, k0 + 1, k0 + 16);
        }
        return;
    }
    {                                            /* EDIT or GLO held on STEPS: their knobs in the knob row, the header names
                                                  * them, a dash per four (D-1946) */
        uint32_t ks = hv_krow(), at = 0;
        if (ks == HL_EDIT || ks == HL_GLO) {
            h->nd = 1;                           /* (EDIT or GLO alone: its one dash, lit, D-1954) */
            h->ng = (uint8_t)hv_fours(ks, &at);
            h->cg = (uint8_t)at;
            put0(h->a, ks == HL_EDIT ? "EDIT" : "GLO");
            put0(h->b, ks == HL_EDIT ? (at ? "STORE" : "TOOLS") : at ? "TAKE" : "CLOCK");
            return;
        }
    }
    if (home_view() || (mod >= 0 && !sr_on && seq_held >= 0 && hs_want())) {   /* HOME and the step lock view share the device header
                                                  * (D-1947): what SELECT picks (STEP: the step's own four; a device, a dash
                                                  * each) > the device's page group (a dash each, ALGO) > its parts */
        uint32_t dg, dn, pi, pn, g0, np, i, gs = 0;
        int d;
        const ppage_t *pg;
        if (home_view()) {
            d = (int)pg_cur_dev;
            dg = home_index;
            dn = home_count;
            pi = pg_cur_page;
        } else
            d = seq_lock_where(&dg, &dn, &pi, &pn);
        h->nd = (uint8_t)dn;
        h->cd = (uint8_t)dg;
        if (d < 0) {
            h->ng = 1;
            q = put(h->a, "STEP");
            if (seq_map() >= 0)
                put0(h->b, "NOTE");
            else {
                put2(put(q, " "), seq_held + 1);
                vp_scope(h->b, vp_keys ? vp_word(mod, seq_held) : 0);
            }
            return;
        }
        g0 = pg_dev[d].pg0;
        np = pg_dev[d].npg;
        h->ns = 0;
        for (i = 0; i < np; i++)                 /* (as pages_ui.c head_layout groups a device's pages) */
            if (i == 0u || pg_page[g0 + i].part == 0u) {
                if (i && i <= pi)
                    h->cg++;
                h->ng++;
                if (i <= pi)
                    gs = i;
            }
        for (i = gs; i < np && (i == gs || pg_page[g0 + i].part != 0u); i++)
            h->ns++;
        h->cs = (uint8_t)(pi - gs);
        pg = &pg_page[g0 + gs];
        if (!home_view() && seq_map() < 0) {
            int bare = pages_unheaded(pg, &pg_dev[d]);
            put0(put2(put(h->a, "STEP "), seq_held + 1), " LOCKS");
            caps(h->b, pg_dev[d].name, pg_dev[d].nlen, bare ? 16 : 5);
            if (!bare)
                caps(put(str_end(h->b), " "), pg->name, pg->nlen, 16);
            /* Shorten the device name before head_widths can cut the scope. */
            fit(h->b, &FONT_H, 240u - 2u * LK_AD - 40u - text_w(&FONT_H, h->a, -1));
        } else {
            caps(h->a, pg_dev[d].name, pg_dev[d].nlen, 16);
            if (pages_unheaded(pg, &pg_dev[d]))
                put0(h->b, "PAGE");
            else
                caps(h->b, pg->name, pg->nlen, 16);
        }
        return;
    }
    if (mod < 0) {
        seq_trk_head(h);
        return;
    }
    if (seq_map() >= 0) {                        /* (SELECT's: the drum list's rows, or the roll's eight on screen) */
        h->nd = seq_rl_n;
        h->cd = (uint8_t)(seq_rl_first() + seq_row);
        seq_row_name(0, seq_row, h->a);
    } else if (sr_on) {
        h->nd = 1;
        vp_scope(h->a, sr_keys ? vp_word(mod, sr_k) : 0);
    } else {
        h->nd = 8;
        h->cd = seq_row;
        seq_note_name(h->a, seq_grid_note(-1, seq_row))[0] = 0;
    }
    {                                            /* (ALGO's: a dash per 16 steps, the page on screen lit) */
        int len = seq_len(mod), last = seq_pg * 16 + 16;
        h->ng = (uint8_t)((len + 15) / 16);
        h->cg = seq_pg;
        if (sr_on) {
            q = put2(put(h->b, "STEP "), (int)sr_k + 1);
            *q++ = '/';
            fmt_int(q, len);
        } else {                                 /* (PATTERN 3: 17-32, the pattern in view, D-1975) */
            char n[12];
            fmt_int(put(n, "PATTERN "), eng_pattern_playing((uint32_t)mod) + 1);
            seq_head_b(h, n, 7, seq_pg * 16 + 1, last < len ? last : len);
        }
    }
}
/* SWING NOTE's value (menu.c menu_value), from p; its end; its bar, 0..width; turned (menu.c setting_step) */
static char *vp_value(uint32_t row, char *p)
{
    int mod = eng_steps_module(seq_trk);
    (void)row;
    return put(p, mod < 0 ? "-" : eng_swing8((uint32_t)mod, 0) ? MSG_8THS : MSG_16THS);
}
static uint32_t vp_bar(uint32_t row, uint32_t width)
{
    int mod = eng_steps_module(seq_trk);
    (void)row;
    return mod >= 0 && eng_swing8((uint32_t)mod, 0) ? width : 0u;
}
static void vp_step(uint32_t row, int32_t s, int fast)
{
    (void)row;
    (void)fast;
    seq_swing_note_on(eng_steps_module(seq_trk), s, 1);
}

/* the held note's length (K3), a step a click from 1 to the pattern's length (past the last step it ties across the loop
 * point) */
static __attribute__((noinline)) void vp_len(int32_t clicks)
{
    int mod = seq_module(), map = seq_map();
    uint32_t w, len, l;
    if (mod < 0 || seq_held < 0 || !(w = seq_grid_held(map, mod)))
        return;
    len = (uint32_t)seq_len(mod);
    l = (uint32_t)clampi((int32_t)((w >> 6) & 63u) + 1 + clicks, 1, (int32_t)len);
    vp_begin();
    eng_steps_overdub((uint32_t)mod, (w & ~(ENG_NOTE_WRAP | 63u << 6)) | (l - 1u) << 6 | ((w & 63u) + l > len ? ENG_NOTE_WRAP : 0u));
    seq_sync(mod);
    if (!hs_want())                              /* (MODERN: its cap shows it, D-1944) */
        seq_say(MSG_STEP_LEN, (int32_t)l, "");
}
/* K4: one list, the chance from 100 % down in 5 % steps, then the trig conditions (seq_cond_at), a click a step */
static __attribute__((noinline)) void vp_chance(int32_t clicks)
{
    int mod = seq_module(), map = seq_map();
    uint32_t w, note, c;
    int32_t i;
    char m[24];
    if (mod < 0 || seq_held < 0 || !(w = seq_grid_held(map, mod)))
        return;
    note = (w >> 12) & 127u;
    if ((w >> 26 & 31u) == ENG_NOTE_COND) {
        c = eng_steps_cond((uint32_t)mod, (uint32_t)seq_held, note);
        for (i = 0; i < SEQ_CONDS && seq_cond_at(i) != c; i++)
            ;
        i += 19;
    } else
        i = (int32_t)(w >> 26 & 31u);
    int32_t next = clampi(i - clicks, 0, 19 + SEQ_CONDS - 1);
    if (map < 0 && !vp_pitches()) {
        (void)vp_chord_data(mod, next, 0, 0);
        return;
    }
    if (next == i && map < 0)
        return;
    i = next;
    vp_begin();
    if (i < 20) {
        if ((w >> 26 & 31u) == ENG_NOTE_COND)
            (void)eng_steps_cond_set((uint32_t)mod, (uint32_t)seq_held, note, 0);
        if ((w = eng_steps_note((uint32_t)mod, (uint32_t)seq_held, note)) != 0u)
            eng_steps_overdub((uint32_t)mod, (w & ~(31u << 26)) | (uint32_t)i << 26);
        put0(put_int(put(m, "CHANCE "), 100 - 5 * i), "%");
    } else if (eng_steps_cond_set((uint32_t)mod, (uint32_t)seq_held, note, seq_cond_at(i - 19)) < 0) {
        ui_msg("TRACK FULL: 256 NOTES", 1500);
        return;
    } else
        seq_cond_name(put(m, "COND "), seq_cond_at(i - 19))[0] = 0;
    if (map < 0)
        seq_roll_show((int32_t)note, 0);
    seq_sync(mod);
    if (!hs_want())                              /* (MODERN: its cap shows it, D-1944) */
        ui_msg(m, 1000);
    ui_rows();
}
/* A single pitch carries its condition and timing, never the step's locks. */
static __attribute__((noinline)) int vp_shift_note(int mod, uint32_t note, uint32_t to, int keep)
{
    uint32_t w[TRACK_NOTES_MAX + 3u], k = (uint32_t)seq_held, m = 0, len = (uint32_t)seq_len(mod);
    const uint32_t *ws;
    int i, nn = eng_steps_notes((uint32_t)mod, &ws);
    for (i = 0; i < nn; i++) {
        uint32_t y = ws[i];
        if ((y >> 12 & 127u) == note) {
            if ((y & 63u) == to)
                continue;
            if ((y & 63u) == k) {
                if (keep)
                    w[m++] = y;
                if ((y >> 19 & 127u) && !eng_note_drone(y))
                    y = (y & ~ENG_NOTE_WRAP) | (to + (y >> 6 & 63u) >= len ? ENG_NOTE_WRAP : 0u);
                y = (y & ~63u) | to;
            }
        }
        w[m++] = y;
    }
    if (m > TRACK_NOTES_MAX) {
        seq_msg_due = "TRACK FULL: 256 NOTES";
        return 0;
    }
    vp_begin();
    return sr_edit_put(mod, w, m);
}

/* A copy leaves selection and cursor alone. A move takes both to the new step. */
static void vp_shift(int mod, uint32_t note, uint32_t to, int keep)
{
    uint32_t k = (uint32_t)seq_held;
    if (note == 128u) {
        vp_begin();
        int rc = pl_step_transfer((uint32_t)mod, k, to, keep);
        if (rc <= 0) {
            if (!rc)
                seq_say("STEP ", (int32_t)to + 1, " IS TAKEN");
            else
                seq_msg_due = rc == -1 ? MSG_NOTE_MEMORY_FULL : rc == -2 ? "NO ROOM FOR MORE LOCKS" :
                              rc == -3 ? "STEP EMPTY" : "PATCH FULL";
            return;
        }
        ui_rows();
    } else {
        if (!vp_shift_note(mod, note, to, keep))
            return;
        if (!keep && seq_map() < 0)
            seq_roll_show((int32_t)note, 0);
    }
    if (keep)
        return;
    if (vp_from < 0)
        vp_from = (int8_t)k;
    seq_held = (int8_t)to;
    sr_k = (uint8_t)to;
    if (seq_pg != to / 16u) {
        seq_pg = (uint8_t)(to / 16u);
        ui_dirty = 2;
    }
}
/* A whole step (128, outside the pitch range) needs a free column. A single note needs just its cell. */
static void vp_move(int32_t clicks)
{
    int mod = seq_module(), d = clicks < 0 ? -1 : 1, to = seq_held, len;
    uint32_t w, note;
    if (mod < 0 || to < 0)
        return;
    seq_held_undo(mod);
    if (seq_map() < 0 && !vp_pitches()) {
        if (!eng_step_occupied((uint32_t)mod, (uint32_t)to))
            return;
        note = 128u;
    } else {
        if (!(w = vp_word(mod, to)))
            return;
        note = NW_NOTE(w);
    }
    len = seq_len(mod);
    for (; clicks && to + d >= 0 && to + d < len; clicks -= d) {
        if (note == 128u ? eng_step_occupied((uint32_t)mod, (uint32_t)(to + d)) :
                           eng_steps_note((uint32_t)mod, (uint32_t)(to + d), note)) {
            seq_say("STEP ", to + d + 1, " IS TAKEN");
            break;
        }
        to += d;
    }
    if (to != seq_held)
        vp_shift(mod, note, (uint32_t)to, 0);
}
/* SAVE's white key names the destination, not a second pitch. */
static void vp_copy_to(uint32_t n)
{
    int mod = seq_module(), to = seq_pg * 16 + seq_wk(n);
    uint32_t note;
    if (!hand_on()) {
        seq_msg_due = sr_on ? MSG_END_STEP_M : MSG_STEP_WHERE_M;
        return;
    }
    if (to >= seq_len(mod) || to == seq_held)
        return;
    if (seq_map() < 0 && !vp_keys)
        note = 128u;
    else {
        uint32_t w = vp_word(mod, seq_held);
        if (!w) {
            seq_msg_due = vp_keys ? MSG_ONE_PITCH_M : MSG_NO_HIT_M;
            return;
        }
        note = NW_NOTE(w);
    }
    vp_shift(mod, note, (uint32_t)to, 1);
    vp_end();
}
static void vp_release(void)
{
    vp_keys = 0;
    vp_undo = 0;
    vp_from = -1;
}

/* MODERN: LFO then a key in a live take. Only starts under the playhead go, never a note sounding in
 * from an earlier step. Like a recorded note, the edit belongs to the take's undo, not a new one. */
static void erase_poll(void)
{
    int mod, pos;
    if (erase_key < 0)
        return;
    if (!(panel_held >> BTN_LFO & 1u) || !hc_taking() || seq_trk != erase_trk
        || !seq_mod_armed(mod = seq_module()) || pal_refuse()) {
        erase_key = -1;
        return;
    }
    if ((pos = eng_steps_pos((uint32_t)mod)) >= 0 && pos != erase_pos) {
        erase_pos = (uint8_t)pos;
        if (eng_steps_note((uint32_t)mod, (uint32_t)pos, erase_note)) {
            eng_steps_toggle((uint32_t)mod, (uint32_t)pos, erase_note, STEP_VEL);
            seq_sync(mod);
            ui_rows();
        }
    }
}
static void erase_key_down(uint32_t n)
{
    int map, row, p;
    char *name;
    if (!seq_mod_armed(seq_module())) {
        seq_msg_due = MSG_TRACK_NOT_RECORDING;
        return;
    }
    map = seq_map();
    p = sr_pitch(map, n);
    if (p < 0)
        return;
    erase_key = (int8_t)n;
    erase_trk = seq_trk;
    erase_note = (uint8_t)p;
    erase_pos = 0xFFu;
    name = put(seq_msg_buf, "ERASING ");
    if (map >= 0 && (row = drum_key_row(seq_rl_n, seq_black(n))) >= 0) {
        drum_row_name(seq_rl_map, seq_rl_row, (uint32_t)row, name);
        caps(name, name, str_len(name), 10u);
    } else
        seq_note_name(name, (uint32_t)p)[0] = 0;
    seq_msg_due = seq_msg_buf;
    erase_poll();                                /* (even a brief press takes the current step) */
}

/* EDIT + OCT- (MODERN): undo, only something done (NOTHING TO UNDO after an undo, which EDIT + OCT+ redoes) */
static void seq_undo_only(int redo)
{
    vp_release();
    if ((eng_undo_state() == ENG_UNDO_REDO) != redo) {
        seq_msg_due = redo ? MSG_NOTHING_TO_REDO : MSG_NOTHING_TO_UNDO;
        seq_msg_ms = 1200;
        return;
    }
    seq_undo_press();
}

/* SONG's white key n (MODERN, G1): entry n of the 16 on screen (OCT under a held verb: the next 16); side: n is the key
 * side's white key n (held_ui.c), else key n */
static int song_key(uint32_t n, int side)
{
    return song_pg * 16 + (side ? (int)n + 16 * (int)g1s.verb_pg : seq_wk(n));
}
/* SAVE held + white key n on SONG (MODERN, G1, D-1986): the selected entry copied over entry n of the 16 on screen (one
 * after the last: added), as a step is; one undo. None selected: SELECT AN ENTRY: HOLD SEL (the owner 2026-12-20) */
static void song_copy_to(uint32_t n)
{
    int k = song_key(n, 0), e;
    if (song_hand < 0 || song_hand >= song_len()) {
        ui_msg(MSG_ENTRY_WHERE_M, 1500);
        return;
    }
    if (k > song_len() || k >= ENG_SONG_LEN || k == song_hand) {
        seq_msg_due = "NO ENTRY HERE";
        return;
    }
    e = eng_song_get(song_sel, (uint32_t)song_hand);
    if (eng_song_get(song_sel, (uint32_t)k) == e)
        return;
    song_undo(SONG_UNDO_SAVE);
    (void)eng_song_put(song_sel, (uint32_t)k, (uint32_t)e & 0xFFu, (int8_t)(e >> 8));
    song_done(1);                                /* (the grid says it, D-1976) */
}

