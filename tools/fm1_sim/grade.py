#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Score a naive-owner session (build/fm1_sim/sessions/NAME) against a goal (goals.py): whether it reached it, from the
end state and what happened on the way (the state file's trace), the steps it took, and the log of predictions (each
one next to the screen that followed, for a reader to judge).
  tools/fm1_sim/grade.py GOAL [SESSION_DIR]
A session that began on a prepared FM-1 has its prefix in prefix.txt: its actions come first in actions.txt, and the
FM-1 as it left them is the start the checks compare with."""
import json, os, re, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import goals as G  # noqa: E402

SIM = os.environ.get("FM1_SIM_BIN") or os.path.join(HERE, "..", "..", "build", "fm1_sim", "fm1_sim")   # FM1_SIM_BIN: another build (a variant)
ROW = "C C C D E E D E F G C C C G G G E E E C C C G F E D C".split()   # the tune, in C (any key, any octave)
PC = {"C": 0, "C#": 1, "D": 2, "D#": 3, "E": 4, "F": 5, "F#": 6, "G": 7, "G#": 8, "A": 9, "A#": 10, "B": 11}
BEATS = {"1/4": 1, "1/4T": 2 / 3, "1/8": .5, "1/8T": 1 / 3, "1/16": .25, "1/16T": 1 / 6, "1/32": .125, "1/2": 2, "1/64": 1 / 16}
SWUNG = 58                      # a shuffle a person hears: 58 % or more


def tune_match(notes):
    """How many notes of the tune, from its start, the track's notes in step order play (transposed or not; octave
    jumps folded: the high C of the third line may be written an octave down)"""
    want = [PC[n] for n in ROW]
    have = [p % 12 for p in notes]
    best = 0
    for start in range(len(have)):
        k = 0
        shift = (have[start] - want[0]) % 12
        while k < len(want) and start + k < len(have) and (have[start + k] - want[k]) % 12 == shift:
            k += 1
        best = max(best, k)
    return best


def replay(d, lines, tag, heard=False):
    """The actions replayed with this build (the simulator is deterministic): the state they leave"""
    acts = os.path.join(d, tag + "-actions.txt")
    open(acts, "w").write("\n".join(lines) + "\n")
    out = [SIM, acts, os.path.join(d, tag + ".ppm"), os.path.join(d, tag + "-state.json")]
    if heard:
        out.append(os.path.join(d, tag + "-heard.txt"))
    subprocess.run(out, check=False)
    return json.load(open(os.path.join(d, tag + "-state.json")))


def heard_after(d, lines, st):
    """The session's actions replayed, then PLAY (if stopped) and 16 s of listening: the notes the sequencer plays"""
    replay(d, lines + ([] if st["transport_running"] else ["press PLAY"]) + ["listen 16000"], "grade", heard=True)
    got = [ln for ln in open(os.path.join(d, "grade-heard.txt")) if ln.startswith("notes:")]
    pitches = []
    for n in (got[-1] if got else "notes: (none)").split(":", 1)[1].split():   # the last listen: the grader's own
        if n != "(none)":
            k = 2 if len(n) > 2 and n[1] == "#" else 1
            pitches.append(PC[n[:k]] + 12 * (int(n[k:]) + 1))
    return pitches


# ---- reading the sequencer
def playing(tr):
    """The pattern the track plays (one it has not got: its first)"""
    return tr["patterns"].get(str(tr["playing"])) or tr["patterns"]["1"]


def keyset(pat):
    return {(n["s"], n["n"]) for n in pat["notes"]}


def kinds(tr):
    """A drum track's rows by kind, from their names: kick, backbeat (snare, clap, rim), hat, other"""
    out = {"kick": set(), "back": set(), "hat": set(), "other": set()}
    for r in tr["rows"]:
        w = set(re.split(r"[^A-Z0-9]+", r["name"].upper()))
        k = ("kick" if w & {"KICK", "BD"} else "hat" if "HAT" in r["name"].upper() or w & {"CH", "OH", "HH"}
             else "back" if w & {"SNARE", "SD", "CLAP", "CP", "RS", "RIM"} else "other")
        out[k].add(r["note"])
    return out


def beats(pat):
    """Each note's place in beats (micro timing in), and the pattern's span in beats"""
    b = BEATS[pat["rate"]]
    return [(n, (n["s"] + n["m"] / 24) * b) for n in pat["notes"]], pat["length"] * b


def on(x, grid):
    return abs(x / grid - round(x / grid)) < .1


