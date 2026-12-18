# SPDX-License-Identifier: GPL-3.0-only
"""Known gaps (known_gaps.json; owner ruling, 2026-12-13): a flaw in how the FM-1 conveys a control or a behaviour, once
clearly established, is given to the runs that need it as a tip, so they stop relearning it. run.py gives a run its tips
at the start (attentive: in its prompt; bounded: a sticky note outside the notebook, which never fades) and logs them in
run.json and summary.json; measures.py leaves the tips' rows out of its discoverability measures.
  tools/fm1_sim/gaps.py GOAL CONDITION   the tips a run gets (CONDITION: attentive, nomanual or bounded)"""
import json, os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import goals as G  # noqa: E402


def load():
    return json.load(open(os.path.join(HERE, "known_gaps.json")))["gaps"]


def route_rows(goal):
    p = os.path.join(HERE, "static", "walkthrough.json")
    return {x["ctl"] for x in (json.load(open(p)).get(goal) or {}).get("steps", []) if x.get("ctl")} if os.path.exists(p) else set()


def condition(bounded, manual):
    return "bounded" if bounded else "attentive" if manual else "nomanual"


def tips(goal, cond, gaps=None):
    """The gaps that apply to a run of goal in condition cond, on the goal's layout: [{id, row, tip}]"""
    rows, lay = route_rows(goal), G.layout(goal)
    return [{"id": g["id"], "row": g.get("row"), "tip": g["tip"]} for g in (gaps if gaps is not None else load())
            if cond in g["conditions"] and lay in g["layouts"] and ((g.get("row") and g["row"] in rows) or goal in g.get("goals", []))]


TOLD = "A friend who owns an FM-1 told you this, and you remember it:"


def told(ts):
    """The tips as the owner is told them ('' when none)"""
    return (TOLD + "\n" + "\n".join("- " + t["tip"] for t in ts)) if ts else ""


if __name__ == "__main__":
    print(json.dumps(tips(sys.argv[1], sys.argv[2]), indent=1))
