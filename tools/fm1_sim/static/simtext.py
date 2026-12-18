# SPDX-License-Identifier: GPL-3.0-only
"""The simulator with its screen as text (fm1_sim_text.c, built by build.sh; fm1_sim.c keeps each text whole): replay a list of actions from power-on and
read what the screen says right after the last one and once its messages have gone, the panel's lights, and the state.
Shared by analyze.py (each page's screen and controls sheet) and walkthrough.py (each step of a reference route)."""
import json, os, re, subprocess, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
SIM = os.path.join(ROOT, "build", "fm1_sim", "static", "fm1_sim_text")
CONV = json.load(open(os.path.join(HERE, "conveyance.json")))
TMP = tempfile.mkdtemp(prefix="fm1-static-")


def run(actions):
    """The screen after `actions` (a list of simulator lines): {now, settled: [(y, x, text)], state, leds}"""
    a = os.path.join(TMP, "a.txt")
    open(a, "w").write("".join(x + "\n" for x in actions))
    env = dict(os.environ, FM1_SIM_TEXT=os.path.join(TMP, "now.txt"), FM1_SIM_TEXT_SETTLED=os.path.join(TMP, "set.txt"))
    for f in ("now.txt", "set.txt"):
        if os.path.exists(os.path.join(TMP, f)):
            os.remove(os.path.join(TMP, f))
    r = subprocess.run([SIM, a, os.path.join(TMP, "s.ppm"), os.path.join(TMP, "s.json"), os.path.join(TMP, "h.txt"), os.path.join(TMP, "set.ppm")],
                       env=env, capture_output=True, text=True)

    def texts(f):
        out = []
        for ln in open(os.path.join(TMP, f)).read().splitlines():
            pos, t = ln.split("\t", 1)
            y, x, w = map(int, pos.split())
            out.append((y, x, t))
        return out
    st = json.load(open(os.path.join(TMP, "s.json")))
    return {"rc": r.returncode, "now": texts("now.txt"), "settled": texts("set.txt"), "state": st, "leds": st.get("leds", {})}


def words(screen):
    """A screen's texts as one string, a ' | ' between them"""
    return " | ".join(t for _, _, t in screen)


def hint_rows(screen):
    """The row ids the screen's hint lines name (controls.ts HINTS and the track line's HINT_ROWS)"""
    ids = []
    for _, _, t in screen:
        for h in CONV["hints"]:
            if t == h["text"]:
                ids += [r for it in h["items"] for r in it["rows"]]
        if t.startswith("TRACK "):
            for h in CONV["hintRows"]:
                if "  " + h["text"] in t:
                    ids.append(h["id"])
    return ids


SHEET_TOP, SHEET_BOT, SHEET_ROW = 42, 200, 19       # help_ui.c HC_TOP, HC_BOT, HC_ROW: 8 rows show
OPEN_SHEET = ["down OCT-", "press OCT+", "up OCT-"]


def sheet(prefix, tab):
    """The controls sheet's lines over the page `prefix` leaves, tab 0 (the state's) or 1 (EVERYWHERE), read by scrolling
    one row a click: each line its texts (gesture parts, then the words)"""
    base = prefix + OPEN_SHEET + (["turn ALGO 1"] if tab else [])

    def lines(scr):
        by = {}
        for y, x, t in scr:
            if SHEET_TOP <= y < SHEET_BOT:
                by.setdefault((y - SHEET_TOP) // SHEET_ROW, []).append((x, t))
        out = [" ".join(t for _, t in sorted(by.get(k, []))) for k in range((SHEET_BOT - SHEET_TOP) // SHEET_ROW)]
        while out and not out[-1]:
            out.pop()
        return out
    first = run(base)
    title = [t for y, x, t in first["settled"] if y < SHEET_TOP - 10]
    out, k = [], 0
    cur = lines(first["settled"])
    while True:
        nxt = lines(run(base + ["turn SELECT %d" % (k + 1)])["settled"]) if k < 40 else cur
        if nxt == cur:                              # (clamped: the last page shows the rest)
            out += cur
            break
        out.append(cur[0] if cur else "")
        cur, k = nxt, k + 1
    return {"title": title, "lines": out, "scroll_max": k}
