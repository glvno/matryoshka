#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Score a naive-owner session (build/fm1_sim/sessions/NAME) against a goal (goals.py): whether it reached it, the steps it
took, and the log of predictions (each one next to the screen that followed, for a reader to judge). A goal is judged by
its musical result, whatever route the owner took: what plays over the whole loop it built (a pattern, or a song's
entries with their repeats, with the notes' trig conditions), and what happened on the way (the state file's trace).
  tools/fm1_sim/grade.py GOAL [SESSION_DIR]
A session that began on a prepared FM-1 has its prefix in prefix.txt: its actions come first in actions.txt, and the
FM-1 as it left them is the start the checks compare with."""
import json, os, re, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import goals as G  # noqa: E402
import measures as M  # noqa: E402

SIM = os.environ.get("FM1_SIM_BIN") or os.path.join(HERE, "..", "..", "build", "fm1_sim", "fm1_sim")   # FM1_SIM_BIN: another build (a variant)
ROW = "C C C D E E D E F G C C C G G G E E E C C C G F E D C".split()   # the tune, in C (any key, any octave)
PC = {"C": 0, "C#": 1, "D": 2, "D#": 3, "E": 4, "F": 5, "F#": 6, "G": 7, "G#": 8, "A": 9, "A#": 10, "B": 11}
BEATS = {"1/4": 1, "1/4T": 2 / 3, "1/8": .5, "1/8T": 1 / 3, "1/16": .25, "1/16T": 1 / 6, "1/32": .125, "1/2": 2, "1/64": 1 / 16}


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


def pos(n, pat):
    """A note's step as heard: its step and micro timing rounded to the nearest step, round the pattern's length"""
    return round(n["s"] + n["m"] / 24) % max(pat["length"], 1)


def normal(pat):
    """What a pattern plays with no fill: its notes but those with a FILL condition"""
    return {(pos(n, pat), n["n"]) for n in pat["notes"] if n["s"] < pat["length"] and n["c"] != 1}


def keyset(pat):
    """What a pattern plays, as (step heard, pitch); the notes past its length are not played"""
    return {(pos(n, pat), n["n"]) for n in pat["notes"] if n["s"] < pat["length"]}


def onsets(pat):
    """When a pattern's notes sound, in beats from its start: step, micro timing and swing (which delays the odd steps of
    its rate by (swing - 50) / 50 of a step)"""
    sb = BEATS[pat["rate"]]
    return [((n["s"] + n["m"] / 24 + (n["s"] % 2) * (pat["swing"] - 50) / 50) * sb, n["n"]) for n in pat["notes"] if n["s"] < pat["length"]]


def kinds(tr):
    """A drum track's rows by kind, from their names: kick, backbeat (snare, clap, rim), hat, other"""
    out = {"kick": set(), "back": set(), "hat": set(), "other": set()}
    for r in tr["rows"]:
        w = set(re.split(r"[^A-Z0-9]+", r["name"].upper()))
        k = ("kick" if w & {"KICK", "BD"} else "hat" if "HAT" in r["name"].upper() or w & {"CH", "OH", "HH"}
             else "back" if w & {"SNARE", "SD", "CLAP", "CP", "RS", "RIM"} else "other")
        out[k].add(r["note"])
    return out


def on(x, grid, tol=.1):
    return abs(x / grid - round(x / grid)) < tol


def drum(st):
    return next((t for t in st["tracks"] if t["kind"] == "drum"), None)


def roll(st):
    return next((t for t in st["tracks"] if t["kind"] == "roll"), None)


def after(st, t0, kinds_=None):
    return [e for e in st["trace"] if e[0] >= t0 and (kinds_ is None or e[1] in kinds_)]


def last_before(st, t0, kind, track=0):
    """A traced value as it was at t0 (the last change before it)"""
    v = None
    for e in st["trace"]:
        if e[0] > t0:
            break
        if e[1] == kind and e[2] == track:
            v = e[3]
    return v


