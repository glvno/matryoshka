#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""The SONG A/B experiment's results page (song_series.py's sessions): the design, A beside B per task, what owners expected
of PLAY + a black key on SONG, how they switched songs, how they read SONG's rows, and each session's log.

  song_report.py OUT_DIR --a RUN_DIR... --b RUN_DIR... [--prose analysis.json]

The prose (headline, recommendation, confidence, the analogy model's comparison) is written by hand into analysis.json
after reading the results; the tables are computed here."""
import argparse, collections, html, json, os, statistics, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import series as SR  # noqa: E402

TASK_WORDS = collections.OrderedDict([
    ("steps-switch", "1 STEPS warm-up: switch to pattern 2 while playing"), ("song-build", "2 Build song 1: P01, P01, P02"),
    ("song-play", "3 Play song 1 from its start"), ("song-loop", "4 While it plays, loop P02 only"),
    ("song-back", "5 Back to song 1 from its start"), ("song-switch", "6 While song 1 plays, switch to song 2"),
    ("song-read", "7 Read song 3's patterns")])
VAR_WORDS = {"A": "A: PLAY + black = song n (today)", "B": "B: PLAY + black = row n's pattern"}
LABELS = SR.LABELS
SR.ORDER_WORDS.update({"song-A": VAR_WORDS["A"], "song-B": VAR_WORDS["B"]})
e = lambda x: html.escape(str(x))
short = lambda run: run.rsplit("song-", 1)[-1].replace("-", "")   # (20261220-185901-song-A-10: A10)


def med(xs):
    xs = [x for x in xs if x is not None]
    return statistics.median(xs) if xs else None


def jtask(r, tk):
    return [t for t in (r.get("judge") or {}).get("tasks", []) if t.get("segment", "").endswith(tk)]


def per_task(runs, tk):
    gs = [g for r in runs for g in r["grades"] if g["task"] == tk]
    jt = [t for r in runs for t in jtask(r, tk)]
    lab = collections.Counter(f.get("label") for t in jt for f in t.get("failed", []))
    return {"done": sum(g["done"] for g in gs), "n": len(gs), "atd": med([g["actions_to_done"] for g in gs]),
            "acts": sum(g["actions"] for g in gs), "first": sum(bool(t.get("first_attempt_right")) for t in jt), "fa_n": len(jt),
            "lab": lab, "fails": sum(lab.values()), "sheet": sum(g["sheet_opens"] for g in gs), "peeks": sum(g["layer_peeks"] for g in gs),
            "false": sum(g["false_success"] for g in gs)}


def cmp_table(A, B, tasks):
    head = ("<tr><th>Task</th><th>Variant</th><th>Done</th><th>Median actions to done</th><th>First attempt right</th><th>Failed attempts</th>"
            + "".join("<th>%s</th>" % w for _, w in LABELS) + "<th>Sheet opens</th><th>Layer peeks</th><th>Said done, wasn't</th></tr>")
    rows = []
    for tk in tasks:
        for v, runs in (("A", A), ("B", B)):
            x = per_task(runs, tk)
            cls = "good" if x["n"] and x["done"] == x["n"] else "bad" if x["n"] and not x["done"] else ""
            rows.append("<tr%s><td>%s</td><td>%s</td><td class='%s'>%d / %d</td><td>%s</td><td>%d / %d</td><td>%d</td>%s<td>%d</td><td>%d</td><td>%d</td></tr>" % (
                " class='a'" if v == "A" else "", e(TASK_WORDS[tk]) if v == "A" else "", v, cls, x["done"], x["n"],
                "—" if x["atd"] is None else "%g" % x["atd"], x["first"], x["fa_n"], x["fails"],
                "".join("<td>%s</td>" % (x["lab"].get(k) or "") for k, _ in LABELS), x["sheet"], x["peeks"], x["false"]))
    return "<table>%s%s</table>" % (head, "".join(rows))


def totals(runs, song_only=True):
    tks = [t for t in TASK_WORDS if t.startswith("song") or not song_only]
    xs = [per_task(runs, t) for t in tks]
    return {"done": sum(x["done"] for x in xs), "n": sum(x["n"] for x in xs), "first": sum(x["first"] for x in xs),
            "fa_n": sum(x["fa_n"] for x in xs), "fails": sum(x["fails"] for x in xs),
            "transfer": sum(x["lab"].get("transfer_error", 0) for x in xs), "acts": sum(x["acts"] for x in xs),
            "sheet": sum(x["sheet"] for x in xs), "peeks": sum(x["peeks"] for x in xs), "false": sum(x["false"] for x in xs)}


def play_black(runs):
    return [dict(p, run=os.path.basename(r["dir"])) for r in runs for p in (r.get("judge") or {}).get("play_black_on_song", []) or []]


def switches(runs):
    return [dict(p, run=os.path.basename(r["dir"])) for r in runs for p in (r.get("judge") or {}).get("song_switch_attempts", []) or []]


def readings(runs):
    return [(os.path.basename(r["dir"]), (r.get("judge") or {}).get("row_reading") or {}, (r.get("judge") or {}).get("read_answer") or {},
             next((g for g in r["grades"] if g["task"] == "song-read"), {})) for r in runs]


def counter_table(title, keys, A, B):
    ca, cb = collections.Counter(A), collections.Counter(B)
    ks = [k for k in keys if ca.get(k) or cb.get(k)] + sorted(k for k in set(ca) | set(cb) if k not in keys)
    return ("<table><tr><th>%s</th><th>A</th><th>B</th></tr>%s<tr><td><b>total</b></td><td><b>%d</b></td><td><b>%d</b></td></tr></table>"
            % (e(title), "".join("<tr><td>%s</td><td>%d</td><td>%d</td></tr>" % (e(k), ca.get(k, 0), cb.get(k, 0)) for k in ks),
               sum(ca.values()), sum(cb.values())))


def runs_by_session(runs, items, field):
    """how many sessions had at least one item with each value of field"""
    c = collections.Counter()
    for r in runs:
        name = os.path.basename(r["dir"])
        for v in {i.get(field) for i in items if i["run"] == name}:
            c[v] += 1
    return c


def report(out, A, B, prose):
    os.makedirs(out, exist_ok=True)
    links = {r["dir"]: SR.session_page(r, out) for r in A + B}
    P = lambda k: "".join("<p>%s</p>" % p for p in prose.get(k, []))
    L = lambda k: "<ul>%s</ul>" % "".join("<li>%s</li>" % p for p in prose.get(k, [])) if prose.get(k) else ""
    spend = sum((r.get("owner_cost_usd") or 0) + (r.get("judge_cost_usd") or 0) for r in A + B)
    owner = sum(r.get("owner_cost_usd") or 0 for r in A + B)
    b = ["<h1>SONG's controls: an A/B test with simulated owners</h1>",
         "<p class='muted'>Generated %s from glvno/matryoshka: A = <code>origin/controls-redesign</code> %s (simulator <code>sim/song-exp</code>), "
         "B = <code>exp/song-play-black</code> %s (simulator <code>sim/song-exp-b</code>). %d sessions, USD %.2f spent (owners %.2f, judge %.2f).</p>"
         % (e(prose.get("date", "")), e(prose.get("commit_a", "")), e(prose.get("commit_b", "")), len(A + B), spend, owner, spend - owner)]
    b += ["<div class='box'>", "<h2 style='margin-top:0;border:0'>The answer</h2>", P("headline"), "<h3>Recommendation</h3>", P("recommendation"),
          "<h3>How sure</h3>", P("confidence"), "</div>"]
    b.append("<h2>The question</h2>%s" % P("question"))
    b.append("<h2>How it was run</h2>%s" % P("design"))
    b.append("<table><tr><th>#</th><th>Task (as the owner was told it, shortened)</th><th>A's way</th><th>B's way</th></tr>%s</table>"
             % "".join("<tr><td>%s</td><td>%s</td><td>%s</td><td>%s</td></tr>" % tuple(e(x) for x in row) for row in prose.get("task_table", [])))
    ta, tb = totals(A), totals(B)
    b.append("<h2>A beside B</h2>")
    b.append("<h3>The six SONG tasks together</h3><table><tr><th></th><th>Done</th><th>First attempt right</th><th>Failed attempts</th>"
             "<th>Transfer errors</th><th>Actions</th><th>Sheet opens</th><th>Layer peeks</th><th>Said done, wasn't</th></tr>%s</table>" % "".join(
                 "<tr><td>%s</td><td>%d / %d</td><td>%d / %d</td><td>%d</td><td>%d</td><td>%d</td><td>%d</td><td>%d</td><td>%d</td></tr>" % (
                     e(VAR_WORDS[v]), t["done"], t["n"], t["first"], t["fa_n"], t["fails"], t["transfer"], t["acts"], t["sheet"], t["peeks"], t["false"])
                 for v, t in (("A", ta), ("B", tb))))
    b.append(P("totals_note"))
    b.append("<h3>Each task</h3>" + cmp_table(A, B, TASK_WORDS))
    b.append(P("tasks_note"))
    pa, pb = play_black(A), play_black(B)
    b.append("<h2>PLAY + a black key on SONG: what owners expected</h2>")
    b.append(counter_table("Owner expected (each use)", ["song", "pattern", "entry", "unclear"], [p.get("expected") for p in pa], [p.get("expected") for p in pb]))
    sa, sb = runs_by_session(A, pa, "expected"), runs_by_session(B, pb, "expected")
    b.append("<p>Sessions with at least one use expecting a song: A %d of %d, B %d of %d. Expecting a pattern: A %d, B %d. "
             "Uses that did what the task needed: A %d of %d, B %d of %d.</p>" % (
                 sa.get("song", 0), len(A), sb.get("song", 0), len(B), sa.get("pattern", 0), sb.get("pattern", 0),
                 sum(bool(p.get("worked_for_task")) for p in pa), len(pa), sum(bool(p.get("worked_for_task")) for p in pb), len(pb)))
    b.append(P("expect_note"))
    b.append("<details><summary>Every use, with the owner's words</summary><table><tr><th>Variant</th><th>Session</th><th>Task</th><th>Key</th><th>Expected</th><th>Owner's words</th><th>What happened</th><th>Did the job</th></tr>%s</table></details>" % "".join(
        "<tr><td>%s</td><td>%s</td><td>%s</td><td>%s</td><td>%s</td><td>%s</td><td>%s</td><td>%s</td></tr>" % (
            v, e(short(p["run"])), e(p.get("segment", "")), e(p.get("key", "")), e(p.get("expected", "")), e(p.get("quote", "")), e(p.get("happened", "")),
            "yes" if p.get("worked_for_task") else "no") for v, ps in (("A", pa), ("B", pb)) for p in ps))
    wa, wb = switches(A), switches(B)
    b.append("<h2>How owners tried to switch songs</h2>")
    six = lambda ws: [w.get("method") for w in ws if "switch" in w.get("segment", "")]
    b.append(counter_table("Method, task 6 (each attempt)", ["play_black", "preset", "play_white", "select", "algo", "steps", "stop_start", "other"],
                           six(wa), six(wb)))
    first = lambda runs, ws: collections.Counter(next((w.get("method") for w in ws if w["run"] == os.path.basename(r["dir"]) and "switch" in w.get("segment", "")), "none")
                                                 for r in runs)
    fa, fb = first(A, wa), first(B, wb)
    ok6 = lambda ws: [bool(w.get("worked")) for w in ws if "switch" in w.get("segment", "")]
    b.append("<p>First method tried in task 6: A %s; B %s. Task 6 attempts that worked: A %d of %d, B %d of %d. The judge also listed "
             "attempts in tasks 3, 5 and 7 that tried to change what plays (mostly PLAY alone, stopping and starting); they are in the "
             "full list below.</p>" % (
        ", ".join("%s %d" % kv for kv in fa.most_common()), ", ".join("%s %d" % kv for kv in fb.most_common()),
        sum(ok6(wa)), len(ok6(wa)), sum(ok6(wb)), len(ok6(wb))))
    b.append(P("switch_note"))
    b.append("<details><summary>Every attempt</summary><table><tr><th>Variant</th><th>Session</th><th>Task</th><th>Method</th><th>Worked</th><th>Owner's words</th></tr>%s</table></details>" % "".join(
        "<tr><td>%s</td><td>%s</td><td>%s</td><td>%s</td><td>%s</td><td>%s</td></tr>" % (
            v, e(short(w["run"])), e(w.get("segment", "")), e(w.get("method", "")), "yes" if w.get("worked") else "no", e(w.get("quote", "")))
        for v, ws in (("A", wa), ("B", wb)) for w in ws))
    ra, rb = readings(A), readings(B)
    b.append("<h2>How owners read SONG's rows</h2>")
    b.append(counter_table("The judge's reading (one per session)", ["patterns", "songs", "tracks_or_drums", "other", "unclear"],
                           [x[1].get("reading") for x in ra], [x[1].get("reading") for x in rb]))
    b.append("<table><tr><th>Variant</th><th>Session</th><th>Reading</th><th>Evidence</th><th>Task 7 answer</th><th>Right</th></tr>%s</table>" % "".join(
        "<tr><td>%s</td><td><a href='%s'>%s</a></td><td>%s</td><td>%s</td><td>%s</td><td>%s</td></tr>" % (
            v, links[r["dir"]], e(short(n)), e(rr.get("reading", "")), e(rr.get("quote", "")), e(" ".join("P%d" % x for x in g.get("answer", [])) or (ans.get("answer") or "")),
            "yes" if g.get("done") else "no") for v, runs, rs in (("A", A, ra), ("B", B, rb)) for r, (n, rr, ans, g) in zip(runs, rs)))
    b.append(P("reading_note"))
    b.append("<h2>Against the analogy model's prediction</h2>%s" % P("analogy"))
    b.append("<h2>What else showed up</h2>%s" % L("other"))
    b.append("<h2>Limits</h2>%s" % L("limits"))
    b.append("<h2>Sessions</h2><table><tr><th>Session</th><th>Variant</th><th>Tasks done</th><th>Actions</th><th>Owner USD</th><th>Judge USD</th><th>Judge's summary</th></tr>%s</table>" % "".join(
        "<tr><td><a href='%s'>%s</a></td><td>%s</td><td>%d / %d</td><td>%d</td><td>%.2f</td><td>%.2f</td><td>%s</td></tr>" % (
            links[r["dir"]], e(short(os.path.basename(r["dir"]))), r["variant"], sum(g["done"] for g in r["grades"]), len(r["grades"]),
            sum(g["actions"] for g in r["grades"]), r.get("owner_cost_usd") or 0, r.get("judge_cost_usd") or 0, e((r.get("judge") or {}).get("summary", "")))
        for r in A + B))
    b.append("<p class='muted'>The design was written before the runs: <a href='design.md'>design.md</a>. Harness: <code>tools/fm1_sim/song_series.py</code> and "
             "<code>song_report.py</code> on <code>sim/song-exp</code>.</p>")
    css = SR.CSS + ".box{background:#f6f8fb;border:1px solid #cdd7e3;padding:0.5em 1.2em;margin:1em 0}tr.a td{border-top:2px solid #999}details{margin:0.5em 0}"
    open(os.path.join(out, "index.html"), "w").write("<!doctype html><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
                                                      "<title>SONG A/B: PLAY + a black key</title><style>%s</style>%s" % (css, "".join(b)))
    json.dump({"A": {"totals": ta, "tasks": {t: dict(per_task(A, t), lab=dict(per_task(A, t)["lab"])) for t in TASK_WORDS}},
               "B": {"totals": tb, "tasks": {t: dict(per_task(B, t), lab=dict(per_task(B, t)["lab"])) for t in TASK_WORDS}},
               "spend": spend}, open(os.path.join(out, "results.json"), "w"), indent=1)


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("out")
    ap.add_argument("--a", nargs="+", required=True)
    ap.add_argument("--b", nargs="+", required=True)
    ap.add_argument("--prose", default=None)
    x = ap.parse_args()
    load = lambda ds: [dict(json.load(open(os.path.join(d, "series.json"))), dir=d) for d in ds]
    report(x.out, load(x.a), load(x.b), json.load(open(x.prose)) if x.prose else {})
    print(os.path.join(x.out, "index.html"))
