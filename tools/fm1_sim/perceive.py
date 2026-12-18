# SPDX-License-Identifier: GPL-3.0-only
"""What a bounded owner perceives of the FM-1 (run.py --bounded; bounded.py drives it). Everything here works from what
the firmware drew and lit, never from the picture: the texts on the screen as screen_text.h keeps them (the link's
SCREEN command), which fm1_sim writes as drawn-N.json with each text's box, its font's height and its ink and paper
(FM1_SIM_DRAWN), and the panel's LED states (STATE.json "leds").

- glance(): after every action, at most K items: the most salient lines and light changes, by features of the draw
  calls (new or changed since the last screen, a message or toast, font size, a highlighted row, ink contrast, the title
  bar) and the LEDs (a light that changed). A card of long text (the quick start, the controls sheet, the GUIDE: more
  than N words) is one item, 'a card ... with L lines of text', never its words.
- look(): the whole screen, as the picture with any long card covered (a person sees there is text, not what it says).
- read(): the long text itself, as text, at a reading speed that takes simulated time.
All are pure functions of the drawn files, so selftest.py proves them without a model."""
import re

# The defaults, and where they come from (README.md "The bounded owner")
K_GLANCE = 4        # items a glance takes in: whole report of a brief display (Sperling 1960) and the ~4 chunks of Cowan 2001
N_WORDS = 12        # a card of more words is not read at a glance: about two hint lines (a hint line is at most ~8 words);
                    # people read a fraction of a page's words (Nielsen 2008) and skip manuals (Carroll & Rosson 1987)
LOOK_MS = 1000      # a look at the screen: a saccade (~230 ms) and a few fixations (~250 ms each; Card, Moran & Newell 1983)
WPM = 238           # silent reading of non-fiction (Brysbaert 2019): read() and the manual take words * 60000 / WPM ms

TOP, BOTTOM = 18, 220           # the top bar (y < 18) and the bottom bar (y >= 220) of the 240 x 240 screen
HIGHLIGHT = 60                  # paper this much lighter or darker than the screen's background: a highlighted row


def lines(drawn):
    """The screen's texts joined into lines (texts whose tops are within 3 px), in reading order: each {y, x, x2, h, s,
    contrast, highlight, boxes}"""
    if not drawn:
        return []
    bg = drawn.get("bg", 0)
    out = []
    for t in sorted(drawn.get("texts", []), key=lambda t: (t["y"], t["x"])):
        if out and abs(t["y"] - out[-1]["y"]) <= 3:
            ln = out[-1]
        else:
            ln = {"y": t["y"], "parts": []}
            out.append(ln)
        ln["parts"].append(t)
    res = []
    for ln in out:
        ps = sorted(ln["parts"], key=lambda t: t["x"])
        s = ""
        for i, t in enumerate(ps):
            gap = t["x"] - (ps[i - 1]["x"] + ps[i - 1]["w"]) if i else 0
            s += ("  " if i and gap > 6 else "") + t["s"]
        s = re.sub(r"\s{3,}", "  ", s).strip()
        if not s:
            continue
        bar = ln["y"] < TOP or ln["y"] >= BOTTOM
        res.append({"y": ln["y"], "x": ps[0]["x"], "x2": max(t["x"] + t["w"] for t in ps), "h": max(t["h"] for t in ps), "s": s,
                    "contrast": max(abs(t["ink"] - t["paper"]) for t in ps),
                    "highlight": not bar and any(abs(t["paper"] - bg) > HIGHLIGHT for t in ps),
                    "boxes": [(t["x"], t["y"], t["w"], t["h"]) for t in ps]})
    return res


def words(s):
    return len(re.findall(r"[A-Za-z0-9][A-Za-z0-9'/.#+-]*", s))


def card(drawn, n_words=N_WORDS):
    """The long card showing, None when none: the quick start, the controls sheet or the GUIDE (the firmware's own state
    says which) whose lines between the bars hold more than n_words words. {kind, title, lines, words, box}"""
    kind = (drawn or {}).get("card")
    if not kind:
        return None
    body = [ln for ln in lines(drawn) if TOP <= ln["y"] < BOTTOM]
    if not body:
        return None
    title = body[0] if body[0]["highlight"] or body[0]["h"] > 14 else None
    rest = body[1:] if title else body
    n = sum(words(ln["s"]) for ln in rest)
    if n <= n_words:
        return None
    xs = [b for ln in rest for b in ln["boxes"]]
    box = (min(b[0] for b in xs), min(b[1] for b in xs), max(b[0] + b[2] for b in xs), max(b[1] + b[3] for b in xs))
    return {"kind": kind, "title": title["s"] if title else "", "lines": [ln["s"] for ln in rest], "words": n, "box": box}


def visible(drawn, n_words=N_WORDS):
    """The lines a look can make out: every line but a long card's (whose box it covers)"""
    c = card(drawn, n_words)
    ls = lines(drawn)
    if not c:
        return [ln["s"] for ln in ls]
    return [ln["s"] for ln in ls if ln["s"] not in c["lines"]] + ["[a card with %d lines of text]" % len(c["lines"])]


LED_WORDS = {"red": "red", "green, breathing": "green and breathing", "lit": "lit", "half lit": "half lit", "breathing": "breathing",
             "glowing dimly": "glowing dimly", "dark": "dark"}


