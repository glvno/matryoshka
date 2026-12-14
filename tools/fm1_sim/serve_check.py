#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Proves fm1_sim --serve (server.py's one simulator process a session) gives what replaying the session from power-on
gives: for each session, its steps played one by one on a --serve process, and at every Nth step (and the last) the
whole session so far replayed, then every output compared byte for byte (the screen, the state, the settled screen,
what the firmware drew, what is heard going on, the step's sound and what its listen heard), and the last state with
the replay grade.py makes (no heard file, no settled screen).
  tools/fm1_sim/serve_check.py SESSION_DIR... [--every N]   exits 1 on any difference"""
import json, os, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import measures as M  # noqa: E402
import server as S  # noqa: E402

FILES = ("ppm", "state", "settled", "drawn", "drawn_settled", "now", "wav")


def last_block(path):
    blocks = open(path).read().strip().split("notes:") if os.path.exists(path) else []
    return ("notes:" + blocks[-1]).strip() if len(blocks) > 1 else ""


def outs(d):
    return {"ppm": d + "/s.ppm", "state": d + "/s.json", "heard": d + "/h.txt", "settled": d + "/t.ppm", "now": d + "/now.txt",
            "drawn": d + "/d.json", "drawn_settled": d + "/dt.json", "wav": d + "/a.wav"}


def clear(o):
    for f in o.values():
        if os.path.exists(f):
            os.remove(f)


def check(d, every=10):
    """The differences between --serve and replays for session d (a list of strings, empty when none) and the steps compared"""
    lines = [ln for ln in open(os.path.join(d, "actions.txt")).read().splitlines() if ln.strip()]
    pre = os.path.join(d, "prefix.txt")
    n0 = len([ln for ln in open(pre).read().splitlines() if ln.strip()]) if os.path.exists(pre) else 0
    log = [json.loads(ln) for ln in open(os.path.join(d, "log.jsonl"))]
    spans = M.steps_lines(log, n0)
    tmp = tempfile.mkdtemp(prefix="fm1-serve-check-")
    sv, fu = outs(tmp + "/serve"), outs(tmp + "/full")
    os.makedirs(tmp + "/serve")
    os.makedirs(tmp + "/full")
    p = subprocess.Popen([S.SIM, "--serve"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    bad, compared, upto = [], 0, n0
    if n0 and S.serve_step(p, lines[:n0], {"ppm": ""}) != 0:
        return ["the prefix was refused"], 0
    for i, e in enumerate(log):
        sp = spans.get(e["step"])
        batch = lines[sp[0] - 1:sp[1]] if sp else []
        if sp:
            upto = sp[1]
        clear(sv)
        rc = S.serve_step(p, batch, dict(sv, wav=sv["wav"] if batch else ""))
        if not (i % every == 0 or i == len(log) - 1):
            continue
        clear(fu)
        open(tmp + "/a.txt", "w").write("".join(ln + "\n" for ln in lines[:upto]))
        env = dict(os.environ, FM1_SIM_NOW=fu["now"], FM1_SIM_DRAWN=fu["drawn"], FM1_SIM_DRAWN_SETTLED=fu["drawn_settled"],
                   **({"FM1_SIM_WAV": fu["wav"], "FM1_SIM_WAV_FROM": str(upto - len(batch) + 1)} if batch else {}))
        rf = subprocess.run([S.SIM, tmp + "/a.txt", fu["ppm"], fu["state"], fu["heard"], fu["settled"]], env=env, capture_output=True).returncode
        compared += 1
        if rc != rf:
            bad.append("step %d: exit %s against %s" % (e["step"], rc, rf))
        for k in FILES:
            a, b = (open(x[k], "rb").read() if os.path.exists(x[k]) else None for x in (sv, fu))
            if a != b:
                bad.append("step %d: %s differs" % (e["step"], k))
        if any(ln.startswith(("listen", "phrase")) for ln in batch) and last_block(sv["heard"]) != last_block(fu["heard"]):
            bad.append("step %d: what its listen heard differs" % e["step"])
    p.stdin.close()
    p.wait()
    open(tmp + "/a.txt", "w").write("".join(ln + "\n" for ln in lines[:upto]))   # (grade.py's replay of it)
    subprocess.run([S.SIM, tmp + "/a.txt", tmp + "/g.ppm", tmp + "/g.json"], capture_output=True)
    if open(tmp + "/g.json", "rb").read() != open(sv["state"], "rb").read():
        bad.append("the last state differs from grade.py's replay")
    shutil.rmtree(tmp, ignore_errors=True)
    return bad, compared


def main():
    args = sys.argv[1:]
    every = int(args[args.index("--every") + 1]) if "--every" in args else 10
    ds = [a for i, a in enumerate(args) if not a.startswith("--") and (i == 0 or args[i - 1] != "--every")]
    fails = 0
    for d in ds:
        bad, n = check(d.rstrip("/"), every)
        fails += bool(bad)
        print("%-4s %s: %d steps compared%s" % ("ok" if not bad else "BAD", os.path.basename(d.rstrip("/")), n, "".join("\n     " + b for b in bad[:10])))
    sys.exit(1 if fails else 0)


if __name__ == "__main__":
    main()