def stopped_after(st, t0):
    return any(e[1] == "run" and e[2] == 0 for e in after(st, t0)) or not st["transport_running"]


def expand(song):
    return [e["pattern"] for e in song for _ in range(e["repeat"])]


def cyclic_eq(a, b):
    return len(a) == len(b) and any(a[i:] + a[:i] == b for i in range(len(a)))


def lcm(a, b):
    import math
    return a * b // math.gcd(a, b)


# ---- what plays: the loop the owner built, over its whole cycle
def cycle(st, tr):
    """The passes the track plays, one loop of them: the song's entries with their repeats while a song is on (a pattern
    the track has not got: its first), else the pattern playing; as many loops as its notes' A:B conditions need (so a
    fill every fourth pass is in it)"""
    song = st["songs"][st["song"] - 1] if st["song"] else []
    seq = ([tr["patterns"].get(str(p)) or tr["patterns"]["1"] for p in expand(song)] if song else [playing(tr)])
    n = len(seq)
    for p in seq:
        for x in p["notes"]:
            if x["c"] >> 3 & 7:
                n = lcm(n, (x["c"] >> 3 & 7) + 1)
    n = n if n <= 64 else len(seq)
    return [seq[i % len(seq)] for i in range(n)]


def plays(note, i, fill):
    """Whether a note plays on pass i (trig conditions: A:B, FILL with the fill on or not, 1ST on the first pass; PRE and
    NEI as playing)"""
    c = note["c"]
    if not c:
        return True
    a, b = c & 7, c >> 3 & 7
    r = (i % (b + 1) == a) if b else fill if a == 1 else i == 0 if a == 4 else True
    return r != bool(c & 64)


def timeline(st, tr, fill=False):
    """Every hit over one cycle: its place in beats (micro timing in, swing apart), its note, its hits (a ratchet's; a
    flam two), its pass and that pass's swing; and the cycle's length in beats"""
    ev, t = [], 0.0
    for i, p in enumerate(cycle(st, tr)):
        sb = BEATS[p["rate"]]
        for n in p["notes"]:
            if n["s"] < p["length"] and plays(n, i, fill):
                ev.append({"x": t + (n["s"] + n["m"] / 24) * sb, "n": n["n"], "hits": 2 if n["r"] == 6 else n["r"],
                           "pass": i, "swing": p["swing"], "m": n["m"], "s": n["s"], "r": n["r"]})
        t += p["length"] * sb
    for e in ev:
        e["x"] %= t
    return ev, t