def led_changes(now, before, first=False):
    """The lights that changed, each one item ('PLAY turned green and breathing'; first: the lights as first seen, 'PLAY's
    light is red'); the keys' lights as one item"""
    out, keys_on, keys_off = [], [], []
    for n in sorted(set(now) | set(before or {})):
        a, b = now.get(n, "dark"), (before or {}).get(n, "dark")
        if a == b:
            continue
        if n.startswith("KEY "):
            (keys_on if a != "dark" else keys_off).append(int(n[4:]))
            continue
        out.append({"s": "%s's light %s %s" % (n, "is" if first else "turned", LED_WORDS.get(a, a)), "led": n, "score": 3.0 + (n == "PLAY")})
    if keys_on or keys_off:                     # (the keys' lights are one shape, seen at once: which keys are lit now, as
        lit = sorted(int(n[4:]) for n, s in now.items() if n.startswith("KEY ") and s != "dark")   # a person sees the grid's steps)
        out.append({"s": "the keys' lights %s: now lit %s" % ("are on" if first else "changed", keys_words(lit) or "none"), "led": "KEYS", "score": 3.0})
    return out


WHITE = [1, 3, 5, 7, 8, 10, 12, 13, 15, 17, 19, 20, 22, 24, 25, 27]   # (goals.py's: the keys of white key 1..16, black key 1..11)
BLACK = [2, 4, 6, 9, 11, 14, 16, 18, 21, 23, 26]


def keys_words(keys):
    """Lit keys as a person names them on the keyboard: white keys by place (white 1 is the leftmost: on a drum grid,
    step 1 of the page), black keys likewise"""
    w = [str(WHITE.index(k) + 1) for k in keys if k in WHITE]
    b = [str(BLACK.index(k) + 1) for k in keys if k in BLACK]
    return "; ".join(filter(None, ["white keys " + ", ".join(w) if w else "", "black keys " + ", ".join(b) if b else ""]))


def glance(drawn, before=None, settled=None, leds=None, leds_before=None, k=K_GLANCE, n_words=N_WORDS):
    """At most k items a person takes in at a glance after an action, most salient first: [{s, score, why}]. before: the
    screen the last action left (None: nothing seen yet); settled: the same screen a moment later (a text gone there was a
    toast); leds / leds_before: the LED states now and before"""
    prev = {ln["s"] for ln in lines(before)} if before else set()
    prev_at = {ln["y"]: ln["s"] for ln in lines(before)} if before else {}
    gone = {ln["s"] for ln in lines(drawn)} - {ln["s"] for ln in lines(settled)} if settled else set()
    c = card(drawn, n_words)
    items = []
    if c:
        what = {"quick start": "the quick start", "controls sheet": "the controls sheet", "guide": "the GUIDE"}.get(c["kind"], "a card")
        new = before is None or card(before, n_words) is None or card(before, n_words)["lines"] != c["lines"]
        items.append({"s": "a card (%s)%s with %d lines of text: read to read it" % (what, " titled '%s'" % c["title"] if c["title"] else "", len(c["lines"])),
                      "score": 1.0 + 3.0 * new + 1.0, "why": ["card"] + (["new"] if new else [])})
    was = card(before, n_words) if before else None
    if was and not c:                               # (a card gone: as noticeable as one appearing)
        items.append({"s": "the card (%s) went away" % {"quick start": "the quick start", "controls sheet": "the controls sheet",
                                                         "guide": "the GUIDE"}.get(was["kind"], "of text"), "score": 5.5, "why": ["gone"]})
    msg = (drawn or {}).get("msg") or ""
    for ln in lines(drawn):
        if c and ln["s"] in c["lines"] or (c and ln["s"] == c["title"]):
            continue
        why, score = [], 0.0
        if ln["s"] not in prev:
            why.append("changed" if ln["y"] in prev_at else "new")
            score += 3.0
        if ln["s"] in gone or (msg and msg in ln["s"]):
            why.append("toast")
            score += 2.0
        if ln["h"] >= 18:
            why.append("large")
            score += 1.0
        if ln["highlight"]:
            why.append("highlighted")
            score += 1.5
        if ln["y"] < TOP:
            why.append("title bar")
            score += 1.0
        score += ln["contrast"] / 255.0
        items.append({"s": ln["s"], "score": round(score, 2), "why": why, "y": ln["y"]})
    for x in led_changes(leds or {}, leds_before if leds_before is not None else ({} if before is None else leds or {}), before is None):
        items.append({"s": x["s"], "score": x["score"], "why": ["light"]})
    order = sorted(range(len(items)), key=lambda i: (-items[i]["score"], i))
    return [{k_: v for k_, v in items[i].items() if k_ != "y"} for i in order[:k]]


def reading_ms(text, wpm=WPM):
    return int(words(text) * 60000 / wpm)


def wait_lines(ms):
    """Simulator lines for ms of time passing (a wait line holds at most 60 s)"""
    ms = max(50, int(ms))
    return ["wait 60000"] * (ms // 60000) + (["wait %d" % (ms % 60000)] if ms % 60000 >= 1 else [])


def mask(rgb, box, w=240, scale=1):
    """The picture (bytes of RGB, w px wide, at scale) with box (x0, y0, x1, y1 in screen px) covered in grey, a darker
    edge round it: a person sees a card of text there, not its words"""
    b = bytearray(rgb)
    x0, y0, x1, y1 = (v * scale for v in box)
    x0, y0, x1, y1 = max(0, x0 - 2 * scale), max(0, y0 - 2 * scale), min(w * scale, x1 + 2 * scale), min(w * scale, y1 + 2 * scale)
    for y in range(y0, y1):
        for x in range(x0, x1):
            edge = y - y0 < scale or y1 - y <= scale or x - x0 < scale or x1 - x <= scale
            v = 60 if edge else 110
            i = (y * w * scale + x) * 3
            b[i:i + 3] = bytes((v, v, v))
    return bytes(b)
