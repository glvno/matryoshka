#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""The static conveyance study's page and report, from analysis.json (analyze.py) and walkthrough.json (walkthrough.py):
the findings ranked, each control's numbers, the proposed walk-up / manual-level marking for the owner to correct (radio
buttons; "Copy my answers" gathers the changes and the answers to the questions), the walkthroughs, and the method.
  tools/fm1_sim/static/page.py [PAGE.html]   (default: the main checkout's build/design/triage/2026-12-13-conveyance.html)
Also writes report.md beside it: the same findings and tables as Markdown."""
import html, json, os, statistics, subprocess, sys
from collections import Counter

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
MAIN = "/Users/mg/projects/music/fm1/modular-1"
OUT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(MAIN, "build", "design", "triage", "2026-12-13-conveyance.html")
A = json.load(open(os.path.join(HERE, "analysis.json")))
W = json.load(open(os.path.join(HERE, "walkthrough.json")))
DATE = "2026-12-13"
e = lambda x: html.escape(str(x), quote=True)


def git(*a):
    return subprocess.run(["git", "-C", ROOT] + list(a), capture_output=True, text=True).stdout.strip()


SHA, BRANCH = git("rev-parse", "--short=9", "HEAD"), git("rev-parse", "--abbrev-ref", "HEAD")
ROWS = A["rows"]
PAGES = A["pages"]

# ---- numbers the findings quote
steps = [(g, st) for g, r in W.items() for st in r["steps"] if st["q"]]
qn = {k: Counter(st["q"][k][0] for _, st in steps) for k in "ABCD"}
b_fail = [(g, st) for g, st in steps if st["q"]["B"][0] is False]
c_fail = [(g, st) for g, st in steps if st["q"]["C"][0] is False]
a_fail = [(g, st) for g, st in steps if st["q"]["A"][0] is False]
d_fail = [(g, st) for g, st in steps if st["q"]["D"][0] is False]
d_open = [(g, st) for g, st in steps if st["q"]["D"][0] is None]
held_seq = sorted({rid for c in A["controls"] if c["control"] == "SEQ" for rid in c["modifier_of"]})
seq_held_silent = [st for g, st in steps if st["acts"] and st["acts"][0] == "down SEQ" and st["during"] and st["during"] == st["before"]]
held_rows = [r for r in ROWS.values() if r["gesture"].startswith("a held step") or r["gesture"].startswith("a held row")]
held_named = [r for r in held_rows if r["named"] != "none"]
far = sorted([r for r in ROWS.values() if r["max"] is not None and r["max"] >= 8], key=lambda r: -r["max"])
walk = {k: [r for r in ROWS.values() if r["mark"][0] == k] for k in ("walk-up", "manual")}
walk_far = sorted([r for r in walk["walk-up"] if (r["max"] or 0) >= 2], key=lambda r: -(r["max"] or 0))
ctl = {c["control"]: c for c in A["controls"]}
BUTTONS = {"OCT-", "OCT+", "FX", "SEL", "ENV", "LFO", "EDIT", "GLO", "HOME", "SAVE", "ARP", "SEQ", "PLAY", "REC"}
dev_unnamed = [r for r in ROWS.values() if any(p.startswith("device") for p in r["unnamed_pages"]) and r["mark"][0] == "walk-up"
               and r["gesture"] not in BUTTONS]   # (a printed button pressed alone names itself)
kinds = Counter(r["conveyance"] for r in ROWS.values())
pct = lambda a, b: "%d %%" % round(100 * a / b) if b else "-"


def ctl_list(rs):
    return ", ".join(sorted({r["gesture"] for r in rs}))


FINDINGS = [
    ("SEQ held shows nothing, yet SEQ is the held button of %d rows" % len(held_seq),
     "Holding SEQ alone changes nothing on the screen (%d of the walkthrough's SEQ steps held it a moment and saw the same screen), "
     "while SEQ + something is mute, solo, fill, undo, copy, clear, the stored patterns, double, halve, shift, play once and the live "
     "erases. %d of the walkthrough's %d steps failed B (the action is not visible), and every one is a combination: %s. A held "
     "button is the one moment the owner is asking “what does this do with…?”: a SEQ-held overlay (or hint line) would name "
     "%d rules exactly when they are needed, which is the just-in-time presentation the evidence favours." % (
         len(seq_held_silent), len(b_fail), len(steps), e(ctl_list([ROWS[st["ctl"]] for _, st in b_fail if st["ctl"] in ROWS])), len(held_seq))),
    ("The SEQ page never names K1 to K4 or PRESET",
     "On the drum grid and the piano roll, K1..K4 are length, rate, swing and gate and PRESET switches the pattern, but the hint line "
     "names neither (the top bar shows P01, the info line shows the length and rate as values). %d walkthrough steps failed C "
     "(no line ties the control to the effect); %d of them are K1..K4 or PRESET on the SEQ page (swing, length, rate, pattern switch). "
     "On the sheet the drum tab lists them at rows %s of %d (len rate swing gate) and %s (pattern), %s actions away." % (
         len(c_fail), sum(1 for _, st in c_fail if st["ctl"] in ("track-knobs", "pattern")),
         PAGES["drum"]["sheet_state"].index("track-knobs") + 1, len(PAGES["drum"]["sheet_state"]), PAGES["drum"]["sheet_state"].index("pattern") + 1,
         ROWS["track-knobs"]["max"])),
    ("A held step or row has %d meanings; the held hint names %d" % (len(held_rows), len(held_named)),
     "Holding a step shows HELD: K2 vel  SELECT chance  ALGO lock. Ratchet (PRESET), trig condition (K4), micro timing (OCT), "
     "the P-lock rows (K1..K4) and a held row's offset are on the sheet only, at the bottom of a 29-row drum tab: %s actions away "
     "(the farthest rows on the FM-1). The house goal's “stutter” (a ratchet) fails B and C in the walkthrough." % (
         ", ".join("%s %d" % (r["does"], r["max"]) for r in held_rows if r["max"] is not None and r["named"] == "none"))),
    ("%d meanings on %d physical controls; %s carry the most unnamed ones" % (A["rules_total"], len(A["controls"]), ", ".join(c["control"] for c in A["controls"][:3])),
     "Counting each control's distinct meanings across the states, held buttons and conditions (Grossman et al.'s rule count; FX, LFO, EDIT "
     "and ARP's patch jobs left out): " + "; ".join("%s %d (%g unnamed)" % (c["control"], c["n"], c["unnamed"]) for c in A["controls"][:6])
     + ". PRESET's %d: %s. Named on every page where it applies: %s; on some: %s; on none: %s." % (
         ctl["PRESET"]["n"], e(", ".join("%s (%s)" % (m["does"], m["gesture"]) for m in ctl["PRESET"]["meanings"])),
         e(", ".join(m["does"] for m in ctl["PRESET"]["meanings"] if m["named"] == "all")) or "none",
         e(", ".join("%s (only %s)" % (m["does"], ", ".join(sorted(set(m["named_on"])))) for m in ctl["PRESET"]["meanings"] if m["named"] == "some")) or "none",
         e(", ".join(m["does"] for m in ctl["PRESET"]["meanings"] if m["named"] == "none")) or "none")),
    ("Device pages and the settings menu have no hint line",
     "After the quick start goes, nothing on a device page names PRESET (the device's presets), HOME + PRESET (patches) or PLAY + PRESET "
     "(tempo): the quick start showed them once, up front, at power-on. Walk-up rows unnamed on a device page: %s. The tempo has a "
     "message (PLAY held a moment: TEMPO 120: TURN PRESET), so it is found by holding PLAY; patches and presets have none." % e(ctl_list(dev_unnamed))),
    ("Performance and repair live on the EVERYWHERE tab's last rows",
     "Mute, solo, play once, fill, the latched fill and undo are EVERYWHERE rows 14 to 20: from a device page %s actions "
     "(OCT- + OCT+, ALGO to EVERYWHERE, then SELECT a row a click). Undo is named by a message only after it has been used "
     "(UNDONE: SEQ+GLO REDOES)." % ", ".join("%s %s" % (ROWS[i]["does"], ROWS[i]["max"]) for i in ("mute", "solo", "play-once", "fill", "undo"))),
    ("Feedback is mostly good",
     "%d of %d readable walkthrough steps passed D: after the action a line names the result (DOUBLED: 64 STEPS, P01 COPIED TO P02, "
     "RATCHET X3, CL HAT MUTED, KEPT AS…) or a light changes (the step's key, PLAY green). %d steps' feedback is drawn, not written "
     "(the song cursor, notes landing on the grid), which this study cannot read. Fails: %s." % (
         qn["D"][True], qn["D"][True] + qn["D"][False], len(d_open), e("; ".join("%s: %s" % (g, st["what"]) for g, st in d_fail)) or "none")),
    ("%d steps the owner would not think of (A)" % len(a_fail),
     "Some reference routes need an idea the goal's words do not suggest: %s. These are the analyst's judgment, not computed; "
     "the owner should check them." % e("; ".join("%s: %s" % (g, st["q"]["A"][1]) for g, st in a_fail))),
]


def qmark(v):
    return '<span class="ok">✓</span>' if v is True else '<span class="no">✗</span>' if v is False else '<span class="m">?</span>'


def mark_radio(rid, cur):
    return "".join('<label class="mk"><input type="radio" name="m:%s" value="%s"%s data-was="%s">%s</label>' % (
        e(rid), k, " checked" if k == cur else "", e(cur), k)
        for k in ("walk-up", "manual"))


def dist(r):
    if r["min"] is None:
        return '<span class="m">%s</span>' % ("off the sheet (D-916)" if not r["listed"] else "nowhere")
    return "%s / %s / %s" % (r["min"], ("%g" % r["median"]), r["max"])


QUESTIONS = [
    ("Show the SEQ-held combinations on the screen while SEQ is held alone (an overlay or the hint line), as PLAY held already shows the tempo?",
     "Yes: one change names %d rules at the moment the owner holds the button, and it fixes most of the walkthrough's B failures." % len(held_seq)),
    ("Name K1..K4 and PRESET on the SEQ page (for example an info line K1 LEN  K2 RATE  K3 SWING  K4 GATE, and PRESET pat on the hint line)?",
     "Yes: swing, length and pattern switching are first-session wishes, and the walkthrough's C failures cluster there."),
    ("Make the held-step hint name every held meaning (a second line, or the hint cycling: PRESET ratch  K4 cond  OCT micro)?",
     "Yes: these are the farthest rows on the FM-1 (the bottom of a 29-row tab)."),
    ("Give device pages a hint line (PRESET presets  HOME+PRESET patches  PLAY+PRESET tempo)?",
     "Yes, if it fits under the four rows; else a message the first time PRESET is turned there."),
    ("Correct any proposed walk-up / manual marking below (the 17 you decided on 2026-12-13 are marked so), then reorder the sheet's tabs to put walk-up rows first?",
     "Yes: the drum tab lists len-rate-swing-gate at row 20 of 29 and copy, clear near the middle today."),
    ("Review the six A failures (steps the owner would not think of): are they the FM-1's gaps or the goals' wording?",
     "Review: three point at missing features (a fill without conditions, quantize after recording, swing on eighth notes)."),
    ("Use this static study as the baseline for every change to controls.ts (rerun build.sh, compare the numbers)?",
     "Yes: it takes seconds, needs no owner runs, and changes only when the table or the screens do."),
]


def page():
    H = []
    a = H.append
    a("""<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>How the FM-1 conveys its controls, %s</title>
<style>
body{font:16px/1.45 -apple-system,system-ui,sans-serif;margin:0;padding:12px 14px 90px;background:#f6f4ef;color:#1e1e1e;max-width:760px}
.banner{font-size:12px;background:#222;color:#ddd;padding:8px 10px;border-radius:6px;margin-bottom:14px}
h1{font-size:22px;margin:6px 0 4px}h2{font-size:17px;margin:22px 0 6px}h3{font-size:15px;margin:14px 0 4px}
table{border-collapse:collapse;width:100%%;background:#fff;font-size:13px}td,th{padding:4px 5px;border-bottom:1px solid #e3e0d8;text-align:left;vertical-align:top}th{font-size:11px;color:#666}
.ok{color:#2d6a4f;font-weight:600}.no{color:#9b2c2c;font-weight:600}.m{font-size:12px;color:#666}
div.g{background:#fff;border:1px solid #ccc;border-radius:8px;margin:10px 0;padding:8px 10px}
.rec{display:block;font-size:13px;color:#2d6a4f}ol li{margin:10px 0}ul li{margin:5px 0;font-size:14px}a{color:#1d5e8c}
textarea{width:100%%;min-height:70px;font:inherit;box-sizing:border-box}
button{position:fixed;bottom:12px;left:14px;right:14px;max-width:732px;padding:14px;font-size:17px;border:0;border-radius:10px;background:#2d6a4f;color:#fff}
.note{background:#fff8e1;border:1px solid #e8d48a;border-radius:8px;padding:8px 10px;font-size:14px}
.f{background:#fff;border-left:4px solid #9b2c2c;padding:6px 10px;margin:8px 0;font-size:14px}.f b{display:block;font-size:15px;margin-bottom:2px}
label.mk{font-size:12px;white-space:nowrap;margin-right:4px}code{font-size:12px;background:#eee;padding:0 3px;border-radius:3px}
.scroll{overflow-x:auto}details{margin:4px 0}summary{cursor:pointer;font-size:14px}.k{font-weight:600}
</style></head><body>
""" % DATE)
    a('<div class="banner">Generated ad hoc on %s from glvno/matryoshka, branch %s at commit %s (PR #1917). Not maintained; stale after 24 hours. '
      'Computed by tools/fm1_sim/static/ (analyze.py, walkthrough.py, page.py) from web/src/controls.ts, web/src/fm1-guide.ts, firmware/src/messages.h '
      'and the simulator\'s screens (firmware/test/fm1_sim.c with its screen as text); no owner runs.</div>' % (DATE, e(BRANCH), e(SHA)))
    a("<h1>How the FM-1 conveys its controls</h1>")
    a("<p>A static study: what the screen, the lights, the controls sheet, the quick start and the GUIDE tell a new owner, control by control, "
      "with no model in the loop (models read and remember everything, which flatters discoverability). <b>%d rows</b> of the controls table, "
      "<b>%d meanings</b> on %d physical controls, %d pages drawn by the simulator, and a cognitive walkthrough of %d goals' shortest routes "
      "(%d steps, every route replayed to its goal).</p>" % (len(ROWS), A["rules_total"], len(A["controls"]), len(PAGES), sum(1 for r in W.values() if r["steps"]), len(steps)))
    a('<table><tr><th>walkthrough question</th><th>passed</th><th>failed</th><th>not readable</th></tr>')
    for k, what in (("A", "A: would try for this effect (analyst)"), ("B", "B: notices the action is there"), ("C", "C: knows it is the right one"), ("D", "D: understands the feedback")):
        a("<tr><td>%s</td><td>%d</td><td>%d</td><td>%d</td></tr>" % (what, qn[k][True], qn[k][False], qn[k][None]))
    a("</table>")

    a("<h2>Findings, most important first</h2>")
    for i, (t, body) in enumerate(FINDINGS, 1):
        a('<div class="f"><b>%d. %s</b>%s</div>' % (i, e(t), body))

    a('<form id="f">')
    a("<h2>Questions</h2><ol>")
    for i, (q, rec) in enumerate(QUESTIONS, 1):
        a('<li>%s <span class="rec">➡️ %s</span>%s</li>' % (e(q), e(rec), " ".join(
            '<label><input type="radio" name="q%d" value="%s"%s> %s</label>' % (i, v, " checked" if v == "yes" else "", v) for v in ("yes", "no", "later"))))
    a("</ol>")

    a("<h2>Walk-up or manual-level: the proposed marking</h2>")
    a('<p class="note"><b>The rule.</b> %s Each row has a one-line reason and who decided it (marking.json). Change any marking with its buttons; “Copy my answers” lists only the changes.</p>' % e(A["rule"]))
    a("<p>%d walk-up, %d manual-level; %d decided by the owner on 2026-12-13, the rest proposed.</p>" % (
        len(walk["walk-up"]), len(walk["manual"]), sum(1 for r in ROWS.values() if r["mark"][2].startswith("owner"))))
    for k in ("walk-up", "manual"):
        a("<h3>%s (%d)</h3><div class=\"scroll\"><table><tr><th>control</th><th>marking</th><th>why</th></tr>" % ({"walk-up": "Walk-up", "manual": "Manual-level"}[k], len(walk[k])))
        for r in sorted(walk[k], key=lambda r: (not r["mark"][2].startswith("owner"), r["gesture"])):
            a('<tr><td><span class="k">%s</span><br><span class="m">%s</span></td><td>%s</td><td class="m">%s<br><i>%s</i></td></tr>' % (
                e(r["gesture"]), e(r["does"]), mark_radio(r["id"], k), e(r["mark"][1]), e(r["mark"][2])))
        a("</table></div>")

    a("<h2>Meanings per physical control</h2>")
    a("<p>Every meaning a button, knob or key has across the states, held buttons and conditions, and whether the screen names it where it applies: "
      "<b>all</b> (on every page it applies: the hint line, the quick start, or the page naming what it moves), <b>some</b>, or <b>none</b>. "
      "Ranked by meanings × unnamed (some counts a half).</p>")
    a('<div class="scroll"><table><tr><th>control</th><th>meanings</th><th>unnamed</th><th>score</th><th>held for</th></tr>')
    for c in A["controls"]:
        ms = "".join("<li>%s: %s <span class=\"%s\">%s</span> <span class=\"m\">(%s%s)</span></li>" % (
            e(m["gesture"]), e(m["does"]), "ok" if m["named"] == "all" else "no" if m["named"] == "none" else "m", m["named"],
            e(", ".join(m["states"])), e("; when " + ", ".join(m["when"])) if m["when"] else "") for m in c["meanings"])
        a("<tr><td><details><summary><span class=\"k\">%s</span></summary><ul>%s</ul></details></td><td>%d</td><td>%g</td><td>%g</td><td>%d</td></tr>" % (
            e(c["control"]), ms, c["n"], c["unnamed"], c["score"], len(c["modifier_of"])))
    a("</table></div><p class=\"m\">“Held for”: the rows where this button is held (or pressed first) while another control acts.</p>")

    a("<h2>Each row's numbers</h2>")
    a("<p><b>Distance</b>: the fewest owner actions from a page where the row applies to a screen that explains it, min / median / max over those pages: "
      "0 when the page's hint line (or, at power-on, the quick start) names it; else the controls sheet: OCT- + OCT+ (1), ALGO to the EVERYWHERE tab (1), "
      "and a SELECT click a row past the eighth, at the row's real place on that page's sheet as the simulator draws it. <b>GUIDE</b>: actions to the GUIDE "
      "heading that explains the idea (GLO, SELECT, ALGO, then K1 a line); it never names a control. <b>Conveyance</b>: how it is presented (below).</p>")
    a('<div class="scroll"><table><tr><th>row</th><th>mark</th><th>distance</th><th>worst pages</th><th>conveyance</th><th>GUIDE</th></tr>')
    for r in sorted(ROWS.values(), key=lambda r: (["walk-up", "manual"].index(r["mark"][0]), -(r["max"] if r["max"] is not None else 99), r["id"])):
        a('<tr><td><span class="k">%s</span><br><span class="m">%s · %s</span></td><td class="m">%s</td><td>%s</td><td class="m">%s</td><td class="m">%s<br>%s</td><td class="m">%s</td></tr>' % (
            e(r["gesture"]), e(r["does"]), e(r["id"]), e(r["mark"][0]), dist(r), e(", ".join(r["worst"][:4]) + (" …" if len(r["worst"]) > 4 else "")),
            e(r["conveyance"]), e("; ".join(r["places"])), e("%s %s" % (r["guide"], r["guide_min"])) if r["guide"] else "-"))
    a("</table></div>")
    a("<h3>Pages where rows are 3 actions or more away</h3><ul>")
    for p, ids in sorted(A["far_by_page"].items(), key=lambda kv: -len(kv[1])):
        a("<li><b>%s</b> (%s): %d rows</li>" % (e(p), e(PAGES[p]["what"]), len(ids)))
    a("</ul>")

    a("<h2>Conveyance quality</h2>")
    a("<p>How each row's explanation reaches the owner, best first. <b>A heuristic</b> ordered by the evidence, not a measurement: people start doing "
      "and skip manuals (Carroll &amp; Rosson 1987, the paradox of the active user), read a fifth to a quarter of a page's text (Nielsen 2008, an estimate "
      "from timings), miss banner-like elements (Benway &amp; Lane 1998), and keep more of a fact that is restated (Leong, Tomlin &amp; Linzen: +10.6 points). "
      "So: named where it is used, and again elsewhere &gt; named where it is used &gt; a message at the moment &gt; the quick start once &gt; the sheet only.</p><table>")
    for k in ("just in time, repeated", "just in time", "transient (a message)", "up front once (the quick start)", "persistent (the sheet only)", "nowhere on the FM-1"):
        rs = [r for r in ROWS.values() if r["conveyance"] == k]
        wu = [r for r in rs if r["mark"][0] == "walk-up"]
        a("<tr><td>%s</td><td>%d rows</td><td class=\"m\">walk-up: %s</td></tr>" % (e(k), len(rs), e(", ".join(r["gesture"] + " (" + r["does"] + ")" for r in wu)) or "-"))
    a("</table>")

    a("<h2>Cognitive walkthroughs</h2>")
    a("<p>Each goal's shortest reference route, replayed through the simulator to its goal (grade.py). Per step: <b>A</b> would they try for this effect (the "
      "analyst's judgment from the goal's words), <b>B</b> would they notice the action is available, <b>C</b> would they know it is the right one, <b>D</b> "
      "would they understand the feedback: B, C and D computed from the screen's text and the lights at that moment (Wharton, Rieman, Lewis &amp; Polson 1994: "
      "judge the intended route, not the stumbling). ? = feedback drawn rather than written, which the text cannot show.</p>")
    for g, r in W.items():
        if not r["steps"]:
            a('<div class="g"><b>%s</b> <span class="m">%s</span><br><span class="m">Not walked: %s</span></div>' % (e(g), e(r["text"]), e(r.get("unreachable", ""))))
            continue
        fails = sum(1 for st in r["steps"] if st["q"] and any(v[0] is False for v in st["q"].values()))
        n = sum(1 for st in r["steps"] if st["q"])
        a('<div class="g"><details><summary><b>%s</b> · %s · %d steps, %d with a failed question · %s</summary><p class="m">%s (start: %s; %d actions)</p>' % (
            e(g), e(r["title"]), n, fails, '<span class="ok">reached</span>' if r["reached"] else '<span class="no">missed</span>', e(r["text"]), e(r["start"]), r["actions"]))
        a("<table><tr><th>step</th><th>A</th><th>B</th><th>C</th><th>D</th></tr>")
        for st in r["steps"]:
            if not st["q"]:
                a('<tr><td colspan="5" class="m">%s</td></tr>' % e(st["what"]))
                continue
            q = st["q"]
            why = "; ".join("%s: %s" % (k, v[1]) for k, v in q.items() if v[0] is not True)
            a("<tr><td>%s<br><span class=\"m\">%s</span>%s</td>%s</tr>" % (e(st["what"]), e(st["gesture"]), ('<br><span class="m">%s</span>' % e(why)) if why else "",
                                                                         "".join("<td>%s</td>" % qmark(q[k][0]) for k in "ABCD")))
        a("</table></details></div>")

    a("<h2>Method, and what it cannot tell you</h2><ul>")
    a("<li>The pages: %s.</li>" % e("; ".join("%s (%s)" % (k, p["what"]) for k, p in PAGES.items())))
    a("<li>The sheet's rows are read from the simulator's own sheet on each page, scrolled a row a click (help_ui.c: 8 rows show, SELECT a row a click, ALGO the tab), "
      "matched to controls.ts rows; a conditional row counts where it shows. Patch buttons (FX, LFO, EDIT, ARP's jobs in the patch) are left out.</li>")
    a("<li>“Named on the page” claims are checked against each page's text every run; messages are checked against messages.h.</li>")
    a("<li>A is the analyst's judgment. B, C and D read text and lights, not pixels: a highlight or notes drawn on the grid are not seen (the ? marks).</li>")
    a("<li>This is bracketing, not prediction: it says where the FM-1 leaves a person to remember or search, not which items people will actually miss "
      "(Leong, Tomlin &amp; Linzen: bounded simulators match people's overall accuracy, not which items are hard). The learnability kinds it touches "
      "(Grossman, Fitzmaurice &amp; Attar 2009): awareness (B), locating (distance), understanding (C, D).</li>")
    a("<li>Rerun: <code>tools/fm1_sim/static/build.sh</code> (seconds; deterministic); <code>walkthrough.py --selftest</code> proves every route reaches its goal.</li></ul>")

    a('<h2>Notes</h2><textarea name="notes" placeholder="Anything to change or add…"></textarea></form>')
    a('<button id="copy" type="button">Copy my answers</button>')
    a("""<script>
document.getElementById('copy').onclick=async()=>{const f=document.getElementById('f');const L=['FM-1 conveyance study %s:'];
for(let i=1;i<=%d;i++){const c=f.querySelector('input[name=q'+i+']:checked');L.push('Q'+i+': '+(c?c.value:'?'))}
const ch=[...f.querySelectorAll('input[type=radio][name^="m:"]:checked')].filter(x=>x.value!==x.dataset.was).map(x=>x.name.slice(2)+': '+x.dataset.was+' -> '+x.value);
L.push(ch.length?'marking changes: '+ch.join('; '):'marking: no changes');
const n=f.querySelector('textarea').value.trim();if(n)L.push('notes: '+n);
const t=L.join('\\n');try{await navigator.clipboard.writeText(t);document.getElementById('copy').textContent='Copied ✓'}catch(e){prompt('Copy this:',t)}};
</script></body></html>
""" % (DATE, len(QUESTIONS)))
    return "\n".join(H)


def report():
    L = ["# How the FM-1 conveys its controls (static study)", "",
         "Generated by tools/fm1_sim/static/page.py from analysis.json and walkthrough.json (branch %s, %s). Rerun with build.sh." % (BRANCH, SHA), "",
         "## Findings", ""]
    for i, (t, body) in enumerate(FINDINGS, 1):
        L.append("%d. **%s** %s" % (i, t, html.unescape(body)))
    L += ["", "## Meanings per physical control", "", "| control | meanings | unnamed | score |", "|---|---|---|---|"]
    L += ["| %s | %d | %g | %g |" % (c["control"], c["n"], c["unnamed"], c["score"]) for c in A["controls"]]
    L += ["", "## Rows", "", "| row | gesture | mark | distance min/median/max | worst pages | conveyance |", "|---|---|---|---|---|---|"]
    for r in sorted(ROWS.values(), key=lambda r: r["id"]):
        d = "%s / %g / %s" % (r["min"], r["median"], r["max"]) if r["min"] is not None else ("off the sheet (D-916)" if not r["listed"] else "nowhere")
        L.append("| %s | %s: %s | %s | %s | %s | %s |" % (r["id"], r["gesture"], r["does"], r["mark"][0], d, ", ".join(r["worst"][:3]), r["conveyance"]))
    L += ["", "## Walkthroughs", "", "| goal | steps | A fail | B fail | C fail | D fail | D unreadable |", "|---|---|---|---|---|---|---|"]
    for g, r in W.items():
        qs = [st["q"] for st in r["steps"] if st["q"]]
        L.append("| %s | %d | %s |" % (g, len(qs), " | ".join(str(sum(1 for q in qs if q[k][0] is v)) for k, v in (("A", False), ("B", False), ("C", False), ("D", False), ("D", None)))))
    open(os.path.join(HERE, "report.md"), "w").write("\n".join(L) + "\n")


if __name__ == "__main__":
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    open(OUT, "w").write(page())
    report()
    print(OUT)
