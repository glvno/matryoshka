#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""The static conveyance study: how the FM-1 conveys its controls, from its controls table (conveyance.json, made from
web/src/controls.ts by conveyance.ts) and the screens the simulator draws for a set of pages (simtext.py), with no owner
in the loop. For every row of the table (a control's meaning in one or more states):
  1. its marking, walk-up or manual-level (marking.json: the rule, each row's reason and who decided it);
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
# the quick start's rows, read from help_ui.c help_quick_draw (its words to the row each names)
QUICK_ROW = {"devices": "devices", "device pages": "device-pages", "device presets": "device-presets", "patches": "patch",
             "tempo": "tempo", "adjust values": "adjust", "undo": "undo"}
_HELP_UI = open(os.path.join(S.ROOT, "firmware", "src", "help_ui.c")).read()
_QS = re.findall(r'"[^"~]*~([^"]+)"', re.search(r"help_quick_draw\(void\)\s*\{\s*static const char \*const R\[\d+\] = \{(.*?)\};", _HELP_UI, re.S).group(1))
QUICK = [QUICK_ROW[w] for w in _QS]                 # (a KeyError: the quick start names something QUICK_ROW lacks)
QUICK_WORDS = {QUICK_ROW[w]: w for w in _QS}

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

# ---- 1. walk-up or manual-level: the rule and each row's marking, its reason and who decided it (marking.json: the owner
# decided the 17 rows that were uncertain on 2026-12-13; the rest is proposed, for the owner to correct)
MARKING = json.load(open(os.path.join(HERE, "marking.json")))
RULE = MARKING["rule"]
MARK = {rid: (m["mark"], m["why"], m["by"]) for rid, m in MARKING["rows"].items()}

# ---- 3. the learning effort (the owner's rule, 2026-12-14): reading a screen costs line by line from the top of what is
# shown, in its reading order, and a line below the first screenful costs far more than one already on screen.
#   effort = ACTION x (actions to open the explaining screen + scroll actions) + lines read above the fold
#            + BELOW x lines read below the fold + SCROLL x scroll actions
# ACTION: a deliberate press or click against reading a short line (the keystroke-level model, Card, Moran & Newell 1980:
# a mental preparation and a press, about 1.6 s, is about two lines of two to four words). BELOW: NN/g's eyetracking
# (Fessenden, "Scrolling and Attention", 2018: 57 % of viewing time on the first screenful, 17 % on the second, a third
# of it): a line in the second screenful is about 57 / 17 = 3.4 times less likely to be read, so it costs 3.4 lines.
# SCROLL: each scroll action costs as much again (the interaction cost NN/g names as why lower content is seen less).
# "no fold penalty" is the alternative that shows how much of the ranking the fold decides.
EFFORT = {"default": {"action": 2.0, "below": 3.4, "scroll": 3.4}, "no fold penalty": {"action": 2.0, "below": 1.0, "scroll": 0.0}}
SHEET_VIS = 8                                       # help_ui.c HC_VIS: the sheet's rows on one screen (its tab line above them)
GUIDE_VIS = 12                                      # menu.c MAN_VIS: the GUIDE's lines on one screen (the area's bar above them)


def effort(path, k):
    w = EFFORT[k]
    return round(w["action"] * (path["open"] + path["scrolls"]) + path["above"] + w["below"] * path["below"] + w["scroll"] * path["scrolls"], 1)


SIDE_TITLE = "SEQ HELD +"                          # messages.h MSG_SEQ_HELD: the sidebar's title


def side_rows(page):
    """SEQ's sidebar on a page (help_ui.c seq_side_rows, #1932): the rows held with SEQ that work there, EVERYWHERE's then
    the state's, in the sheet's order; those the page's sheet shows are the ones whose condition holds (the same
    conditions). [] where holding SEQ shows no sidebar"""
    out = []
    for rid in page["sheet_everywhere"] + page["sheet_state"]:
        if rid and ROWS[rid]["gesture"].get("hold") == "SEQ" and rid not in out:
            out.append(rid)
    return out


def screen_lines(scr):
    """A screen's texts as the lines a person reads, top to bottom (texts at the same height joined)"""
    by = {}
    for y, x, t in scr:
        by.setdefault(y // 6, []).append((x, t))
    return [" ".join(t for _, t in sorted(v)) for _, v in sorted(by.items())]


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
        held = S.run(p["prefix"] + ["down SEQ", "wait 700"])["now"] if not p.get("sheet_from") else None
        side_seen = [t for _, _, t in held] if held else pages[src["id"]]["side_seen"]
        pages[p["id"]] = {**p, "screen": txt, "lines": screen_lines(scr["settled"]), "side_seen": side_seen, "hint_rows": S.hint_rows(scr["settled"]), "sheet_state": st, "sheet_everywhere": ev, "sheet_title": title,
                          "leds": scr["leds"]}
        pg = pages[p["id"]]
        cand = side_rows(pg)                            # (the sidebar is open when its title or any of its words show: the
        pg["side"] = cand if SIDE_TITLE in side_seen or any(ROWS[r]["side"].split(" ", 1)[1] in side_seen for r in cand) else []   # text loses some)
        words = [ROWS[r]["side"] for r in pg["side"]]
        seen_words = [w for w in words if w.split(" ", 1)[1] in side_seen]
        pg["side_text_missing"] = [w for w in words if w not in seen_words]   # (rows the screen's text lost; see README)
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
            paths = []                                  # each way to an explaining screen: its actions and the lines read
            if rid in pg["side"]:                     # SEQ held alone a moment: the sidebar, read down from its title
                paths.append({"via": "SEQ-held sidebar line %d" % (pg["side"].index(rid) + 1), "open": 1, "scrolls": 0,
                              "above": 1 + pg["side"].index(rid) + 1, "below": 0})
            if rid in pg["hint_rows"]:
                words = [it["text"] for h in C["hints"] for it in h["items"] if rid in it["rows"]] + [h["text"] for h in C["hintRows"] if h["id"] == rid]
                n = next(i for i, ln in enumerate(pg["lines"]) if any(w in ln for w in words)) + 1
                paths.append({"via": "hint line", "open": 0, "scrolls": 0, "above": n, "below": 0})
            if pid == "power-on" and rid in QUICK:
                n = next(i for i, ln in enumerate(pg["lines"]) if ln.endswith(QUICK_WORDS[rid])) + 1
                paths.append({"via": "quick start", "open": 0, "scrolls": 0, "above": n, "below": 0})
            if on_state or on_ev:
                i = (pg["sheet_state"] if on_state else pg["sheet_everywhere"]).index(rid)
                paths.append({"via": "sheet" + ("" if on_state else " EVERYWHERE") + " row %d" % (i + 1), "open": 1 + (0 if on_state else 1),
                              "scrolls": max(0, i + 1 - SHEET_VIS), "above": 1 + min(i + 1, SHEET_VIS), "below": max(0, i + 1 - SHEET_VIS)})
            for x in paths:
                x["dist"] = x["open"] + x["scrolls"]
                x["effort"] = {k: effort(x, k) for k in EFFORT}
            g = ge = None
            if rid in concept:                          # the GUIDE: GLO, SELECT to SYSTEM, ALGO to GUIDE, then its lines to the
                L = guide_line[concept[rid]]            # end of the idea's section
                end = next((j for j in range(L + 1, len(C["guide"])) if C["guide"][j].startswith("#")), len(C["guide"]))
                gp = {"open": (0 if pg["state"] == "menu" else 1) + 2, "scrolls": max(0, end - GUIDE_VIS), "above": 1 + min(end, GUIDE_VIS),
                      "below": max(0, end - GUIDE_VIS)}
                g, ge = gp["open"] + gp["scrolls"], {k: effort(gp, k) for k in EFFORT}
            off = "left off the sheet: another row there does the same (D-916)"
            best = min(paths, key=lambda x: x["effort"]["default"]) if paths else None
            bar = any(b["page"] == pid for b in bar_ok.get(rid, []))
            here.append({"page": pid, "dist": min((x["dist"] for x in paths), default=None),
                         "effort": {k: min(x["effort"][k] for x in paths) for k in EFFORT} if paths else None,
                         "via": best["via"] if best else off if not r["listed"] else "nowhere on the FM-1",
                         "all": [(x["via"], x["dist"]) for x in paths], "paths": paths, "guide": g, "guide_effort": ge, "bar": bar,
                         "named": "hint" if rid in pg["hint_rows"] else "sidebar" if rid in pg["side"] else "quick start" if pid == "power-on" and rid in QUICK else "bar" if bar else "none"})
        if not here:
            continue
        ds = [h["dist"] for h in here if h["dist"] is not None]
        worst = max(ds) if ds else None
        per[rid] = {"id": rid, "gesture": r["gestureText"], "does": r["does"], "pages": here,
                    "min": min(ds) if ds else None, "median": statistics.median(ds) if ds else None, "max": worst,
                    "unreachable": [h["page"] for h in here if h["dist"] is None], "listed": r["listed"],
                    "worst": [h["page"] for h in here if h["dist"] == worst] if ds else [h["page"] for h in here],
                    "guide": concept.get(rid), "guide_min": min((h["guide"] for h in here if h["guide"] is not None), default=None),
                    "mark": MARK.get(rid, ("unmarked", "not in marking.json", ""))}
        for k in EFFORT:                                # the learning effort over the pages where it applies
            es = [h["effort"][k] for h in here if h["effort"]]
            top = max(es) if es else None
            per[rid].setdefault("effort", {})[k] = {"min": min(es) if es else None, "median": round(statistics.median(es), 1) if es else None, "max": top,
                                                     "worst": [h["page"] for h in here if h["effort"] and h["effort"][k] == top]}
        per[rid]["guide_effort"] = min((h["guide_effort"]["default"] for h in here if h["guide_effort"]), default=None)
        # 4. conveyance
        jit = sorted({h["page"] for h in here if any(v[0] == "hint line" for v in h["all"])})
        side = sorted({h["page"] for h in here if any(v[0].startswith("SEQ-held sidebar") for v in h["all"])})
        bars = [b["page"] for b in bar_ok.get(rid, [])]
        places = []
        if jit:
            places.append("hint line (%s)" % ", ".join(jit))
        if side:
            places.append("SEQ-held sidebar (%s)" % ", ".join(side))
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
        n_on = len(jit) + len(side) + len(bars) + (rid in toasts) + (rid in QUICK) + bool(r["listed"] and (r["sheet"] or r["everywhere"]))
        if jit or bars or side:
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
            "unmarked": sorted(set(per) - set(MARK)), "guide_lines": guide_line, "effort_settings": EFFORT, "effort_rank": rank_change(per)}


def tau(a, b):
    """Kendall's tau between two orders of the same ids"""
    pa, pb = {x: i for i, x in enumerate(a)}, {x: i for i, x in enumerate(b)}
    n = len(a)
    s = sum(1 if (pa[x] - pa[y]) * (pb[x] - pb[y]) > 0 else -1 if (pa[x] - pa[y]) * (pb[x] - pb[y]) < 0 else 0 for i, x in enumerate(a) for y in a[i + 1:])
    return round(s / (n * (n - 1) / 2), 2) if n > 1 else 1.0


def rank_change(per):
    """How the order by worst learning effort moves between the settings, and against the old step count (the ranking's
    sensitivity): for the walk-up rows and for every row the FM-1 explains somewhere"""
    out = {}
    for name, keep in (("walk-up", lambda r: r["mark"][0] == "walk-up"), ("all", lambda r: True)):
        rs = [r for r in per.values() if keep(r) and r["effort"]["default"]["max"] is not None]
        order = {k: [r["id"] for r in sorted(rs, key=lambda r: (-r["effort"][k]["max"], -r["effort"][k]["median"], r["id"]))] for k in EFFORT}
        order["steps (old distance)"] = [r["id"] for r in sorted(rs, key=lambda r: (-r["max"], -r["median"], r["id"]))]
        d = order["default"]
        out[name] = {"order": order, "n": len(d),
                     "vs": {k: {"kendall_tau": tau(d, o), "top10_shared": len(set(d[:10]) & set(o[:10])),
                                "moved_most": [x for x in sorted(d, key=lambda x: -abs(d.index(x) - o.index(x))) if d.index(x) != o.index(x)][:5]} for k, o in order.items() if k != "default"}}
    return out

def main():
    a = run()
    if a["bar_failed"]:
        print("analyze: these screen-naming claims no longer hold: %s" % a["bar_failed"], file=sys.stderr)
    json.dump(a, open(os.path.join(HERE, "analysis.json"), "w"), indent=1, default=sorted)
    open(os.path.join(HERE, "analysis.json"), "a").write("\n")
    print("rows %d, rules (control meanings) %d, unmarked %s" % (a["rows_total"], a["rules_total"], a["unmarked"]))
    sys.exit(1 if a["bar_failed"] or a["unmarked"] else 0)


if __name__ == "__main__":
    main()