def bars(ev, total):
    """The cycle's bars of 4 beats (4/4), each its hits with their place in the bar"""
    out = [[] for _ in range(max(1, int(total // 4 + .5)))]
    for e in ev:
        out[min(int(e["x"] // 4), len(out) - 1)].append(dict(e, b=e["x"] % 4))
    return out


def shuffled(ev, notes, least):
    """A shuffle you can hear: some of these notes on the odd steps of a pass swung at least `least` % (swing moves only
    every second step: on 1/16, eighth notes stay put), or their off-beat hits played late by hand (micro timing,
    2/24 of a step or more on average)"""
    mine = [e for e in ev if e["n"] in notes]
    late = [e["m"] for e in mine if not on(e["x"], 1)]
    return any(e["swing"] >= least and e["s"] % 2 == 1 for e in mine) or (bool(late) and sum(late) / len(late) >= 2)


def figure(bar, notes):
    """A bar's figure on some rows: (place to a 16th, note) -> hits"""
    f = {}
    for e in bar:
        if e["n"] in notes:
            k = (round(e["b"] * 4) / 4, e["n"])
            f[k] = f.get(k, 0) + e["hits"]
    return f


def differs(a, b):
    return sum(abs(a.get(k, 0) - b.get(k, 0)) for k in set(a) | set(b))


def segments(st, t0, track=0):
    """From t0 on: (start, end, pattern playing, mutes) while each held"""
    pat, mute = last_before(st, t0, "tpat", track), last_before(st, t0, "mute", track) or 0
    out, start = [], t0
    end = st["trace"][-1][0] if st["trace"] else t0
    for e in after(st, t0):
        if e[2] != track or e[1] not in ("tpat", "mute"):
            continue
        out.append((start, e[0], pat, mute))
        start = e[0]
        if e[1] == "tpat":
            pat = e[3]
        else:
            mute = e[3]
    out.append((start, max(end, start), pat, mute))
    return [s for s in out if s[1] > s[0]]


def pass_patterns(st, t0, track=0):
    """The pattern of each pass played from t0 on, in order (the one playing at t0 first), with the pass's start"""
    out = [[t0, last_before(st, t0, "tpat", track)]]
    for e in sorted(after(st, t0, ("pass", "tpat")), key=lambda e: (e[0], e[1] != "pass")):   # (a pass, then a switch at its start)
        if e[2] == track:
            if e[1] == "pass":
                out.append([e[0], e[3]])
            elif out:
                out[-1][1] = e[3]                   # (a switch lands at a pass's end: that pass is the new pattern's)
    return [p for _, p in out], out


def history(d, lines, st, st0, t0, find):
    """What track 0's patterns held at any time from t0 on (an owner may change a pattern and change it back): the
    session replayed to the end of each action in which its notes changed. find picks the track from a state"""
    lm, snaps = st["line_ms"], [(t0, find(st0)["patterns"])]
    done = set()
    for e in after(st, t0, ("notes",)):
        if e[2] != 0:
            continue
        i = max([j for j in range(len(lm)) if lm[j] <= e[0]] or [0])
        if i not in done and i + 1 <= len(lines):
            done.add(i)
            snaps.append((e[0], find(replay(d, lines[:i + 1], "history"))["patterns"]))
    snaps.sort(key=lambda x: x[0])
    return lambda t: [p for t1, p in snaps if t1 <= t][-1] if t >= snaps[0][0] else snaps[0][1]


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
        k = kinds(tr)
        ev, total = timeline(st, tr)
        bs = bars(ev, total)
        o.update(patch=st["patch"], running=bool(st["transport_running"]), song=st["song"], cycle_beats=total, bars=len(bs))
        at = lambda bar, kind, grid: {round(e["b"] / grid) * grid for e in bar if e["n"] in k[kind] and on(e["b"], grid, .15)}
        if goal == "beat":
            good = [b for b in bs if {0, 2} <= at(b, "kick", 1) and {1, 3} <= at(b, "back", 1) and len(at(b, "hat", .5)) >= 8]
            o.update(rock_bars=len(good))
            return o["running"] and len(good) >= max(1, len(bs) - (len(bs) >= 4)), o   # (a long loop may keep a bar for a fill)
        if goal == "house":
            n = len(bs)
            kick = sum(len(at(b, "kick", 1) & {0, 1, 2, 3}) for b in bs)
            back = sum(len(at(b, "back", 1) & {1, 3}) for b in bs)
            hat_bars = sum(1 for b in bs if len(at(b, "hat", .5) - {0, 1, 2, 3}) >= 3)
            rest = k["back"] | k["hat"] | k["other"]
            fill_bars = [i for i in range(3, n, 4) if differs(figure(bs[i], rest), figure(bs[0], rest)) >= 2]
            fev, _ = timeline(st, tr, fill=True)          # (with the fill on: notes with a FILL condition in the last bar)
            fill_notes = sum(1 for e in fev if e["x"] >= total - 4) - sum(1 for e in ev if e["x"] >= total - 4)
            swung_bars = sum(1 for b in bs if shuffled(b, k["hat"], 54))   # (the groove's shuffle, not only the fill's)
            shuffle = swung_bars >= max(1, n - 1)
            o.update(kicks_on_beats=kick, backbeats=back, bars_with_offbeat_hats=hat_bars, fill_bars=fill_bars,
                     fill_condition_notes_last_bar=fill_notes, bars_with_swung_hats=swung_bars, shuffle=shuffle,
                     swing_moves_a_hit=any(e["swing"] > 50 and e["s"] % 2 == 1 for e in ev))
            return (o["running"] and n >= 4 and kick >= 4 * n - 2 and back >= 2 * n - 1 and hat_bars >= n - 1 and shuffle
                    and (bool(fill_bars) or fill_notes >= 2)), o
        # rolls: a lazy shuffle, the hats stuttering in the loop's last beat, the start's kick and clap in every bar
        p0 = playing(drum(st0))
        kept = {(round(n["s"] * BEATS[p0["rate"]] * 4) / 4, n["n"]) for n in p0["notes"] if n["n"] in k["kick"] | k["back"]}
        whole = all(kept <= {(round(e["b"] * 4) / 4, e["n"]) for e in b} for b in bs)
        roll_hits = sum(e["hits"] for e in ev if e["n"] in k["hat"] and e["x"] >= total - 1)
        rolled = any(e["n"] in k["hat"] and e["r"] >= 2 and e["x"] >= total - 1 for e in ev) or roll_hits >= 4
        shuffle = shuffled(ev, k["hat"] | k["kick"] | k["back"], 56)
        o.update(hat_hits_last_beat=roll_hits, rolled=rolled, shuffle=shuffle, kick_clap_kept=whole)
        return o["running"] and rolled and roll_hits >= 3 and shuffle and whole, o

    if goal == "jam":
        tr = drum(st)
        sw = [e for e in after(st, t0, ("tpat",)) if e[2] == 0]
        played = {last_before(st, t0, "tpat")} | {e[3] for e in sw}
        hits = {p: len(keyset(tr["patterns"].get(str(p)) or tr["patterns"]["1"])) for p in played}
        busier = [(a, b) for a in hits for b in hits if hits[a] and hits[b] >= max(hits[a] * 1.3, hits[a] + 3)]
        o.update(played=hits, switches=len(sw), stopped=stopped_after(st, t0))
        return bool(busier) and len(sw) >= 3 and not o["stopped"], o

    if goal == "fill":
        tr = drum(st)
        main = normal(playing(drum(st0)))
        conds = sum(1 for p in tr["patterns"].values() for n in p["notes"] if n["c"] in (1, 65))
        on_ms, start = 0, None                      # how long a fill (held or latched) was on after t0
        for e in after(st, t0, ("fill",)):
            if e[2] and start is None:
                start = e[0]
            elif not e[2] and start is not None:
                on_ms, start = on_ms + e[0] - start, None
        # or another pattern for a pass or two between passes of the beat, as the patterns were then; the beat back
        then = history(d, lines, st, st0, t0, drum)
        pl = [x for x in pass_patterns(st, t0)[1] if x[1] is not None]
        runs = []
        for i, (t, p) in enumerate(pl):
            t1 = (pl[i + 1][0] - 1) if i + 1 < len(pl) else (st["trace"][-1][0] if st["trace"] else t)
            pats = then(t1)
            k = normal(pats.get(str(p)) or pats["1"])
            lab = "beat" if k == main else str(sorted(k))
            if runs and runs[-1][0] == lab:
                runs[-1][1] += 1
            else:
                runs.append([lab, 1])
        detour = any(runs[i][0] == "beat" and runs[i + 1][0] != "beat" and runs[i + 1][1] <= 2 and runs[i + 2][0] == "beat"
                     for i in range(len(runs) - 2))
        fill_now = st["fill"]
        o.update(fill_notes=conds, fill_on_ms=on_ms, fill_hands_off_ms=st["fill_hands_off_ms"], fill_now=fill_now,
                 pattern_detour=detour, beat_back=normal(playing(tr)) == main and not fill_now, running=bool(st["transport_running"]))
        return ((conds >= 1 and on_ms >= 100) or detour) and o["beat_back"] and o["running"], o

    if goal == "arrange":
        t0p = drum(st0)["patterns"]
        want = [keyset(t0p[str(p)]) for p in (3, 1, 1, 2, 3, 1)]
        tr = drum(st)
        ks = lambda p: keyset(tr["patterns"].get(str(p)) or tr["patterns"]["1"])
        songs = [i for i, s in enumerate(st["songs"]) if s and [ks(p) for p in expand(s)] == want]
        top = any(e[2] == 0 and e[3] == 0 for e in after(st, t0, ("entry",)))
        o.update(songs=[expand(s) for s in st["songs"] if s], song_on=st["song"], played_from_top=top)
        return st["song"] - 1 in songs and top, o

    if goal == "skip":
        tr0 = drum(st0)["patterns"]
        intro, verse, chorus = keyset(tr0["3"]), keyset(tr0["1"]), keyset(tr0["2"])
        tr = drum(st)
        ks = lambda p: keyset(tr["patterns"].get(str(p)) or tr["patterns"]["1"])
        n, ok, seq, at = 0, False, [], None
        for t, p in pass_patterns(st, t0)[1]:
            if p is None:
                continue
            k = ks(p)
            seq.append(p)
            if k == chorus:
                ok, at = n < 4, t
                break
            n = n + 1 if k == verse else 0 if k == intro else n
        # (the music kept going until the chorus came in: what the owner did after it is not the goal)
        stopped = at is None or any(e[1] == "run" and e[2] == 0 for e in after(st, t0) if e[0] <= at)
        o.update(stopped_before_chorus=stopped, passes=seq[:12], chorus_early=ok)
        return ok and not stopped, o

    if goal in ("fixnote", "overdub", "chorus", "tighten", "octave", "countin"):
        tr = roll(st)
        if not tr:
            return False, {"roll_track": False}
        p = playing(tr)
        good = {(s, 52 + k) for s, k in enumerate(G.GOOD_RIFF) if k}       # key k at octave 0: MIDI 52 + k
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
            riff = sorted((st_ * .25, n) for st_, n in good)          # the riff's notes in beats (eighth notes at 1/16)

            def feel(q):
                """V: the riff as written; C: the riff swung, its on-beat notes in place and its off-beat ones late by
                0.06 to 0.34 of a beat, by the pattern's swing, micro timing or where the notes were put, at any rate;
                x: other notes"""
                got = sorted(onsets(q))
                if len(got) != len(riff) or [n for _, n in got] != [n for _, n in riff]:
                    return "x"
                d = [g[0] - r[0] for g, r in zip(got, riff)]
                if all(abs(x) < .03 for x in d):
                    return "V"
                ok = all((abs(x) < .05) if on(r[0], 1) else (.06 <= x <= .34) for x, r in zip(d, riff))
                return "C" if ok else "?"
            label = [feel(q) for q in cycle(st, tr)]
            o.update(passes=label, song=st["song"])
            return o["running"] and len(label) % 3 == 0 and cyclic_eq(label, ["V", "V", "C"] * (len(label) // 3)), o
        if goal == "tighten":
            groups = {}
            for n in p["notes"]:
                groups.setdefault(pos(n, p), []).append(n)
            want = [sorted(52 + k for k in c) for c in G.CHORDS]
            order = [sorted(n["n"] for n in groups[s]) for s in sorted(groups)]
            tight = all(abs(n["m"]) <= 2 for n in p["notes"])
            beat = all(on(s * BEATS[p["rate"]], 1) for s in groups)
            o.update(chords=order, tight=tight, on_beats=beat)
            return cyclic_eq(order, want) and tight and beat, o
        if goal == "octave":
            by = {}
            for s, n in keyset(p):
                by.setdefault(s, set()).add(n)
            pairs = [s for s, ns in by.items() if any(n + 12 in ns for n in ns)]
            o.update(onsets=len(by), octave_pairs=len(pairs))
            return len(by) >= 8 and len(pairs) >= 6 and o["running"], o
        if goal == "countin":
            ev = after(st, t0)
            runs = {e[0] for e in ev if e[1] == "run" and e[2] == 1}

            def counted(t):
                """the take beginning at t was counted in from silence: REC's count-in from a stop (the last count-in state
                before it 3, no take between), or play once's (SEQ + PLAY) with the transport starting at t straight out of
                its count-in"""
                c = [e for e in ev if e[1] == "cin" and e[0] <= t and e[2] == 3]
                if c and not any(e[1] == "rec" and e[2] == 1 and c[-1][0] <= e[0] < t for e in ev):
                    return True
                o = [e for e in ev if e[1] == "once" and e[0] < t]
                return t in runs and bool(o) and o[-1][2] == 1 and not any(r for r in runs if o[-1][0] <= r < t)
            then = history(d, lines, st, st0, t0, roll)
            key = str(tr["playing"])
            kept = {(n["s"], n["n"], n["m"]) for n in p["notes"]}
            starts = [e[0] for e in ev if e[1] == "rec" and e[2] == 1]
            best = set()
            for t in starts:                        # each live take: the notes it added that are still there at the end
                if not counted(t):
                    continue
                end = next((e[0] for e in ev if e[1] == "rec" and e[2] == 0 and e[0] > t), st["line_ms"][-1] + 10 ** 6)
                pat = lambda ps: {(n["s"], n["n"], n["m"]) for n in (ps.get(key) or ps.get("1") or {"notes": []})["notes"]}
                added = (pat(then(end)) - pat(then(t - 1))) & kept
                best = max(best, added, key=len)
            ln = p["length"]
            first = [x for x in best if abs(((x[0] + x[2] / 24 + ln / 2) % ln) - ln / 2) <= 3 / 24]
            o.update(count_in=st["count_in"], counted_takes=sum(1 for t in starts if counted(t)), live_notes_kept=len(best),
                     on_downbeat=bool(first), notes=len(p["notes"]))
            return len(best) >= 4 and bool(first), o

    if goal == "keepsafe":
        tr, tr0 = drum(st), drum(st0)
        p, p0 = playing(tr), playing(tr0)
        changed = any(e[2] == 0 and keyset(tr["patterns"].get(str(e[3])) or tr["patterns"]["1"]) != keyset(p0)
                      for e in after(st, t0, ("tpat",))) or any(e[1] == "notes" and e[2] == 0 for e in after(st, t0))
        o.update(restored=keyset(p) == keyset(p0), length=p["length"], rate=p["rate"], changed_meanwhile=changed, store=st["store"])
        return keyset(p) == keyset(p0) and p["length"] == p0["length"] and p["rate"] == p0["rate"] and changed, o

    if goal == "breakdown":
        tr, tr0 = drum(st), drum(st0)
        k = kinds(tr)
        rows = [r["note"] for r in tr["rows"]]
        main = keyset(playing(tr0))
        used = {n for _, n in main}
        clap = {r["note"] for r in tr["rows"] if "CLAP" in r["name"]} & used
        then = history(d, lines, st, st0, t0, drum)   # (the patterns as they were then: a breakdown made by editing counts)
        cuts = sorted({e[0] for e in after(st, t0, ("notes",)) if e[2] == 0})
        parts = []
        for a, b, pat, mute in segments(st, t0):
            edges = [a] + [c for c in cuts if a < c < b] + [b]
            parts += [(x, y, pat, mute) for x, y in zip(edges, edges[1:])]
        longest, run = 0, 0
        for a, b, pat, mute in parts:                # what sounds in each stretch: the pattern's rows, less the muted
            pats = then(a)
            notes = {n for _, n in keyset(pats.get(str(pat)) or pats["1"])} if pat else used
            heard = {n for n in notes if not mute & 1 and not (n in rows and mute & (2 << rows.index(n)))}
            if clap and clap <= heard and not heard & (k["kick"] | k["hat"]) & (used | notes):
                run += b - a
                longest = max(longest, run)
            else:
                run = 0
        mute_end = [e[3] for e in st["trace"] if e[1] == "mute" and e[2] == 0][-1]
        o.update(longest_breakdown_ms=longest, all_back=mute_end == 0 and keyset(playing(tr)) == main, stopped=stopped_after(st, t0))
        return longest >= 1700 and o["all_back"] and not o["stopped"], o

    if goal == "twobeats":
        # two different beats (each a kick and a snare or clap, 3 hits or more), heard one, the other, the first again
        # while it ran, as the patterns were then; both kept to the end, still playing
        tr = drum(st)
        if not tr:
            return False, {"drum_track": False}
        k = kinds(tr)
        beat = lambda ks: len(ks) >= 3 and bool({n for _, n in ks} & k["kick"]) and bool({n for _, n in ks} & k["back"])
        then = history(d, lines, st, st0, t0, drum)
        pl = [x for x in pass_patterns(st, t0)[1] if x[1] is not None]
        stops = [e[0] for e in after(st, t0, ("run",)) if e[2] == 0]
        runs = []                                   # [pattern, what each of its passes played then] in turn; None: a stop
        for i, (t, p) in enumerate(pl):              # (a pattern edited while it plays changes from pass to pass)
            if i and any(pl[i - 1][0] < s <= t for s in stops):
                runs.append(None)                   # (a switch across a stop is not one while it plays)
            t1 = (pl[i + 1][0] - 1) if i + 1 < len(pl) else (st["trace"][-1][0] if st["trace"] else t)
            pats = then(t1)
            ks = frozenset(keyset(pats.get(str(p)) or pats["1"]))
            if runs and runs[-1] and runs[-1][0] == p:
                runs[-1][1].append(ks)
            else:
                runs.append([p, [ks]])
        # pattern a, then b, then a again, all while it ran: a's beat as it was left, b's as it was left, a's as it came back,
        # each a beat, b's unlike either (a pattern picked but never changed plays the same beat)
        back = any(None not in runs[i:i + 3] and runs[i][0] == runs[i + 2][0] and beat(runs[i][1][-1]) and beat(runs[i + 1][1][-1])
                   and beat(runs[i + 2][1][0]) and runs[i + 1][1][-1] not in (runs[i][1][-1], runs[i + 2][1][0]) for i in range(len(runs) - 2))
        kept = {frozenset(keyset(p)) for p in tr["patterns"].values() if beat(keyset(p))}
        o.update(beats_kept=len(kept), there_and_back=back, heard_in_turn=len(runs), running=bool(st["transport_running"]),
                 patterns={n: len(p["notes"]) for n, p in tr["patterns"].items()})
        return back and len(kept) >= 2 and o["running"], o

    if goal == "hatsout":
        # the start's steps as they were, a shuffle you hear on them at the end, the hats (and only they) silent while the
        # rest plays for 1.7 s or more (a muted row, another pattern or the hats taken out by hand), all back, never stopped
        tr, tr0 = drum(st), drum(st0)
        k = kinds(tr)
        rows = [r["note"] for r in tr["rows"]]
        main = keyset(playing(tr0))
        used = {n for _, n in main}
        hats, rest = k["hat"] & used, used - k["hat"]
        then = history(d, lines, st, st0, t0, drum)
        cuts = sorted({e[0] for e in after(st, t0, ("notes",)) if e[2] == 0})
        parts = []
        for a, b, pat, mute in segments(st, t0):
            edges = [a] + [c for c in cuts if a < c < b] + [b]
            parts += [(x, y, pat, mute) for x, y in zip(edges, edges[1:])]
        longest, run = 0, 0
        for a, b, pat, mute in parts:
            pats = then(a)
            notes = {n for _, n in keyset(pats.get(str(pat)) or pats["1"])} if pat else used
            heard = {n for n in notes if not mute & 1 and not (n in rows and mute & (2 << rows.index(n)))}
            if rest <= heard and not heard & hats:
                run += b - a
                longest = max(longest, run)
            else:
                run = 0
        p = playing(tr)
        moved = [n for n in p["notes"] if n["n"] in hats and n["s"] < p["length"] and n["s"] % (4 if p.get("swing8") else 2) == (2 if p.get("swing8") else 1)]
        late = [n["m"] for n in p["notes"] if n["n"] in hats and n["s"] % 2 == 1]
        shuffle = (p["swing"] >= 56 and bool(moved)) or (bool(late) and sum(late) / len(late) >= 2)
        mute_end = [e[3] for e in st["trace"] if e[1] == "mute" and e[2] == 0][-1]
        o.update(longest_hats_out_ms=longest, swing=p["swing"], swing_8ths=bool(p.get("swing8")), shuffle=shuffle,
                 steps_kept=keyset(p) == main, all_back=mute_end == 0, stopped=stopped_after(st, t0))
        return longest >= 1700 and shuffle and o["steps_kept"] and o["all_back"] and not o["stopped"], o
    raise SystemExit("no such goal: " + goal)


def plen(d):
    p = os.path.join(d, "prefix.txt")
    return len([ln for ln in open(p).read().splitlines() if ln.strip()]) if os.path.exists(p) else 0


def main():
    goal = sys.argv[1]
    G.use_layout(goal)                              # (replayed on the layout the goal is written for)
    d = sys.argv[2] if len(sys.argv) > 2 else os.path.join(HERE, "..", "..", "build", "fm1_sim", "sessions", "latest")
    lines = [ln for ln in open(os.path.join(d, "actions.txt")).read().splitlines() if ln.strip()]
    n0 = plen(d)
    st = replay(d, lines, "final")
    st0 = replay(d, lines[:n0], "start")
    t0 = st["line_ms"][n0] if n0 < len(st["line_ms"]) else 1 << 30     # the owner's first action
    log = [json.loads(ln) for ln in open(os.path.join(d, "log.jsonl"))] if os.path.exists(os.path.join(d, "log.jsonl")) else []
    done = json.load(open(os.path.join(d, "done.json"))) if os.path.exists(os.path.join(d, "done.json")) else None
    acts = [e for e in log if e["tool"] not in ("look", "done", "start", "read", "manual", "ask")]   # (the hands' and ears' actions)
    reached, seen = check(goal, st, st0, t0, d, lines)
    out = {"goal": goal, "reached": bool(reached), "actions": len(acts), "said": done, "seen": seen}
    if log:                                         # how well the FM-1 conveyed its controls (measures.py): measures.json
        run = next((json.load(open(os.path.join(d, f))) for f in ("run.json", "summary.json") if os.path.exists(os.path.join(d, f))), {})
        manual = G.manual_path()
        m = M.compute(goal, d, st, out, replay=lambda ls: replay(d, ls, "route"), sim=SIM,
                      manual_text=open(manual).read() if run.get("manual", True) and run.get("mode") != "bounded" and os.path.exists(manual) else None)
        json.dump(m, open(os.path.join(d, "measures.json"), "w"), indent=1)
        out["measures"] = M.summary(m)
    out["predictions"] = [{"step": e["step"], "tool": e["tool"], "args": {k: v for k, v in e["args"].items() if k != "expect"},
                           "expect": e["args"].get("expect", ""), "screen": e["screen"], "heard": e.get("heard", "")} for e in acts]
    json.dump(out, sys.stdout, indent=1)
    print()


main()
