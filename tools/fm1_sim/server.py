#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""The FM-1 as a set of tools for a naive player (an MCP server on stdio, standard library only).

Each tool is one thing a person does with the FM-1: press a button, hold one, turn a knob, play a key, wait, listen.
Every action asks for `expect`: what the player predicts will happen. The prediction is logged next to the screen that
followed, so a grader can tell a player who understood from one who got there by trying things.

The firmware runs in build/fm1_sim (firmware/test/fm1_sim.c), replaying the session's actions from power-on each time.
A session is a folder under build/fm1_sim/sessions/ (FM1_SIM_SESSION labels it, FM1_SIM_SESSION_NAME names it whole): actions.txt, log.jsonl, screen-N.png,
audio-N.wav (what each action sounded like, when it was not silence), drawn-N.json (what the firmware drew: the texts on
the screen, for perceive.py and measures.py; no tool returns it), state.json (for the grader only: no tool returns
it), heard.txt. build/fm1_sim/sessions/latest points at the newest (tools/fm1_sim/watch.py shows it live). A session on a
prepared FM-1 starts from a prefix of actions (FM1_SIM_PREFIX, or NEW_SESSION_PREFIX beside NEW_SESSION: a file of
actions), kept in prefix.txt; the player sees only the screen it leaves. With FM1_SIM_COACH=1 there is an `ask` tool too
(bounded.coach: answers from the manual's lines alone).

Claude Code starts this server once and shares it between every copy of the agent that uses it: run one player at a
time, or their actions mix in one session. bounded.py imports it instead, for the bounded owner (run.py --bounded)."""
import base64, json, os, re, struct, subprocess, sys, time, zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import perceive  # noqa: E402

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
SIM = os.path.join(ROOT, "build", "fm1_sim", "fm1_sim")
SESSIONS = os.path.join(ROOT, "build", "fm1_sim", "sessions")
BUTTONS = ["OCT-", "OCT+", "FX", "SEL", "ENV", "LFO", "EDIT", "GLO", "HOME", "SAVE", "ARP", "SEQ", "PLAY", "REC"]
KNOBS = ["SELECT", "ALGO", "K1", "K2", "K3", "K4", "PRESET"]
SCALE = 3

NEW = os.path.join(ROOT, "build", "fm1_sim", "NEW_SESSION")   # touched before a run: the next call starts afresh
NEW_PREFIX = NEW + "_PREFIX"                                  # ... on the FM-1 these actions leave (goals.py)
SESSION = ACTIONS = LOG = None
step = 0
RECORD = None                                                 # the last step's log record (run)
ON_RECORD = None                                              # called with each record before it is logged (bounded.py: what the owner perceived)


def new_session(label=None, prefix=None, name=None):
    """A session from power-on, or from a prefix's actions: its own folder (name: under SESSIONS), `latest` pointing at it"""
    global SESSION, ACTIONS, LOG, step, PROC
    if PROC:                                        # (the last session's simulator process ends with it)
        PROC[0].kill()
        PROC = None
    name = name or os.environ.get("FM1_SIM_SESSION_NAME") or time.strftime("%Y%m%d-%H%M%S") + "-%d" % os.getpid() + ("-" + label if label else "")
    SESSION = os.path.join(SESSIONS, name)
    os.makedirs(SESSION, exist_ok=True)
    latest = os.path.join(SESSIONS, "latest")
    try:
        if os.path.islink(latest) or os.path.exists(latest):
            os.remove(latest)
        os.symlink(name, latest)
    except OSError:
        pass
    ACTIONS = os.path.join(SESSION, "actions.txt")
    LOG = os.path.join(SESSION, "log.jsonl")
    pre = [ln for ln in (open(prefix).read().splitlines() if prefix else []) if ln.strip()]
    open(os.path.join(SESSION, "prefix.txt"), "w").write("".join(ln + "\n" for ln in pre))
    open(ACTIONS, "w").write("".join(ln + "\n" for ln in pre))
    step = 0
    HEARD_BEFORE.clear()                            # (an owner new to this FM-1 has heard nothing of it)
    return run([], "start", {})                     # the FM-1 as the player finds it (the watcher's first screen)


# A series of tasks in one session (series.py: FM1_SIM_TASKS, a JSON file {"run": its folder's name, "tasks": [{"name",
# "text", "prefix": [action lines], "cap": actions}]}): the owner keeps its memory from task to task, and each task is a
# segment of its own, <run>/NN-<name>/, which starts on the FM-1 its prefix leaves (a helper sets it up), and ends when the
# owner calls task_done or has taken the task's cap of actions. Each step's state is kept (state-NNN.json) for the grader.
TASKS = json.load(open(os.environ["FM1_SIM_TASKS"])) if os.environ.get("FM1_SIM_TASKS") else None
TASK_I = 0                                                    # the task going on (len(tasks): all done)
TASK_ACTS = 0                                                 # its actions so far


def task_begin():
    """The task TASK_I's segment, on the FM-1 its prefix leaves"""
    global TASK_ACTS
    t = TASKS["tasks"][TASK_I]
    name = os.path.join(TASKS["run"], "%02d-%s" % (TASK_I + 1, t["name"]))
    pre = os.path.join(SESSIONS, TASKS["run"], ".prefix-%02d" % (TASK_I + 1))
    os.makedirs(os.path.dirname(pre), exist_ok=True)
    open(pre, "w").write("".join(a + "\n" for a in t["prefix"]))
    TASK_ACTS = 0
    return new_session(prefix=pre, name=name)


def task_text(i):
    t = TASKS["tasks"][i]
    return "Task %d of %d: %s" % (i + 1, len(TASKS["tasks"]), t["text"])


def task_end(result, belief, by):
    """The task going on ends (by the owner, or by its cap); the next begins: what the owner is told, with the FM-1 the
    helper left (the screen, the lights, what goes on)"""
    global TASK_I
    json.dump({"result": result, "belief": belief, "by": by, "actions": TASK_ACTS, "t": time.time()},
              open(os.path.join(SESSION, "task-end.json"), "w"))
    TASK_I += 1
    if TASK_I >= len(TASKS["tasks"]):
        return [{"type": "text", "text": "That was the last task. Call done now (result: reached), with a word on how it went."}]
    data, settled, _, _, senses = task_begin()
    remember_heard(RECORD, "around")
    return [{"type": "text", "text": "The helper takes over for a moment: you let go of everything, and they set the FM-1 up for the "
                                     "next task. " + task_text(TASK_I) + " Here is the FM-1 now:"}] + screens(data, settled) + told(senses)


def session_check():
    """A new session when the flag file is there (its text: the run's label) or none is open yet. A server whose session
    run.py named (FM1_SIM_SESSION_NAME) never takes the flag: runs side by side each keep their own session"""
    if TASKS:
        if SESSION is None:
            task_begin()
        return
    if os.path.exists(NEW) and not os.environ.get("FM1_SIM_SESSION_NAME"):
        label = open(NEW).read().strip() or None
        os.remove(NEW)
        prefix = None
        if os.path.exists(NEW_PREFIX):
            prefix = os.path.join(SESSIONS, ".prefix-%d" % os.getpid())
            os.replace(NEW_PREFIX, prefix)
        new_session(label, prefix)
    elif SESSION is None:
        new_session(os.environ.get("FM1_SIM_SESSION"), os.environ.get("FM1_SIM_PREFIX"))


def png(ppm_path, out_path, cover=None):
    """The screen (a PPM) as a PNG, SCALE times as big; cover: a box (x0, y0, x1, y1) a bounded owner's look sees only
    as a card of text (perceive.mask)"""
    d = open(ppm_path, "rb").read()
    w = h = 240
    px = d[len(d) - w * h * 3:]
    if cover:
        px = perceive.mask(px, cover)
    raw = bytearray()
    for y in range(h):
        row = px[y * w * 3:(y + 1) * w * 3]
        big = b"".join(row[i:i + 3] * SCALE for i in range(0, len(row), 3))
        raw += (b"\x00" + big) * SCALE

    def chunk(t, b):
        return struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b) & 0xFFFFFFFF)

    data = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w * SCALE, h * SCALE, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(bytes(raw))) + chunk(b"IEND", b""))
    open(out_path, "wb").write(data)
    return data


