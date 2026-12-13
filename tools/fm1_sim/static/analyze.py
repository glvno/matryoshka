#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""The static conveyance study: how the FM-1 conveys its controls, from its controls table (conveyance.json, made from
web/src/controls.ts by conveyance.ts) and the screens the simulator draws for a set of pages (simtext.py), with no owner
in the loop. For every row of the table (a control's meaning in one or more states):
  1. a proposed marking, walk-up or manual-level (MARK below, the rule in RULE), for the owner to correct;
  2. the meanings each physical control has across the states, held buttons and conditions, and whether the screen names
     each where it applies (the page's hint line, or the bar / the rows naming what it moves, or nothing);
  3. the information distance: the fewest owner actions from a page to a screen that explains it (0 on the page's hint
     line or the quick start; else the controls sheet: OCT- + OCT+, ALGO to the EVERYWHERE tab, SELECT a row a click, at
     the row's real place on that page's sheet, read from the simulator); GUIDE (ideas only, never controls) apart;
  4. how its explanation is presented: just in time, repeated, transient (a message), up front once (the quick start),
     persistent (the sheet only), ranked by a heuristic from the evidence (page.py states it).
  tools/fm1_sim/static/analyze.py   writes analysis.json beside it"""
import json, os, re, statistics, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.dirname(HERE))
import simtext as S  # noqa: E402
from goals import GROOVES, HOUSE, HOUSE1, KIT909, RIFF, SONG_PLAYING  # noqa: E402

C = S.CONV
ROWS = {r["id"]: r for r in C["rows"]}
STATES = [s for s in C["states"] if s != "sandbox"]      # (the editor's mode: no owner meets it on the FM-1 alone)
MSGS = open(os.path.join(S.ROOT, "firmware", "src", "messages.h")).read()

# ---- the pages: a representative FM-1 for each state (and a few of its conditions), as the simulator draws it
PAGES = [
    {"id": "power-on", "state": "device", "what": "power-on: the quick start over MONOLITH D's first page", "prefix": []},
    {"id": "device", "state": "device", "what": "a device page (MONOLITH D)", "prefix": ["press HOME"]},
    {"id": "device-kit", "state": "device", "what": "a device page of a drum kit (909 KIT)", "prefix": KIT909[:-1]},
    {"id": "device-rec", "state": "device", "what": "a device page while REC records its track", "prefix": RIFF + ["press HOME", "press PLAY", "press REC"]},
    {"id": "env", "state": "env", "what": "the environment (ENV)", "prefix": ["press HOME", "press ENV"]},
    {"id": "drum", "state": "drum", "what": "the drum grid (909 KIT), empty", "prefix": KIT909},
    {"id": "drum-held", "state": "drum", "what": "the drum grid with a step held", "prefix": HOUSE1 + ["keydown 1"], "sheet_from": "drum"},
    {"id": "drum-rec", "state": "drum", "what": "the drum grid while REC records", "prefix": HOUSE + ["press REC"]},
    {"id": "roll", "state": "roll", "what": "the piano roll (MONOLITH D)", "prefix": ["press HOME", "press SEQ"]},
    {"id": "step", "state": "step", "what": "step record", "prefix": ["press HOME", "press SEQ", "press REC"]},
    {"id": "live", "state": "live", "what": "a live take", "prefix": RIFF + ["press PLAY", "press REC"]},
    {"id": "song", "state": "song", "what": "the SONG page", "prefix": GROOVES + ["press SEL"]},
    {"id": "song-playing", "state": "song", "what": "the SONG page while the song plays", "prefix": SONG_PLAYING},
    {"id": "menu", "state": "menu", "what": "the settings menu (GLO), TIME > TEMPO", "prefix": ["press GLO"]},
]
QUICK = ["devices", "device-pages", "device-presets", "patch", "tempo", "adjust"]   # help_ui.c help_quick_draw's six rows

# the screen naming what a control moves, outside the hint line: (row, {page: regex one of its texts must match}, why)
SEQ_PAGES = ["drum", "drum-held", "drum-rec", "roll", "live"]
BAR = [
    ("adjust", {"device": r"^TUNE$", "device-kit": r"^TOTAL ACCENT$", "device-rec": r"^TUNE$"}, "the page's four rows are named, in the knobs' colours"),
    ("devices", {"device": r"^MONOLITH D$", "device-kit": r"^909 KIT$", "device-rec": r"^MONOLITH D$"}, "the top bar names the device in focus"),
    ("device-pages", {"device": r"^CONTROLLERS$", "device-kit": r"^ACCENT FLAM$", "device-rec": r"^CONTROLLERS$"}, "the top bar names the page"),
    ("octave", {"device": r"^= OCT =$", "device-rec": r"^= OCT =$", "menu": r"^= OCT =$"}, "the footer shows the octave"),
    ("drum-bank", {"device-kit": r"^ROWS 1-11$"}, "the footer shows the drum rows the black keys play"),
    ("env-rows", {"env": r"^ARPEGGIATOR$"}, "the page lists the devices SELECT walks"),
    ("menu-areas", {"menu": r"^TIME$"}, "the top bar names the area"),
    ("menu-pages", {"menu": r"^TEMPO$"}, "the top bar names the page"),
    ("menu-set", {"menu": r"^COUNT-IN$"}, "the page's rows are named, in the knobs' colours"),
    ("pattern", {p: r"\bP01$" for p in SEQ_PAGES}, "the top bar shows the pattern number"),
    ("track", {p: r"^TRACK 1/1" for p in SEQ_PAGES}, "the track line names the track"),
    ("roll-view", {"roll": r"G#3-D#4", "live": r"G#3-D#4"}, "the top bar names the pitches shown"),
    ("song-play", {"song": r"K4 RIGHT: SONG", "song-playing": r"K4 LEFT: PATTERN"}, "the song line names K4"),
    ("song-add", {"song": r"K1: ADD", "song-playing": r"K1: ADD"}, "the END row names K1"),
]
# messages that name a control while they show (messages.h), each: (row, message names, when it shows)
TOASTS = [
    ("tempo", ["MSG_TEMPO", "MSG_TURN_PRESET"], "PLAY held alone a moment: TEMPO 120: TURN PRESET"),
    ("patch", ["MSG_NONE_PATCHES"], "PRESET on a device with no presets: NONE. HOME+PRESET: PATCHES"),
    ("store", ["MSG_NONE_YET"], "PRESET on an assembly with no presets yet: NONE YET: ENV+SAVE STORES"),
    ("palette-save", ["MSG_PAL_EMPTY", "MSG_PAL_HOLD_TO_SAVE"], "an empty palette entry: ... EMPTY: HOLD KEY"),
    ("arm", [], "REC held alone a moment: ARM: and the tracks by black key (panel.c)"),
    ("undo", ["MSG_UNDONE"], "after an undo: UNDONE: SEQ+GLO REDOES"),
    ("clear", ["MSG_CLEAR", "MSG_REC_AGAIN"], "SEQ + REC: CLEAR name? REC AGAIN"),
    ("song-delete", ["MSG_REC_AGAIN"], "SEQ + REC on the SONG page: ... REC AGAIN"),
    ("clear-all", ["MSG_CLEAR_ALL"], "SEQ + HOME: CLEAR ALL? HOME AGAIN"),
    ("menu-run", ["MSG_HOLD_GLO"], "an armed UPDATE / RESET / CLEAR ALL row: HOLD GLO 2 S"),
    ("learn-row", ["MSG_LEARN_TURN"], "learn mode: LEARN: TURN A KNOB"),
    ("tap-tempo", ["MSG_TAP"], "the first tap: TAP: TAP AGAIN"),
]
# the GUIDE heading that explains the idea behind a row (it lists no controls: the sheet does)
GUIDE = {"PATCH": ["patch", "menu-patches", "save", "menu-save"], "GLOBAL TEMPO": ["tempo", "tap-tempo"],
         "DEVICE": ["devices", "env-rows"], "PAGE": ["device-pages", "adjust", "fine", "list-pages", "list-home"],
         "PRESET": ["device-presets", "env-presets", "env-presets-algo", "store"], "SCENE": ["palette", "palette-save"],
         "TRACK": ["track", "mute", "solo", "clear"],
         "PATTERN": ["pattern", "pattern-copy", "pattern-new", "pattern-load", "pattern-browse", "pattern-double", "pattern-halve", "shift",
                     "track-knobs", "song-preset", "clear-all", "steps-page"],
         "P-LOCK": ["lock-pages", "lock-rows", "rec-lock", "rec-erase"],
         "SONG": ["song-page", "song-entry", "song-pattern", "song-add", "song-dup", "song-shift", "song-repeat", "song-play", "song-cue", "song-sel",
                  "song-delete", "song-back"],
         "STEP RECORD": ["step-record", "step-record-there", "sr-keys", "sr-chord", "sr-rest", "sr-cursor", "sr-back", "sr-back-sel", "sr-end",
                         "sr-live", "take", "rec", "rec-erase-notes", "take-erase"],
         "ROW PREVIEW": ["row-key"], "ARMING": ["arm", "arm-device", "arm-several", "env-arm"], "THE ENVIRONMENT": ["env"]}

# ---- 1. walk-up or manual-level: the rule, and a proposed marking with a reason for each row (the owner corrects it)
RULE = ("Walk-up: what a new owner needs in a first session to choose a sound, play it, start and stop, set the tempo, "
        "make a pattern (drum steps or step record), record a live take, switch patterns, keep the work (SAVE) and find "
        "the way back (HOME, the controls sheet). Manual-level: everything that refines a pattern (per-step detail, P-locks, "
        "conditions, ratchets, micro timing), arranges (songs), performs (fills, mutes, the palette), routes (arming, the "
        "environment, MIDI learn) or repairs in bulk (clear all, halve, shift). Uncertain: a plausible first-session need "
        "the rule does not settle.")
W, M, U = "walk-up", "manual", "uncertain"
MARK = {
    "play": (W, "start and stop: the first thing anyone does"), "rec": (W, "record a live take, on any page"),
    "save": (W, "keep what you made"), "home": (W, "the way back from anywhere"), "glo": (U, "settings: count-in and quantize live there, but no first-session goal needs them"),
    "env": (M, "the environment: layers and routing"), "seq": (W, "the way into the sequencer"), "seq-back": (W, "the way out of the sequencer"),
    "octave": (W, "reach the notes you want"), "drum-bank": (M, "kits of more than 11 rows only"), "tempo": (W, "set the tempo"),
    "tap-tempo": (M, "a second way to set the tempo"), "patch": (W, "choose a sound"), "palette": (M, "performance recall"),
    "palette-save": (M, "performance recall"), "store": (M, "storing a device's values as a preset"), "arm": (U, "needed only when the keys reach the wrong device or track"),
    "mute": (M, "performance: mutes"), "solo": (M, "performance: solos"), "play-once": (M, "recording a whole take into a recorder"),
    "fill": (M, "performance: fills need FILL conditions first"), "fill-latch": (M, "performance: a latched fill"),
    "undo": (U, "first sessions make mistakes; is undo something a new owner should find unaided?"), "out-35mm": (M, "recording over USB audio"),
    "list-home": (M, "patch buttons' page lists"), "devices": (W, "the quick start's first row: move between the patch's devices"),
    "list-pages": (M, "patch buttons' page lists"), "device-pages": (W, "the quick start: a device's pages"),
    "device-presets": (W, "the quick start: a device's stored sounds"), "adjust": (W, "the quick start: turn a value"),
    "rec-lock": (M, "P-locks recorded live"), "rec-erase": (M, "P-locks erased live"), "rec-erase-notes": (M, "erasing notes while recording"),
    "learn-row": (M, "MIDI learn"), "learn-mode": (M, "MIDI learn"), "learn-end": (M, "MIDI learn"), "fine": (M, "fine adjustment"),
    "arm-device": (U, "a patch with several instruments needs it to play the second one"), "fx-switch": (M, "effects on and off"),
    "arm-several": (M, "layers and splits"), "chord-quality": (M, "the Harmonizer's chord buttons"), "chord-add": (M, "the Harmonizer's chord buttons"),
    "chord-inversion": (M, "the Harmonizer's inversion keys"), "env-rows": (M, "the environment"), "env-first-page": (M, "the environment"),
    "env-presets": (M, "the environment"), "env-presets-algo": (M, "the environment"), "env-arm": (M, "the environment: layers"),
    "fx-open": (U, "reaching the effects: a natural first tweak, not needed to make music"),
    "roll-keys": (W, "play notes on the piano roll"), "step": (W, "drum steps on and off"), "row-key": (W, "pick the drum to program"),
    "row-select": (M, "a second way to pick a row"), "roll-view": (U, "notes outside the 8 pitches shown are invisible without it"),
    "roll-pitch": (M, "fine view control"), "pen": (M, "view control"), "steps-page": (U, "only for patterns longer than 16 steps"),
    "drum-bank-seq": (M, "kits of more than 8 rows"), "track": (U, "patches with several tracks only"), "pattern": (W, "switch patterns"),
    "accent": (U, "named on the drum hint line, but not needed for a first beat"), "tie": (M, "per-step detail"), "row-drone": (M, "per-step detail"),
    "step-record": (W, "enter a melody note by note"), "step-record-there": (M, "step record from a chosen step: editing"),
    "held-velocity": (M, "per-step detail"), "held-chance-select": (M, "per-step detail"), "held-cond": (M, "trig conditions"),
    "held-ratchet": (M, "ratchets"), "held-micro": (M, "micro timing"), "held-row-offset": (M, "per-row feel"),
    "lock-pages": (M, "P-locks"), "lock-rows": (M, "P-locks"), "song-page": (M, "songs"), "pattern-new": (M, "the pattern store"),
    "pattern-load": (M, "the pattern store"), "pattern-copy": (U, "a second pattern to switch to is easiest as a copy of the first"),
    "clear": (U, "starting a track over is common in a first session"), "clear-all": (M, "bulk repair"), "pattern-browse": (M, "the pattern store"),
    "pattern-double": (M, "lengthening a pattern"), "pattern-halve": (M, "shortening a pattern"), "shift": (M, "moving notes in time"),
    "track-knobs": (U, "length, rate and swing: swing is a first-session wish for many"), "sr-keys": (W, "write notes in step record"),
    "sr-preview-off": (M, "note preview"), "sr-preview-on": (M, "note preview"), "sr-chord": (U, "chords in step record"),
    "sr-rest": (W, "rests in step record"), "sr-accent": (M, "accents in step record"), "sr-cursor": (U, "moving the cursor without writing"),
    "sr-back": (W, "fix a wrong note while entering"), "sr-back-sel": (M, "drum grids of 10 rows or more"),
    "sr-live": (U, "from step record straight into a live take"), "sr-end": (W, "leave step record"), "take": (W, "record notes live"),
    "take-accent": (M, "accents while recording"), "take-erase": (M, "erasing notes while recording"),
    "song-entry": (M, "songs"), "song-pattern": (M, "songs"), "song-add": (M, "songs"), "song-dup": (M, "songs"), "song-shift": (M, "songs"),
    "song-repeat": (M, "songs"), "song-play": (M, "songs"), "song-cue": (M, "the song queue"), "song-sel": (M, "songs"), "song-preset": (M, "songs"),
    "song-delete": (M, "songs"), "song-back": (M, "songs"), "menu-areas": (U, "only to reach a setting"), "menu-pages": (U, "only to reach a setting"),
    "menu-scroll": (M, "the GUIDE"), "menu-set": (U, "only to change a setting"), "menu-patches": (M, "a second way to change patch"),
    "menu-save": (M, "saving from the menu"), "menu-back": (W, "the way out of the menu"), "menu-run": (M, "update and factory reset"),
}

# ---- the sheet as the simulator draws it


def tokens(g):
    """A row's gesture as the sheet writes it (help_ui.c, controls.ts gestureSpec): K1..K4 are drawn as dots, no text"""
    part = lambda p: (p["button"] if "button" in p else p["encoder"] if "encoder" in p else "" if "knobs" in p
                      else {"white": "WHITE", "black": "BLACK" + (" %d" % p["n"] if p.get("n") else ""), "any": "ANY KEY", "keys": "KEYS",
                            "top": "TOP 3"}.get(p["key"], "keys together"))
    out = []
    if g.get("first"):
        out += [g["first"], "then"]
    if g.get("how") == "hold 2 s" and g.get("join") != "together":
        out.append("hold")
    if g.get("hold") == "step":
        out.append("hold step +")
    elif g.get("hold") == "row":
        out.append("hold row +")
    elif g.get("hold"):
        out += [g["hold"], "+"]
    sep = {"list": " ", "together": " + "}.get(g.get("join"), " / ")
    out.append(sep.join(x for x in map(part, g["do"]) if x))
    out += [{"tap": "tap", "twice": "twice", "held": "held", "hold 1 s": "1 s", "hold 2 s": "2 s"}.get(g.get("how"), "")]
    if g.get("where"):
        out.append(g["where"])
    return re.sub(r"\s+", " ", " ".join(x for x in out if x)).strip()


def sheet_rows(page, tab):
    """The page's sheet tab as row ids in the order shown (None for a line no row matches: a patch button's)"""
    want = [i for i in C["tabs"][page["state"]]["everywhere" if tab else "state"] if i in ROWS and ROWS[i]["listed"]]
    got = S.sheet(page["prefix"], tab)
    out, k = [], 0
    for ln in got["lines"]:
        ln = re.sub(r"\s+", " ", ln).strip()
        hit = None
        for j in range(k, len(want)):
            r = ROWS[want[j]]
            t, d = tokens(r["gesture"]), r["doesIn"][page["state"]]
            if ln in (t + " " + d, t, d) or (d and ln.endswith(d) and ln.startswith(t[:4])):
                hit, k = want[j], j + 1
                break
        out.append(hit)
    return out, got["title"]


def run():
    pages = {}
    for p in PAGES:
        scr = S.run(p["prefix"])
        txt = [t for _, _, t in scr["settled"]]
        src = next(q for q in PAGES if q["id"] == p.get("sheet_from", p["id"]))
        if src is p:
            st, title = sheet_rows(p, 0)
            ev, _ = sheet_rows(p, 1)
        else:
            st, ev, title = pages[src["id"]]["sheet_state"], pages[src["id"]]["sheet_everywhere"], pages[src["id"]]["sheet_title"]
        pages[p["id"]] = {**p, "screen": txt, "hint_rows": S.hint_rows(scr["settled"]), "sheet_state": st, "sheet_everywhere": ev, "sheet_title": title,
                          "leds": scr["leds"]}
        print("page %-12s %2d texts, hint rows %s, sheet %d + %d lines (%d unmatched)" % (p["id"], len(txt), pages[p["id"]]["hint_rows"], len(st), len(ev),
                                                                                       st.count(None) + ev.count(None)), file=sys.stderr)
    bar_ok, bar_bad = {}, []
    for rid, where, why in BAR:
        for pid, rx in where.items():
            if any(re.search(rx, t) for t in pages[pid]["screen"]):
                bar_ok.setdefault(rid, []).append({"page": pid, "why": why})
            else:
                bar_bad.append([rid, pid, rx])
    toasts = {}
    for rid, msgs, when in TOASTS:
        for m in msgs:
            if not re.search(r"#define %s\b" % m, MSGS):
                raise SystemExit("analyze: messages.h has no %s" % m)
        toasts[rid] = when
    guide_line = {h: next(i for i, l in enumerate(C["guide"]) if l == "#" + h) for h in GUIDE}
    concept = {rid: h for h, ids in GUIDE.items() for rid in ids}

    # where each row applies, and its distance there
    per = {}
    for rid, r in ROWS.items():
        if "sandbox" in r["sheet"] or "sandbox" in r["everywhere"] and len(r["everywhere"]) == 1:
            continue
        here = []
        for pid, pg in pages.items():
            s = pg["state"]
            on_state = rid in pg["sheet_state"]
            on_ev = rid in pg["sheet_everywhere"]
            applies = on_state or on_ev or (not r["listed"] and (s in r["sheet"] or s in r["everywhere"]) and not r["when"])
            if pid in ("drum-held",) and rid.startswith(("held-", "lock-")):
                applies = True
            if not applies:
                continue
            via = []
            if rid in pg["hint_rows"]:
                via.append(("hint line", 0))
            if pid == "power-on" and rid in QUICK:
                via.append(("quick start", 0))
            if on_state or on_ev:
                i = (pg["sheet_state"] if on_state else pg["sheet_everywhere"]).index(rid)
                via.append(("sheet" + ("" if on_state else " EVERYWHERE") + " row %d" % (i + 1), 1 + (0 if on_state else 1) + max(0, i - 7)))
            g = None
            if rid in concept:
                g = (0 if pg["state"] == "menu" else 1) + 2 + max(0, guide_line[concept[rid]] - 11)
            off = "left off the sheet: another row there does the same (D-916)"
            best = min(via, key=lambda v: v[1]) if via else (off if not r["listed"] else "nowhere on the FM-1", None)
            bar = any(b["page"] == pid for b in bar_ok.get(rid, []))
            here.append({"page": pid, "dist": best[1], "via": best[0], "all": via, "guide": g, "bar": bar,
                         "named": "hint" if rid in pg["hint_rows"] else "quick start" if pid == "power-on" and rid in QUICK else "bar" if bar else "none"})
        if not here:
            continue
        ds = [h["dist"] for h in here if h["dist"] is not None]
        worst = max(ds) if ds else None
        per[rid] = {"id": rid, "gesture": r["gestureText"], "does": r["does"], "pages": here,
                    "min": min(ds) if ds else None, "median": statistics.median(ds) if ds else None, "max": worst,
                    "unreachable": [h["page"] for h in here if h["dist"] is None], "listed": r["listed"],
                    "worst": [h["page"] for h in here if h["dist"] == worst] if ds else [h["page"] for h in here],
                    "guide": concept.get(rid), "guide_min": min((h["guide"] for h in here if h["guide"] is not None), default=None),
                    "mark": MARK.get(rid, (U, "not marked: add it to MARK"))}
        # 4. conveyance
        jit = sorted({h["page"] for h in here if any(v[0] == "hint line" for v in h["all"])})
        bars = [b["page"] for b in bar_ok.get(rid, [])]
        places = []
        if jit:
            places.append("hint line (%s)" % ", ".join(jit))
        if bars:
            places.append("named on the page (%s)" % ", ".join(bars))
        if rid in toasts:
            places.append("message: " + toasts[rid])
        if rid in QUICK:
            places.append("quick start")
        if r["listed"] and (r["sheet"] or r["everywhere"]):
            places.append("controls sheet")
        if rid in concept:
            places.append("GUIDE: " + concept[rid] + " (the idea)")
        n_on = len(jit) + len(bars) + (rid in toasts) + (rid in QUICK) + bool(r["listed"] and (r["sheet"] or r["everywhere"]))
        if jit or bars:
            kind, score = ("just in time, repeated", 5) if n_on >= 3 else ("just in time", 4)
        elif rid in toasts:
            kind, score = "transient (a message)", 3
        elif rid in QUICK:
            kind, score = "up front once (the quick start)", 2
        elif r["listed"] and (r["sheet"] or r["everywhere"]):
            kind, score = "persistent (the sheet only)", 1
        else:
            kind, score = "nowhere on the FM-1", 0
        nn = [h["named"] != "none" for h in here]
        per[rid].update(conveyance=kind, conveyance_score=score, places=places, n_on_fm1=n_on,
                        named="all" if all(nn) else "some" if any(nn) else "none",
                        named_pages=[h["page"] for h in here if h["named"] != "none"], unnamed_pages=[h["page"] for h in here if h["named"] == "none"])

    # 2. meanings per physical control
    phys = {}
    for rid, x in per.items():
        g = ROWS[rid]["gesture"]
        acting = set()
        for p in g["do"]:
            if "button" in p:
                acting.add(p["button"])
            elif "encoder" in p:
                acting.add(p["encoder"])
            elif "knobs" in p:
                acting |= {"K" + k for k in p["knobs"]}
            elif p["key"] == "white":
                acting.add("white keys")
            elif p["key"] == "black":
                acting.add("black keys")
            else:
                acting |= {"white keys", "black keys"}
        key = (g.get("hold"), g.get("first"), g.get("how"), g.get("where"), ROWS[rid]["effect"])
        states = sorted({pages[h["page"]]["state"] for h in x["pages"]}, key=STATES.index)
        for c in acting:
            m = phys.setdefault(c, {"control": c, "meanings": {}, "modifier_of": []})["meanings"]
            e = m.setdefault(key, {"rows": [], "states": set(), "gesture": x["gesture"], "does": x["does"], "when": set(), "on": [], "off": [], "how": set()})
            e["rows"].append(rid)
            e["states"] |= set(states)
            if ROWS[rid]["when"]:
                e["when"].add(ROWS[rid]["when"])
            e["on"] += x["named_pages"]
            e["off"] += x["unnamed_pages"]
            e["how"] |= {h["named"] for h in x["pages"] if h["named"] != "none"}
        for b in [g.get("hold"), g.get("first")]:
            if b and b not in ("step", "row"):
                phys.setdefault(b, {"control": b, "meanings": {}, "modifier_of": []})["modifier_of"].append(rid)
    controls = []
    for c, v in phys.items():
        ms = [{"rows": e["rows"], "states": sorted(e["states"], key=STATES.index), "gesture": e["gesture"], "does": e["does"],
               "named": "all" if not e["off"] else "some" if e["on"] else "none", "by": sorted(e["how"]), "named_on": e["on"], "unnamed_on": e["off"],
               "when": sorted(e["when"])} for e in v["meanings"].values()]
        unnamed = sum(1 if m["named"] == "none" else .5 if m["named"] == "some" else 0 for m in ms)
        controls.append({"control": c, "meanings": ms, "n": len(ms), "unnamed": unnamed, "score": len(ms) * unnamed,
                         "modifier_of": v["modifier_of"]})
    controls.sort(key=lambda x: (-x["score"], -x["n"], x["control"]))
    worst_pages = {}
    for x in per.values():
        for h in x["pages"]:
            if h["dist"] is None or h["dist"] >= 3:
                worst_pages.setdefault(h["page"], []).append(x["id"])
    return {"pages": {k: {kk: vv for kk, vv in v.items() if kk != "prefix"} | {"actions": len(v["prefix"])} for k, v in pages.items()},
            "rule": RULE, "rows": per, "controls": controls, "bar_failed": bar_bad, "rules_total": sum(c["n"] for c in controls),
            "rows_total": len(per), "far_by_page": {k: sorted(v) for k, v in worst_pages.items()},
            "unmarked": sorted(set(per) - set(MARK)), "guide_lines": guide_line}


def main():
    a = run()
    if a["bar_failed"]:
        print("analyze: these screen-naming claims no longer hold: %s" % a["bar_failed"], file=sys.stderr)
    json.dump(a, open(os.path.join(HERE, "analysis.json"), "w"), indent=1, default=sorted)
    open(os.path.join(HERE, "analysis.json"), "a").write("\n")
    print("rows %d, rules (control meanings) %d, unmarked %s" % (a["rows_total"], a["rules_total"], a["unmarked"]))
    sys.exit(1 if a["bar_failed"] else 0)


if __name__ == "__main__":
    main()