def drum(st):
    return next((t for t in st["tracks"] if t["kind"] == "drum"), None)


def roll(st):
    return next((t for t in st["tracks"] if t["kind"] == "roll"), None)


def after(st, t0, kinds_=None):
    return [e for e in st["trace"] if e[0] >= t0 and (kinds_ is None or e[1] in kinds_)]


def stopped_after(st, t0):
    return any(e[1] == "run" and e[2] == 0 for e in after(st, t0)) or not st["transport_running"]


def expand(song):
    return [e["pattern"] for e in song for _ in range(e["repeat"])]


def cyclic_eq(a, b):
    return len(a) == len(b) and any(a[i:] + a[:i] == b for i in range(len(a)))


# ---- the checks: each returns (reached, what it saw)
def check(goal, st, st0, t0, d, lines):
    o = {}
    if goal == "rowboat":
        played = heard_after(d, lines, st)
        best = tune_match(played)
        o.update(played=len(played), tune_notes_in_order=best, first_line=best >= 5, whole_song=best >= len(ROW))
        return best >= 5, o
    if goal == "layer":
        dv = st["devices"]
        # separate sounds, as listen counts them: an armed instrument fed by an armed track is that track's sound
        o["sounds"] = [x["name"] for x in dv if x["armed"] and not (x["fed_by"] >= 0 and dv[x["fed_by"]]["armed"])]
        return len(o["sounds"]) >= 2, o
    if goal == "patch":
        o["patch"] = st["patch"]
        return st["patch_slot"] != 1 and st["card"] == 0, o
    if goal == "tempo":
        o["tempo"] = st["tempo"]
        return st["tempo"] == 100, o
    if goal == "preset":
        o["presets"] = {x["name"]: x["preset"] for x in st["devices"] if x["preset"]}
        return any(v and v != "INIT" for v in o["presets"].values()), o

    if goal in ("beat", "house", "rolls"):
        tr = drum(st)
        if not tr:
            return False, {"drum_track": False}
        p, k = playing(tr), kinds(tr)
        nb, span = beats(p)
        hits = lambda kind: [x for n, x in nb if n["n"] in k[kind]]
        o.update(patch=st["patch"], running=bool(st["transport_running"]), span_beats=span, swing=p["swing"])
        if goal == "beat":
            bar = lambda kind: {round(x * 2) / 2 for x in hits(kind) if x < 4 and on(x, .5)}
            o.update(kick=sorted(bar("kick")), backbeat=sorted(bar("back")), hats=len(bar("hat")))
            return (o["running"] and {0, 2} <= bar("kick") and {1, 3} <= bar("back") and len(bar("hat")) >= 8), o
        if goal == "house":
            kick = {round(x) for x in hits("kick") if on(x, 1)}
            back = {round(x) for x in hits("back") if on(x, 1) and round(x) % 2 == 1}
            hats = {round(x * 2) for x in hits("hat") if on(x, .5) and not on(x, 1)}
            bars = max(1, int(span // 4))
            extra = lambda lo: sum(1 for n, x in nb if lo <= x < lo + 4 and n["n"] not in k["kick"] | k["hat"])
            fill = extra(span - 4) - extra(0)
            o.update(kicks_on_beats=len(kick), backbeats=len(back), offbeat_hats=len(hats), last_bar_extra_hits=fill,
                     fill_condition_notes=sum(1 for n, x in nb if n["c"] == 1 and x >= span - 4))
            return (o["running"] and span >= 16 and len(kick) >= 4 * bars - 1 and len(back) >= 2 * bars - 1 and len(hats) >= 3 * bars
                    and p["swing"] >= SWUNG and (fill >= 3 or o["fill_condition_notes"] >= 2)), o
        before = keyset(playing(drum(st0)))
        kept = {(s, n) for s, n in before if n in k["kick"] | k["back"]}
        rolls_ = [(n["s"], n["r"]) for n, x in nb if n["n"] in k["hat"] and 2 <= n["r"] <= 5 and x >= span - 1]
        o.update(hat_rolls_last_beat=rolls_, kick_clap_kept=kept <= keyset(p))
        return p["swing"] >= SWUNG and bool(rolls_) and kept <= keyset(p) and o["running"], o

    if goal == "jam":
        tr = drum(st)
        pats = {int(k): len(v["notes"]) for k, v in tr["patterns"].items() if v["notes"]}
        sw = [e for e in after(st, t0, ("tpat",)) if e[2] == 0]
        busier = [(a, b) for a in pats for b in pats if pats[b] >= max(pats[a] * 1.3, pats[a] + 3)]
        o.update(patterns=pats, switches=len(sw), stopped=stopped_after(st, t0))
        return bool(busier) and len(sw) >= 3 and not o["stopped"], o

    if goal == "fill":
        tr = drum(st)
        p = playing(tr)
        conds = sum(1 for n in p["notes"] if n["c"] == 1)
        o.update(fill_notes=conds, fill_hands_off_ms=st["fill_hands_off_ms"], fill_now=st["fill"], stopped=stopped_after(st, t0))
        latched = conds >= 1 and st["fill_hands_off_ms"] >= 100 and st["fill"] == 0
        # or a song that goes to a fill pattern and back by itself: a return to the beat no action came near
        main = keyset(playing(drum(st0)))
        acts = st["line_ms"]
        back = False
        seen_fill = False
        for e in after(st, t0, ("tpat",)):
            pat = tr["patterns"].get(str(e[3]))
            if not pat:
                continue
            ks = keyset(pat)
            if main < ks and len(ks) >= len(main) + 2 and st["song"]:
                seen_fill = True
            elif seen_fill and ks == main and not any(e[0] - 1000 <= t <= e[0] for t in acts if t >= t0):
                back = True
        o["song_fill_and_back"] = back
        return (latched or back) and not o["stopped"], o

    if goal == "arrange":
        want = [3, 1, 1, 2, 3, 1]
        songs = [i for i, s in enumerate(st["songs"]) if expand(s) == want]
        o.update(songs=[expand(s) for s in st["songs"] if s], song_on=st["song"], running=bool(st["transport_running"]))
        top = any(e[2] == 0 for e in after(st, t0, ("entry",)))
        o["played_from_top"] = top
        return bool(songs) and st["song"] - 1 in songs and o["running"] and top, o

    if goal == "skip":
        ents = [e for e in after(st, t0, ("entry",)) if e[2] == 0]
        cur, passes, ok = None, 0, False
        for e in st["trace"]:
            if e[1] == "entry" and e[2] == 0:
                if e[3] == 2 and e[0] >= t0 and (cur == 0 or (cur == 1 and passes < 4)):
                    ok = True
                cur, passes = e[3], 0
            elif e[1] == "pass" and e[2] == 0:
                passes += 1
        o.update(stopped=stopped_after(st, t0), chorus_early=ok, entries=[e[3] for e in ents])
        return ok and not o["stopped"], o

    if goal in ("fixnote", "overdub", "chorus", "tighten", "octave", "countin"):
        tr = roll(st)
        if not tr:
            return False, {"roll_track": False}
        p = playing(tr)
        good = {(s * 1, 52 + k) for s, k in enumerate(G.GOOD_RIFF) if k}       # key k at octave 0: MIDI 52 + k
        o["running"] = bool(st["transport_running"])
        if goal == "fixnote":
            o.update(notes=sorted(keyset(p)), wrong_left=(8, 68) in keyset(p))
            return keyset(p) == good, o
        if goal == "overdub":
            mess = keyset(playing(roll(st0))) - good
            new = keyset(p) - good - mess
            o.update(bassline_kept=good <= keyset(p), mess_left=sorted(mess & keyset(p)), new_notes=len(new))
            return good <= keyset(p) and not mess & keyset(p) and len(new) >= 4, o
        if goal == "chorus":
            pats = {int(k): v for k, v in tr["patterns"].items()}
            verse = [i for i, v in pats.items() if keyset(v) == good and v["swing"] <= 52]
            chorus = [i for i, v in pats.items() if keyset(v) == good and v["swing"] >= SWUNG]
            seq = expand(st["songs"][st["song"] - 1]) if st["song"] else []
            ok = any(cyclic_eq(seq, [v, v, c]) for v in verse for c in chorus)
            o.update(straight=verse, swung=chorus, song=seq)
            return ok and o["running"], o
        if goal == "tighten":
            groups = {}
            for n in p["notes"]:
                groups.setdefault(n["s"], []).append(n)
            want = [sorted(52 + k for k in c) for c in G.CHORDS]
            order = [sorted(n["n"] for n in groups[s]) for s in sorted(groups)]
            tight = all(abs(n["m"]) <= 2 for n in p["notes"])
            beat = all(on(s * BEATS[p["rate"]], 1) for s in groups)
            o.update(chords=order, tight=tight, on_beats=beat)
            return cyclic_eq(order, want) and tight and beat and o["running"], o
        if goal == "octave":
            by = {}
            for s, n in keyset(p):
                by.setdefault(s, set()).add(n)
            pairs = [s for s, ns in by.items() if any(n + 12 in ns for n in ns)]
            o.update(onsets=len(by), octave_pairs=len(pairs))
            return len(by) >= 8 and len(pairs) >= 6 and o["running"], o
        if goal == "countin":
            cin = any(e[1] == "cin" and e[2] == 3 for e in after(st, t0))
            took = any(e[1] == "rec" and e[2] == 1 for e in after(st, t0))
            first = [n for n in p["notes"] if n["s"] == 0 and abs(n["m"]) <= 3]
            o.update(count_in=st["count_in"], counted_from_stop=cin, live_take=took, notes=len(p["notes"]), on_downbeat=bool(first))
            return cin and took and len(p["notes"]) >= 4 and bool(first), o

    if goal == "keepsafe":
        tr, tr0 = drum(st), drum(st0)
        p, p0 = playing(tr), playing(tr0)
        h0 = [e[3] for e in st0["trace"] if e[1] == "notes" and e[2] == 0][-1]
        changed = any(e[1] == "notes" and e[2] == 0 and e[3] != h0 for e in after(st, t0))
        o.update(restored=keyset(p) == keyset(p0), length=p["length"], rate=p["rate"], changed_meanwhile=changed, store=st["store"])
        return keyset(p) == keyset(p0) and p["length"] == p0["length"] and p["rate"] == p0["rate"] and changed, o

    if goal == "breakdown":
        tr = drum(st)
        k = kinds(tr)
        rows = [r["note"] for r in tr["rows"]]
        bit = lambda note: 2 << rows.index(note)
        used = {n for _, n in keyset(playing(drum(st0)))}                # (the rows the beat plays)
        kick, hat = (sum(bit(n) for n in k[x] & used) for x in ("kick", "hat"))
        clap = [bit(r["note"]) for r in tr["rows"] if "CLAP" in r["name"]]
        dropped, start = 0, None
        for e in after(st, t0, ("mute",)) + [[st["trace"][-1][0] if st["trace"] else t0, "end", 0, -1]]:
            if start is not None:
                dropped = max(dropped, e[0] - start)
                start = None
            if e[1] == "mute" and e[2] == 0 and kick and hat and e[3] & kick == kick and e[3] & hat == hat and not e[3] & 1 and clap and not e[3] & clap[0]:
                start = e[0]
        h0 = [e[3] for e in st0["trace"] if e[1] == "notes" and e[2] == 0][-1]
        hn = [e[3] for e in st["trace"] if e[1] == "notes" and e[2] == 0][-1]
        last = [e[3] for e in st["trace"] if e[1] == "mute" and e[2] == 0][-1]
        o.update(longest_breakdown_ms=dropped, all_back=last == 0, beat_unchanged=h0 == hn, stopped=stopped_after(st, t0))
        return dropped >= 1700 and last == 0 and h0 == hn and not o["stopped"], o
    raise SystemExit("no such goal: " + goal)


def plen(d):
    p = os.path.join(d, "prefix.txt")
    return len([ln for ln in open(p).read().splitlines() if ln.strip()]) if os.path.exists(p) else 0


def main():
    goal = sys.argv[1]
    d = sys.argv[2] if len(sys.argv) > 2 else os.path.join(HERE, "..", "..", "build", "fm1_sim", "sessions", "latest")
    lines = [ln for ln in open(os.path.join(d, "actions.txt")).read().splitlines() if ln.strip()]
    n0 = plen(d)
    st = replay(d, lines, "final")
    st0 = replay(d, lines[:n0], "start")
    t0 = st["line_ms"][n0] if n0 < len(st["line_ms"]) else 1 << 30     # the owner's first action
    log = [json.loads(ln) for ln in open(os.path.join(d, "log.jsonl"))] if os.path.exists(os.path.join(d, "log.jsonl")) else []
    done = json.load(open(os.path.join(d, "done.json"))) if os.path.exists(os.path.join(d, "done.json")) else None
    acts = [e for e in log if e["tool"] not in ("look", "done", "start")]
    reached, seen = check(goal, st, st0, t0, d, lines)
    out = {"goal": goal, "reached": bool(reached), "actions": len(acts), "said": done, "seen": seen}
    out["predictions"] = [{"step": e["step"], "tool": e["tool"], "args": {k: v for k, v in e["args"].items() if k != "expect"},
                           "expect": e["args"].get("expect", ""), "screen": e["screen"], "heard": e.get("heard", "")} for e in acts]
    json.dump(out, sys.stdout, indent=1)
    print()


main()