SERVE = os.environ.get("FM1_SIM_SERVE", "1") != "0"   # one simulator process a session (fm1_sim --serve), each step playing only its
PROC = None                                           # own lines; 0: every step replays the session from power-on. PROC: (the
                                                      # process, its session)


def served(lines, first, outs):
    """A step on the session's fm1_sim --serve process (started, and caught up on the actions before `first`, when there is
    none for this session): its exit code as a replay's, None when the process failed (the caller replays instead). A
    refused step ends the process: the next starts afresh from actions.txt, which no longer holds it"""
    global PROC
    try:
        if PROC and (PROC[1] != SESSION or PROC[0].poll() is not None):
            PROC[0].kill()
            PROC = None
        if PROC is None:
            p = subprocess.Popen([SIM, "--serve"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
            PROC = (p, SESSION)
            before = open(ACTIONS).read().splitlines()[:first - 1]
            if before and serve_step(p, before, {"ppm": ""}) != 0:
                raise RuntimeError("the session's lines so far were refused")
        rc = serve_step(PROC[0], lines, outs)
        if rc == 3:
            PROC[0].kill()
            PROC = None
        return rc
    except (OSError, RuntimeError, ValueError):
        if PROC:
            PROC[0].kill()
        PROC = None
        return None


def serve_step(p, lines, outs):
    """One step's lines to a --serve process, and its outputs' paths ({"ppm": ""}: none, a catch-up); its exit code"""
    tab = lambda keys: "".join("\t%s=%s" % (k, outs.get(k, "")) for k in keys)
    p.stdin.write("@begin" + tab(("heard", "wav")) + "\n" + "".join(ln + "\n" for ln in lines)
                  + "@end" + tab(("ppm", "state", "settled", "now", "drawn", "drawn_settled")) + "\n")
    p.stdin.flush()
    while True:
        ln = p.stdout.readline()
        if not ln:
            raise RuntimeError("fm1_sim --serve ended")
        if ln.startswith("@ok "):
            return int(ln.split()[1])


def run(lines, tool, args, log=True):
    """Append the action lines, replay the session, log it (log False: the caller adds to the record and logs it, with
    log_write); the new screen as PNG bytes, the settled one (None when the same), what was heard, the simulator's exit
    code and the senses. RECORD: the step's log record (its `lines`: the first and last of its lines in actions.txt; its
    `drawn`, `drawn_settled`: what the firmware drew, perceive.py's input)"""
    global step, RECORD
    first = sum(1 for _ in open(ACTIONS)) + 1        # this action's first line: its audio from there
    with open(ACTIONS, "a") as f:
        for ln in lines:
            f.write(ln + "\n")
    ppm = os.path.join(SESSION, "screen.ppm")
    heard = os.path.join(SESSION, "heard.txt")
    settled_ppm = os.path.join(SESSION, "settled.ppm")
    wav = os.path.join(SESSION, "audio-%03d.wav" % (step + 1))
    t = time.time()
    now = os.path.join(SESSION, "now.txt")
    drawn = os.path.join(SESSION, "drawn-%03d.json" % (step + 1))
    drawn_settled = os.path.join(SESSION, "drawn-%03d-settled.json" % (step + 1))
    outs = {"ppm": ppm, "state": os.path.join(SESSION, "state.json"), "heard": heard, "settled": settled_ppm, "now": now, "drawn": drawn,
            "drawn_settled": drawn_settled, "wav": wav if lines else ""}
    rc = served(lines, first, outs) if SERVE else None
    if rc is None:                                  # (a replay of the whole session: FM1_SIM_SERVE=0, or the --serve process failed)
        env = dict(os.environ, FM1_SIM_NOW=now, FM1_SIM_DRAWN=drawn, FM1_SIM_DRAWN_SETTLED=drawn_settled,
                   **({"FM1_SIM_WAV": wav, "FM1_SIM_WAV_FROM": str(first)} if lines else {}))
        rc = subprocess.run([SIM, ACTIONS, ppm, outs["state"], heard, settled_ppm], capture_output=True, text=True, env=env).returncode
    r = subprocess.CompletedProcess([], rc)
    sim_ms = int((time.time() - t) * 1000)
    if r.returncode == 3:                           # refused: its lines go again, so the session replays past it
        keep = open(ACTIONS).read().splitlines()[:first - 1]
        open(ACTIONS, "w").write("".join(ln + "\n" for ln in keep))
    step += 1
    if TASKS and os.path.exists(outs["state"]):     # (series.py: each step's state, for actions to success)
        open(os.path.join(SESSION, "state-%03d.json" % step), "w").write(open(outs["state"]).read())
    shot = os.path.join(SESSION, "screen-%03d.png" % step)
    data = png(ppm, shot)
    settled = None
    if os.path.exists(settled_ppm) and open(settled_ppm, "rb").read() != open(ppm, "rb").read():
        settled_shot = os.path.join(SESSION, "screen-%03d-settled.png" % step)
        settled = png(settled_ppm, settled_shot)
    elif os.path.exists(drawn_settled):
        os.remove(drawn_settled)
    listened = sum(1 for ln in lines if ln.startswith(("listen", "phrase")))
    text = ""
    if listened and os.path.exists(heard):              # this action's listen: the last block of the replay's heard file
        blocks = open(heard).read().strip().split("notes:")
        text = ("notes:" + blocks[-1]).strip() if len(blocks) > 1 else ""
    around = open(now).read() if os.path.exists(now) else ""
    global DRUMS, TRACKS
    try:
        st = json.load(open(os.path.join(SESSION, "state.json")))
        leds = st.get("leds", {})
        DRUMS = {r["note"]: r["name"] for t in st.get("tracks", []) if t.get("kind") == "drum" for r in t.get("rows", [])}
        TRACKS = {t["index"]: (t.get("name", ""), t.get("kind") == "drum") for t in st.get("tracks", [])}
    except (OSError, ValueError):
        leds = {}
    senses = {"lights": lights_words(leds), "around": heard_words(around, "Going on around you, you hear", busy=True), "hands": hands_words()}
    RECORD = {"step": step, "tool": tool, "args": args, "screen": os.path.basename(shot),
              "settled": "screen-%03d-settled.png" % step if settled else None, "heard": unbusy(text), **senses,
              "busy": dict(around=busy_figures(around), **({"listen": busy_figures(text)} if tool == "listen" else {})),
              "audio": os.path.basename(wav) if lines and os.path.exists(wav) else None,
              "lines": [first, first + len(lines) - 1] if lines and r.returncode != 3 else None,
              "drawn": os.path.basename(drawn) if os.path.exists(drawn) else None,
              "drawn_settled": os.path.basename(drawn_settled) if settled and os.path.exists(drawn_settled) else None,
              "leds": leds, "sim_rc": r.returncode, "sim_ms": sim_ms, "t": time.time()}
    if tool == "listen":                            # (what the listen tells the owner, compared with what it heard before)
        RECORD["heard_said"] = heard_words(text, "You hear", busy=True)
    if ON_RECORD:
        ON_RECORD(RECORD)
    if log:
        log_write(RECORD)
    return data, settled, text, r.returncode, senses


def log_write(rec):
    with open(LOG, "a") as f:
        f.write(json.dumps(rec) + "\n")


def screens(data, settled):
    """The screen right after the action, and (when it differs) a moment later with nothing touched"""
    if not settled:
        return [img(data)]
    return [{"type": "text", "text": "Right after:"}, img(data),
            {"type": "text", "text": "A moment later, if you touch nothing (messages gone):"}, img(settled)]


DRUMS = {}                                      # the drum kit's rows by note (run: from the state), for hearing its hits by name
TRACKS = {}                                     # each track's (name, drum track) by index (run: from the state)
HEARD_BEFORE = {}                               # each track's hits a bar when the owner last heard it (remember_heard)


def heard_words(text, lead="You hear", busy=False):
    """What a person with a good ear would say: silence or sound, how many sounds, the melody if a sequence played (busy:
    and how busy it sounds, against the last time the owner heard it)"""
    info = dict(ln.split(": ", 1) for ln in text.splitlines() if ": " in ln)
    peak = float(info.get("peak", "0") or 0)
    notes = info.get("notes", "(none)")
    sounds = int(info.get("sounds", "0") or 0)
    if peak < 1000:
        return lead + ": silence."
    if notes == "(none)" and info.get("end_peak") and float(info["end_peak"]) < 1000:
        return lead + ": sound dying away, then silence."
    out = lead + ": " + ("two or more different sounds at once." if sounds >= 2 else "sound.")
    if notes != "(none)":                       # (a drum kit's hits are heard as its drums, not as pitches: the kit's rows name them)
        out += " A sequence plays these, in order: " + " ".join(drum_or_note(n) for n in notes.split()) + "."
        if info.get("feel", "-") != "-":
            out += " Its timing: " + info["feel"] + "."
    return out + (busy_words(busy_of(info)) if busy else "")


def drum_or_note(n):
    """A note heard ("F3"): the kit's drum it plays, else the note"""
    return DRUMS.get(NOTE.index(n[:-1]) + 12 * (int(n[-1]) + 1), n) if n[:-1] in NOTE and n[-1].isdigit() else n


# How busy the sequence sounds (README.md "Hearing how busy it is"): the notes its tracks started in the window (fm1_sim's
# `ticks: FROM TO BAR` and `hits: TICK:TRACK:NOTE ...`, a hit at TICK in the window when FROM < TICK <= TO, in clock ticks
# since the transport started), counted over a span of whole beats a loop repeats in: whole bars' worth, else whole half
# bars, else whole beats; scaled to a bar of the meter at its tempo
BEAT = 24                                       # clock ticks a quarter note (engine.h)
SAME = 0.11                                     # a change smaller than this part of the figure (and than one hit) is heard as
                                                # the same: adults' number sense (Halberda & Feigenson 2008, Weber fraction ~0.11)


def busy_span(a, b, bar):
    """The span of the window (FROM, TO] its hits are counted over: (lo, hi, how) with how "bars" (whole bars' worth of
    whole beats, from the first beat heard whole), "half" (whole half bars, on their bar's half-bar lines), "beats" (whole
    beats, at least half a bar of them) or "short" (less: too short to tell)"""
    lo = (a // BEAT + 1) * BEAT
    n = (b - lo) // bar
    if n >= 1:
        return lo, lo + n * bar, "bars"
    if bar % (2 * BEAT) == 0:
        half = bar // 2
        lo, hi = (a // half + 1) * half, b // half * half
        if hi > lo:
            return lo, hi, "half"
    lo, hi = (a // BEAT + 1) * BEAT, b // BEAT * BEAT
    return lo, hi, "beats" if (hi - lo) * 2 >= bar else "short"


def busy_of(info):
    """How busy the hits in a hearing's lines (a dict) are: None when no sequence played; {"short": True} when the window
    was too short to tell; else {"tracks": [{key, name, drum, per_bar, parts: [(drum, per_bar)]}], "how" (busy_span's),
    "beats" counted, "bar_beats"}"""
    if "ticks" not in info or info.get("hits", "(none)").strip() == "(none)":
        return None
    a, b, bar = (int(x) for x in info["ticks"].split())
    hits = [tuple(int(x) for x in h.split(":")) for h in info["hits"].split()]
    if bar <= 0 or b <= a:
        return None
    lo, hi, how = busy_span(a, b, bar)
    if how == "short":
        return {"short": True}
    span, window = (hi - lo) / bar, (b - a) / bar
    out = []
    for t in sorted({h[1] for h in hits}):
        mine = [h for h in hits if h[1] == t]
        inside = [h for h in mine if lo <= h[0] < hi]
        use, over = (inside, span) if inside else (mine, window)   # (a track that hit only outside it: the whole window)
        name, drum = TRACKS.get(t, ("", False))
        parts = {}
        for h in use:
            nm = DRUMS.get(h[2], NOTE[h[2] % 12] + str(h[2] // 12 - 1)) if drum else ""
            parts[nm] = parts.get(nm, 0) + 1
        out.append({"key": "%d %s" % (t, name), "name": name or "%s track %d" % ("drum" if drum else "note", t + 1), "drum": drum,
                    "per_bar": len(use) / over, "parts": sorted(((k, v / over) for k, v in parts.items()), key=lambda x: (-x[1], x[0])) if drum else []})
    return {"tracks": out, "how": how, "beats": (hi - lo) // BEAT, "bar_beats": bar // BEAT}


def per_bar_words(x, unit):
    if x < 0.75:                                # (sparser than one a bar)
        return "about one %s every %d bars" % (unit, max(2, int(1 / x + 0.5)))
    n = int(x + 0.5)
    return "about %d %s%s a bar" % (n, unit, "" if n == 1 else "s")


def compared(now, was):
    """How a person hears now against was (hits a bar)"""
    rn, rw = int(now + 0.5), int(was + 0.5)
    if rn == rw:
        return "the same as before"
    if abs(now - was) < max(1.0, SAME * max(now, was)):
        return "about the same as before (%d)" % rw
    return "%s than before (%d)" % ("busier" if now > was else "sparser", rw)


def busy_words(b):
    """How busy it sounds, as a sentence to add to a hearing ("" when no sequence played)"""
    if b is None:
        return ""
    if "short" in b:
        return " It was too short a moment to tell how busy it is."
    parts = []
    for tr in b["tracks"]:
        s = per_bar_words(tr["per_bar"], "hit" if tr["drum"] else "note")
        if len(tr["parts"]) > 1:
            s += " (" + ", ".join("%s %s" % (nm, "%d" % int(f + 0.5) if f >= 0.75 else "<1") for nm, f in tr["parts"]) + ")"
        if tr["key"] in HEARD_BEFORE:
            s += ", " + compared(tr["per_bar"], HEARD_BEFORE[tr["key"]])
        parts.append(("%s: " % tr["name"] if len(b["tracks"]) > 1 else "") + s)
    whole = {"half": " (from the half bar you heard whole)",
             "beats": " (from the %d whole beats you heard of its %d-beat bar)" % (b["beats"], b["bar_beats"])}.get(b["how"], "")
    return " How busy it is%s: %s." % (whole, "; ".join(parts))


def busy_figures(text):
    """Each track's hits a bar in a hearing's raw text ({} when no sequence played, or too short to tell)"""
    b = busy_of(dict(ln.split(": ", 1) for ln in text.splitlines() if ": " in ln))
    return {tr["key"]: round(tr["per_bar"], 3) for tr in b["tracks"]} if b and "tracks" in b else {}


def remember_heard(rec, which):
    """The owner was told a step's hearing (which: "around" or "listen"): what it heard is what the next is compared with"""
    HEARD_BEFORE.update((rec or {}).get("busy", {}).get(which, {}))


def unbusy(text):
    """A hearing's raw text without its hits (the log's `heard`)"""
    return "\n".join(ln for ln in text.splitlines() if not ln.startswith(("ticks:", "hits:")))


# the keyboard (panel.c panel_key: key n plays MIDI note 53 + n - 1 + 12 * octave): F3 to G5 at octave 0
NOTE = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]
FLAT = {"Db": "C#", "Eb": "D#", "Gb": "F#", "Ab": "G#", "Bb": "A#"}


def key_note(k, octave):
    p = 53 + k - 1 + 12 * octave
    return "%s%d" % (NOTE[p % 12], p // 12 - 1)


def key_colour(k):
    return "black" if NOTE[(53 + k - 1) % 12].endswith("#") else "white"


def octave_now():
    try:
        return json.load(open(os.path.join(SESSION, "state.json"))).get("octave", 0)
    except (OSError, ValueError, TypeError):
        return 0


def key_name(k, octave):
    """A key as a person names it: by its place among the white or the black keys, and the note it plays now"""
    w = k in perceive.WHITE
    return "%s key %d (%s)" % ("white" if w else "black", (perceive.WHITE if w else perceive.BLACK).index(k) + 1, key_note(k, octave))


def key_of(x, octave):
    """A key by its place ("white 3" or "step 3": the third white key from the left; "black 2") or by its note at the
    octave the keys play now ("C4", "F#3", "Bb3"); None when no key plays it. Never by a number 1..27: a person sees
    white and black keys"""
    m = re.fullmatch(r"\s*(white|step|black)(?:\s*key)?\s*(\d+)\s*", str(x), re.I)
    if m:
        row = perceive.BLACK if m.group(1).lower() == "black" else perceive.WHITE
        n = int(m.group(2))
        return row[n - 1] if 1 <= n <= len(row) else None
    m = re.fullmatch(r"\s*([A-Ga-g])([#b]?)(-?\d)\s*", str(x))
    if not m:
        return None
    name = m.group(1).upper() + m.group(2)
    name = FLAT.get(name, name)
    if name not in NOTE:                        # (E#, B#, Cb, Fb)
        return None
    k = (int(m.group(3)) + 1) * 12 + NOTE.index(name) - 53 - 12 * octave + 1
    return k if 1 <= k <= 27 else None


def lights_words(leds):
    """The panel's lights as a person sees them, from the simulator's LED state (main.c's): PLAY's colour, the lit,
    breathing and dimly glowing buttons, and the keys' lights by note"""
    o = octave_now()
    name = lambda n: key_name(int(n[4:]), o) if n.startswith("KEY ") else n
    by = {}
    for n, st in leds.items():
        by.setdefault(st, []).append(name(n))
    parts = ["PLAY " + leds.get("PLAY", "dark")]
    for st in ("lit", "half lit", "breathing", "glowing dimly"):
        xs = [x for x in by.get(st, []) if x != "PLAY"]
        if xs:
            parts.append(st + ": " + ", ".join(xs))
    return "The panel's lights: " + "; ".join(parts) + "."


def schema(props, required):
    return {"type": "object", "properties": props, "required": required, "additionalProperties": False}


KEY_HOW = ("\"white N\" (the Nth white key from the left, 1 to 16; \"step N\" names the same key), \"black N\" (the Nth "
           "black key from the left, 1 to 11), or the note it plays at the octave the keys are on now, such as \"C4\", \"F#3\" "
           "or \"Bb3\"")
KEYBOARD = ("27 keys, 16 white and 11 black as on any keyboard, from F3 to G5 at the default octave (OCT- / OCT+ shift the "
            "notes they play by an octave): " + ", ".join(key_name(k, 0) for k in range(1, 28)) + ". Middle C, C4, is white key 5.")
KEYS = {"type": "array", "items": {"type": "string"}, "minItems": 1, "maxItems": 10,
        "description": "The key, or the keys of a chord (pressed together): each named " + KEY_HOW + ". " + KEYBOARD}
HOLD_MS = 1000      # a held button or key stays down this long before the owner sees the screen: a person who holds one
                    # looks at what it shows before the next move (a look: a saccade and a few fixations, about 1 s, Card,
                    # Moran & Newell 1983; bounded.py's --look-ms), so a held layer (held_ui.c HL_VIEW_MS, 600 ms) shows
EXPECT = {"type": "string", "description": "What you expect to see on the screen, or hear, right after this action."}
TOOLS = [
    {"name": "look", "description": "Look at the FM-1's screen without touching anything.",
     "inputSchema": schema({}, [])},
    {"name": "press", "description": "Press and release one button. Buttons: " + ", ".join(BUTTONS) + ".",
     "inputSchema": schema({"button": {"type": "string", "enum": BUTTONS}, "expect": EXPECT}, ["button", "expect"])},
    {"name": "hold", "description": "Press a button and keep holding it (until release), looking at the screen meanwhile (about a second passes). Use for combinations: hold, then press or turn something else, then release.",
     "inputSchema": schema({"button": {"type": "string", "enum": BUTTONS}, "expect": EXPECT}, ["button", "expect"])},
    {"name": "release", "description": "Let go of a held button.",
     "inputSchema": schema({"button": {"type": "string", "enum": BUTTONS}, "expect": EXPECT}, ["button", "expect"])},
    {"name": "turn", "description": "Turn a knob by a number of clicks: positive clockwise, negative counter-clockwise. Knobs: " + ", ".join(KNOBS) + ".",
     "inputSchema": schema({"knob": {"type": "string", "enum": KNOBS}, "clicks": {"type": "integer", "minimum": -64, "maximum": 64}, "expect": EXPECT}, ["knob", "clicks", "expect"])},
    {"name": "play_key", "description": "Play one key, or a chord of several keys pressed together: press and let go, as you would for a single note or chord. Name each key as white N, black N (or step N) or by its note (see keys). To hold keys (a chord held on, or keys held while you do something else) use key_down and key_up instead.",
     "inputSchema": schema({"keys": KEYS, "expect": EXPECT}, ["keys", "expect"])},
    {"name": "key_down", "description": "Press one key, or several together as a chord, and keep them held (until key_up), looking at the screen meanwhile (about a second passes): for held notes, or keys held while you turn or press something else. Keys are named as for play_key.",
     "inputSchema": schema({"keys": KEYS, "expect": EXPECT}, ["keys", "expect"])},
    {"name": "key_up", "description": "Let go of held keys (together).",
     "inputSchema": schema({"keys": KEYS, "expect": EXPECT}, ["keys", "expect"])},
    {"name": "play_along", "description": "Play a phrase in time, as a musician plays along with a beat: you listen, count, "
     "and come in on the next bar line you hear (of the pattern playing, or of a count-in's clicks), playing each note on the "
     "beat you mean. Like anyone, you land a few milliseconds early or late, and now and then more. With no beat to hear "
     "(nothing playing), you start at once at the tempo the screen shows. Use it for live takes and for playing with the "
     "music; use play_key, key_down and key_up for single notes and chords.",
     "inputSchema": schema({"notes": {"type": "array", "minItems": 1, "maxItems": 64, "items": schema({
         "keys": KEYS, "beat": {"type": "number", "minimum": 1, "maximum": 65, "description": "When to play it, in beats from where you come in: 1 is the first beat of that bar, 1.5 the 'and' after it, 2.25 the second 16th of beat 2; in 4/4, 5 is beat 1 of the next bar. Up to 16 bars."},
         "length": {"type": "number", "exclusiveMinimum": 0, "maximum": 16, "description": "How long you hold it, in beats (0.25 a 16th, 0.5 an 8th, 1 a quarter)."}},
         ["keys", "beat", "length"])},
         "start": {"type": "string", "enum": ["next bar line", "now"], "description": "Come in on the next bar line you hear (as usual), or at once."},
         "expect": EXPECT}, ["notes", "start", "expect"])},
    {"name": "wait", "description": "Let time pass (milliseconds, up to 10000) without touching anything.",
     "inputSchema": schema({"ms": {"type": "integer", "minimum": 1, "maximum": 10000}, "expect": EXPECT}, ["ms", "expect"])},
    {"name": "listen", "description": "Listen for a while (milliseconds, up to 10000), keeping held keys and buttons held. You are told whether you hear sound and, if a sequence plays, its notes and how busy it is.",
     "inputSchema": schema({"ms": {"type": "integer", "minimum": 1, "maximum": 10000}, "expect": EXPECT}, ["ms", "expect"])},
    {"name": "done", "description": "Say you are finished: you reached the goal, or you are giving up. Describe what you believe the FM-1's state is now.",
     "inputSchema": schema({"result": {"type": "string", "enum": ["reached", "gave_up"]}, "belief": {"type": "string"}}, ["result", "belief"])},
]


def hands_words():
    """What a person's hands are holding down, which they always feel (the buttons and keys held, from the session's
    actions): '' when nothing"""
    btns, keys = [], set()
    for ln in open(ACTIONS).read().splitlines():
        v, _, rest = ln.partition(" ")
        if v == "down" and rest not in btns:
            btns.append(rest)
        elif v in ("up", "press") and rest in btns:  # (a press of a button held lets it go: fm1_sim's press ends with its release)
            btns.remove(rest)
        elif v in ("keysdown", "keysup", "keydown", "keyup"):
            ks = {int(k) for k in rest.split(",") if k.strip().isdigit()}
            keys = keys | ks if v.endswith("down") else keys - ks
    o = octave_now()
    held = btns + [key_name(k, o) for k in sorted(keys)]
    return "Your hands are holding down: %s." % ", ".join(held) if held else ""


def told(senses):
    """What a person notices with the action besides the screen: the panel's lights, what is going on to hear, and what
    their hands hold down"""
    return [{"type": "text", "text": senses["lights"]}, {"type": "text", "text": senses["around"]}] + \
        ([{"type": "text", "text": senses["hands"]}] if senses.get("hands") else [])


def call(tool, a):
    session_check()
    if tool == "look":
        data, settled, _, _, senses = run([], tool, a)
        remember_heard(RECORD, "around")
        return screens(data, settled) + told(senses)
    if TASKS and TASK_I < len(TASKS["tasks"]) and tool == "done":
        return [{"type": "text", "text": "There are tasks left. When you have finished this one, or give up on it, call task_done."}]
    if TASKS and tool == "task_done":
        if TASK_I >= len(TASKS["tasks"]):
            return [{"type": "text", "text": "There are no tasks left. Call done."}]
        run([], tool, a)
        return task_end(a.get("result"), a.get("belief", ""), "owner")
    if TASKS and TASK_I >= len(TASKS["tasks"]) and tool in ACTS:
        return [{"type": "text", "text": "Nothing happened: all the tasks are over. Call done."}]
    if tool == "done":
        with open(os.path.join(SESSION, "done.json"), "w") as f:
            json.dump(a, f)
        run([], tool, a)
        return [{"type": "text", "text": "Noted. Stop here."}]
    if tool == "ask" and COACH:                     # (run.py --coach: the coach, from the manual's text alone)
        import bounded
        said = bounded.coach(a.get("question", ""), bounded.manual_text(), bounded.model_call(os.environ.get("FM1_SIM_COACH_MODEL", "haiku"), thinking=False))
        run([], tool, a, log=False)
        RECORD.update(coach=said)
        log_write(RECORD)
        return [{"type": "text", "text": said["told"]}]
    if tool not in ACTS:
        raise ValueError("no such tool")
    if not str(a.get("expect", "")).strip():
        return [{"type": "text", "text": "Say what you expect first (the expect field), then act."}]
    wrong = invalid(tool, a)
    if wrong:
        return [{"type": "text", "text": "Nothing happened: " + wrong}]
    data, settled, text, rc, senses = run(lines_for(tool, a), tool, a)
    out = screens(data, settled)
    if tool == "listen":
        out.append({"type": "text", "text": RECORD["heard_said"]})
    elif tool in ("play_key", "key_down", "play_along"):   # (focused: while listening, the keys down, or playing)
        out.append({"type": "text", "text": heard_words(text, {"play_along": "While you played, you hear"}.get(tool, "While the keys are down, you hear"))})
    if tool == "play_along":
        out.append({"type": "text", "text": came_in()})
    out += told(senses) if tool != "listen" else [{"type": "text", "text": senses["lights"]}] + \
        ([{"type": "text", "text": senses["hands"]}] if senses["hands"] else [])
    remember_heard(RECORD, "listen" if tool == "listen" else "around")
    if rc == 3:
        out.append({"type": "text", "text": "(That action could not be done.)"})
    if TASKS:
        global TASK_ACTS
        TASK_ACTS += 1
        if TASK_ACTS >= TASKS["tasks"][TASK_I].get("cap", 10 ** 6):
            out.append({"type": "text", "text": "Time is up for this task: that was as long as you can spend on it."})
            out += task_end("time_up", "", "limit")
    return out


ACTS = ("press", "hold", "release", "turn", "play_key", "key_down", "key_up", "play_along", "wait", "listen")   # (the hands' and ears' actions)


def came_in():
    """How play along came in, as a person playing along knows it"""
    try:
        came = json.load(open(os.path.join(SESSION, "state.json"))).get("phrase_start", "")
    except (OSError, ValueError):
        came = ""
    return {"count-in": "You came in on the downbeat after the count-in.",
            "bar": "You came in on the next bar line of what is playing.",
            "no beat": "You heard no beat to play along with, so you started at once, at the tempo the screen shows.",
            "now": "You started at once."}.get(came, "")


def lines_for(tool, a, o=None):
    """The simulator's action lines for a tool call (ACTS), the keys named at octave o (default: the octave now)"""
    o = octave_now() if o is None else o
    ks = lambda: ",".join(str(key_of(k, o)) for k in (a.get("keys") or [a.get("key")]))
    m = {"press": lambda: ["press " + a["button"]], "hold": lambda: ["down " + a["button"], "wait %d" % HOLD_MS],
         "release": lambda: ["up " + a["button"]], "turn": lambda: ["turn %s %d" % (a["knob"], a["clicks"])],
         "play_key": lambda: ["keysdown " + ks(), "listen 150", "keysup " + ks()],   # (heard while pressed)
         "key_down": lambda: ["keysdown " + ks(), "listen %d" % HOLD_MS], "key_up": lambda: ["keysup " + ks()],
         "wait": lambda: ["wait %d" % a["ms"]], "listen": lambda: ["listen %d" % a["ms"]],
         "play_along": lambda: ["phrase %s %s" % ("now" if a.get("start") == "now" else "bar",
                                                  ";".join("%g:%g:%s" % (float(x["beat"]), float(x["length"]), ",".join(str(key_of(k, o)) for k in x["keys"]))
                                                           for x in a["notes"]))]}
    if tool not in m:
        raise ValueError("no such tool")
    return m[tool]()


def invalid(tool, a):
    """What is wrong with an action's arguments, None when nothing (the schema's limits, which a client may not check:
    an action the simulator refuses would stop every replay after it)"""
    if tool in ("press", "hold", "release") and a.get("button") not in BUTTONS:
        return "there is no button %r. Buttons: %s." % (a.get("button"), ", ".join(BUTTONS))
    if tool == "turn":
        if a.get("knob") not in KNOBS:
            return "there is no knob %r. Knobs: %s." % (a.get("knob"), ", ".join(KNOBS))
        if not isinstance(a.get("clicks"), int) or not 1 <= abs(a["clicks"]) <= 64:
            return "clicks must be a whole number from -64 to 64, not 0."
    if tool in ("play_key", "key_down", "key_up"):
        k = a.get("keys") or ([a["key"]] if "key" in a else [])
        o = octave_now()
        if not k or len(k) > 10:
            return "name 1 to 10 keys."
        bad = [x for x in k if key_of(x, o) is None]
        if bad:
            return "no key %s: name a key %s; at this octave the keys run from %s to %s." % (", ".join(map(str, bad)), KEY_HOW, key_note(1, o), key_note(27, o))
    if tool == "play_along":
        ns, o = a.get("notes"), octave_now()
        if not isinstance(ns, list) or not 1 <= len(ns) <= 64:
            return "play 1 to 64 notes."
        for x in ns:
            if not isinstance(x, dict) or not isinstance(x.get("beat"), (int, float)) or not 1 <= x["beat"] <= 65:
                return "each note needs a beat from 1 to 65."
            if not isinstance(x.get("length"), (int, float)) or not 0 < x["length"] <= 16:
                return "each note needs a length of more than 0 and up to 16 beats."
            k = x.get("keys") or []
            if not k or len(k) > 10 or any(key_of(y, o) is None for y in k):
                return "each note needs 1 to 10 keys, each named %s; at this octave the keys run from %s to %s." % (KEY_HOW, key_note(1, o), key_note(27, o))
    if tool in ("wait", "listen") and not (isinstance(a.get("ms"), int) and 1 <= a["ms"] <= 10000):
        return "ms must be a whole number from 1 to 10000."
    return None


def img(data):
    return {"type": "image", "data": base64.b64encode(data).decode(), "mimeType": "image/png"}


def reply(i, result=None, error=None):
    msg = {"jsonrpc": "2.0", "id": i}
    if error:
        msg["error"] = {"code": -32603, "message": error}
    else:
        msg["result"] = result
    sys.stdout.write(json.dumps(msg) + "\n")
    sys.stdout.flush()


COACH = os.environ.get("FM1_SIM_COACH") == "1"
if TASKS:
    TOOLS.insert(-1, {"name": "task_done", "description": "Say you have finished the task you are on: you did it, or you are giving up on it. Describe what you believe the FM-1's state is now. You are then given the next task.",
                      "inputSchema": schema({"result": {"type": "string", "enum": ["reached", "gave_up"]}, "belief": {"type": "string"}}, ["result", "belief"])})
if COACH:
    TOOLS.insert(-1, {"name": "ask", "description": "Ask the coach a question about the FM-1. The coach knows only the printed controls sheet: it points you to the lines of it that answer you, or says it doesn't say.",
                      "inputSchema": schema({"question": {"type": "string"}}, ["question"])})


def serve():
    """The MCP server on stdio (Claude Code starts it: the attentive owner's tools)"""
    if os.environ.get("FM1_SIM_SESSION_NAME"):       # (run.py: the session named and begun at once, for the watcher)
        session_check()
    for line in sys.stdin:
        serve_line(line)


def serve_line(line):
    try:
        req = json.loads(line)
    except ValueError:
        return
    meth, i = req.get("method"), req.get("id")
    if i is None:
        return                                      # a notification (initialized, cancelled)
    try:
        if meth == "initialize":
            reply(i, {"protocolVersion": req.get("params", {}).get("protocolVersion", "2025-06-18"),
                      "capabilities": {"tools": {}}, "serverInfo": {"name": "fm1", "version": "0.1"}})
        elif meth == "tools/list":
            reply(i, {"tools": TOOLS})
        elif meth == "tools/call":
            p = req.get("params", {})
            reply(i, {"content": call(p.get("name"), p.get("arguments") or {})})
        elif meth == "ping":
            reply(i, {})
        else:
            reply(i, error="unknown method " + str(meth))
    except Exception as e:                          # a tool error goes back as text, the server keeps going
        reply(i, {"content": [{"type": "text", "text": "error: %s" % e}], "isError": True})


if __name__ == "__main__":
    serve()
