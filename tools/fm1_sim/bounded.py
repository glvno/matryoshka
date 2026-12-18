# SPDX-License-Identifier: GPL-3.0-only
"""The bounded owner (run.py --bounded): a naive owner whose limits are built in, not asked for. Asking a model to act
forgetful does not make it so; a bottleneck in what it is given does (Balog & Bakken, EMNLP 2026 Findings, CBUS).

- It perceives as a person (perceive.py): after each action a glance of at most K items; the whole screen only by
  `look`, long text only by `read`; both take simulated time, so a message can be gone by then.
- It remembers as a person: the owner model keeps no transcript. Each turn it is given the goal, the last KEEP
  observations and a notebook of at most C short notes. After each action a separate encoding call rewrites the
  notebook from what was perceived, within C; before it, each note fades with probability DROPOUT (seeded: the same
  seed fades the same notes).
- The printed controls sheet is a tool (manual: open, page, search) and survives only through notes; reading it again
  is allowed and logged. A coach (ask) answers a question with lines of the manual alone.

Every model call goes through a function `call(system, content, schema) -> (output, cost)` (model_call makes one from
`claude -p`), so selftest.py drives all of it with scripted stand-ins. A bounded owner is for bracketing and
sensitivity, not prediction: bounded simulators match people's overall accuracy, not which items are hard (Leong,
Tomlin & Linzen, arXiv 2610.24232)."""
import base64, json, os, random, re, subprocess, tempfile, time

import goals as G
import perceive as P
import server as S

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULTS = {
    "k": P.K_GLANCE,        # glance items (Sperling 1960; Cowan 2001)
    "n_words": P.N_WORDS,   # longer text is a card until read
    "c": 5,                 # notebook notes: about 4 chunks, give or take one (Cowan 2001), the C of CBUS (Balog & Bakken)
    "note_words": 12,       # words a note may hold: about one proposition
    "dropout": 0.1,         # each note's chance to fade per step: random dropout matches people's coarse levels
                            # (Leong, Tomlin & Linzen); the rate itself is a free parameter, for bracketing (0 .. 0.25)
    "seed": 1,
    "look_ms": P.LOOK_MS,
    "wpm": P.WPM,
    "keep": 2,              # observations the owner is given besides its notes ("the last 1-2")
    "page_lines": 20,       # lines a page of the printed manual holds
    "plan": 1,              # the owner keeps a plan of its own (at most 40 words), rewritten as it likes, shown every turn and
                            # never faded (goal maintenance: the intention a person holds, apart from what they remember seeing)
}
GROSSMAN = ["task flow", "awareness", "locating", "understanding", "transition"]   # Grossman, Fitzmaurice & Attar 2009


# ---- the models
def model_call(model, log=None, thinking=True):
    """call(system, content, schema) -> (output, cost) on `claude -p` (no tools, no transcript: a fresh process each
    call); content: a string or a list of content blocks (text, images). log: a list each call is appended to.
    thinking False: none (the notebook's encoding and the coach: Haiku thinks ~5000 tokens a note otherwise, ten times
    the cost and the time)"""
    work = tempfile.mkdtemp(prefix="fm1-bounded-")
    settings = [] if thinking else ["--settings", json.dumps({"alwaysThinkingEnabled": False})]

    def call(system, content, schema):
        blocks = [{"type": "text", "text": content}] if isinstance(content, str) else content
        msg = {"type": "user", "message": {"role": "user", "content": blocks}}
        out, cost, why = None, 0.0, ""
        for _ in range(3):                          # (two retries: a call that ended without its structured output)
            t0 = time.time()
            p = subprocess.run(["claude", "-p", "--input-format", "stream-json", "--output-format", "stream-json", "--verbose",
                                "--model", model, "--tools", "", "--system-prompt", system, "--no-session-persistence",
                                "--setting-sources", "project", "--strict-mcp-config", "--json-schema", json.dumps(schema)] + settings,
                               input=json.dumps(msg) + "\n", capture_output=True, text=True, cwd=work, timeout=600)
            for ln in p.stdout.splitlines():
                try:
                    m = json.loads(ln)
                except ValueError:
                    continue
                if m.get("type") == "result":
                    out = m.get("structured_output")
                    cost += m.get("total_cost_usd") or 0.0
                    why = str(m.get("result") or m.get("subtype") or "")[:500]
            if out is not None:
                break
            why = why or (p.stderr or p.stdout)[-500:]
        if log is not None:
            log.append({"model": model, "system": system[:200], "content": [b.get("text", "[image]") for b in blocks],
                        "output": out, "cost": cost, "seconds": round(time.time() - t0, 1), **({"failed": why} if out is None else {})})
        return out or {}, cost
    return call


# ---- the notebook
class Notebook:
    """At most c notes of at most note_words words. forget(step) fades each note with probability dropout, from a
    generator seeded by (seed, step): the same notebook, seed and step fade the same notes"""

    def __init__(self, c=DEFAULTS["c"], note_words=DEFAULTS["note_words"], dropout=DEFAULTS["dropout"], seed=DEFAULTS["seed"]):
        self.c, self.note_words, self.dropout, self.seed = c, note_words, dropout, seed
        self.notes = []

    def forget(self, step):
        rng = random.Random("%s:%d" % (self.seed, step))
        kept, gone = [], []
        for n in self.notes:
            (gone if rng.random() < self.dropout else kept).append(n)
        self.notes = kept
        return gone

    def write(self, notes):
        """The encoder's notes, held to the caps whatever it wrote"""
        out = []
        for n in notes or []:
            w = str(n).split()
            if w:
                out.append(" ".join(w[:self.note_words]))
        self.notes = out[:self.c]
        return self.notes


ENCODE = ("You are a person's short-term memory while they use a synthesizer, the FM-1. You hold at most {c} short notes, "
          "each at most {w} words. Given the person's goal, their notes, and what they just did and perceived, write their "
          "notes anew: keep what will help them reach the goal (what a control does, where something is, what they are in "
          "the middle of, what failed), merge, and drop the rest. Write only what the notes already hold or what this "
          "observation shows: never add knowledge of your own.")


def encode(nb, goal, observation, call):
    """The notebook rewritten from an observation (content blocks) by the encoding call, within its caps (a call that
    failed leaves the notes as they were)"""
    schema = {"type": "object", "properties": {"notes": {"type": "array", "maxItems": nb.c, "items": {"type": "string"}}}, "required": ["notes"]}
    head = "Goal: %s\n\nNotes now:\n%s\n\nWhat just happened:\n" % (goal, "\n".join("- " + n for n in nb.notes) or "(none)")
    out, cost = call(ENCODE.format(c=nb.c, w=nb.note_words), [{"type": "text", "text": head}] + observation, schema)
    return (nb.write(out["notes"]) if isinstance(out.get("notes"), list) else nb.notes), cost


def image(png):
    """A PNG as a message's image block (the Messages API's form, which `claude -p --input-format stream-json` takes)"""
    return {"type": "image", "source": {"type": "base64", "media_type": "image/png", "data": base64.b64encode(png).decode()}}


# ---- the printed manual and the coach
def manual_text():
    return open(G.manual_path()).read()           # (the layout in use's sheet: goals.py use_layout)


def manual_pages(text, page_lines=DEFAULTS["page_lines"]):
    ls = [ln for ln in text.splitlines() if ln.strip()]
    return [ls[i:i + page_lines] for i in range(0, len(ls), page_lines)]


def manual(a, text, page_lines=DEFAULTS["page_lines"]):
    """What the manual tool shows: open (its contents: each heading and its page), page N, or search WORDS (the lines
    holding the most of them, with their pages). Returns (text shown, the manual's lines shown)"""
    pages = manual_pages(text, page_lines)
    do = a.get("do")
    if do == "page":
        n = int(a.get("page") or 1)
        if not 1 <= n <= len(pages):
            return "The manual has pages 1 to %d." % len(pages), []
        return "Page %d of %d:\n%s" % (n, len(pages), "\n".join(pages[n - 1])), pages[n - 1]
    if do == "search":
        ws = [w for w in re.findall(r"[a-z0-9+#-]+", str(a.get("query", "")).lower()) if len(w) > 1]
        hits = []
        for i, pg in enumerate(pages):
            for ln in pg:
                n = sum(w in ln.lower() for w in ws)
                if ws and n >= max(1, (len(ws) + 1) // 2):
                    hits.append((-n, i, ln))
        hits = sorted(hits)[:6]
        if not hits:
            return "Nothing in the manual matches %r." % a.get("query", ""), []

        def cut(t):                                 # (a long line, the README's lists: its parts that hold the words, verbatim)
            if len(t) <= 240:
                return t
            parts = [p for p in re.split(r" · |; ", t) if any(w in p.lower() for w in ws)][:6]
            return " … ".join(parts) if parts else t[:237] + "..."
        return "\n".join("page %d: %s" % (i + 1, cut(ln)) for _, i, ln in hits), [cut(ln) for _, _, ln in hits]
    heads = [(i + 1, ln) for i, pg in enumerate(pages) for ln in pg if ln.startswith("#")]
    shown = [ln for _, ln in heads]
    return "The manual has %d pages. Contents:\n%s" % (len(pages), "\n".join("page %d: %s" % h for h in heads)), shown


def norm(t):
    return re.sub(r"\s+", " ", re.sub(r"[*`_]", "", str(t))).strip().lower()


COACH = ("You are a coach who knows the FM-1 only from its printed controls sheet, given below. Answer the owner's question "
         "only with lines of that sheet: put each line you rely on in `quotes`, copied exactly. If the sheet does not answer "
         "it, give no quotes. Also classify the question by the kind of learning problem it shows (Grossman, Fitzmaurice & "
         "Attar 2009): task flow (how to do a task), awareness (whether a feature exists), locating (where a known function "
         "is), understanding (what something means or does), transition (a better way than the one they use).\n\n"
         "THE CONTROLS SHEET:\n")


def lnorm(t):
    """A line as norm() has it, without its list or heading mark ('- ', '* ', '# ')"""
    return re.sub(r"^[-*#>\s]+", "", norm(t))


def grounded(q, text):
    """The manual's own lines a quote rests on: each whole line the quote holds (a line with the coach's words around
    it: the line alone; of lines that overlap in it, the longest), else the line the quote is part of (a line over 240
    characters: the quoted part, as the manual has it); none when the quote is not in the manual"""
    nq = lnorm(q)
    if len(nq.split()) < 2:
        return []
    lines = [ln.strip() for ln in text.splitlines() if len(lnorm(ln).split()) >= 2]
    spans = []
    for ln in lines:
        i = (" " + nq + " ").find(" " + lnorm(ln) + " ")
        if i >= 0:
            spans.append((i, i + len(lnorm(ln)), ln))
    kept = []
    for s in sorted(spans, key=lambda s: s[0] - s[1]):     # (longest first: a line inside a longer one is its part)
        if all(s[1] <= k[0] or s[0] >= k[1] for k in kept) and s[2] not in [k[2] for k in kept]:
            kept.append(s)
    if kept:
        return [k[2] for k in sorted(kept)]
    for ln in lines:
        if nq in lnorm(ln):
            return [ln if len(ln) <= 240 else q.strip()]
    return []


def coach(question, text, call):
    """The coach's answer: only the manual's own lines reach the owner, those its quotes rest on (grounded: a quote
    with the coach's words added passes the manual's line without them; a quote not in the manual is dropped); none:
    the manual doesn't say. {question, kind, quotes (the coach's), lines (the manual's, shown), rejected, told, cost}"""
    schema = {"type": "object", "properties": {"quotes": {"type": "array", "items": {"type": "string"}, "maxItems": 6},
                                               "kind": {"type": "string", "enum": GROSSMAN}}, "required": ["quotes", "kind"]}
    out, cost = call(COACH + text, "The owner asks: " + str(question), schema)
    quotes, lines, bad = out.get("quotes") or [], [], []
    for q in quotes:
        g = grounded(q, text)
        if not g:
            bad.append(q)
        lines += [ln for ln in g if ln not in lines]
    told = ("The coach points you to these lines of the controls sheet:\n" + "\n".join(ln if ln.startswith(("- ", "* ")) else "- " + ln for ln in lines)) \
        if lines else "The coach says the controls sheet doesn't say."
    return {"question": question, "kind": out.get("kind"), "quotes": quotes, "lines": lines, "rejected": bad, "told": told, "cost": cost}


# ---- the owner
TOOL_NAMES = list(S.ACTS) + ["look", "read", "manual", "ask", "done"]


def owner_prompt(persona, manual_on):
    """The owner's instructions: the persona (bounded parts) and its tools, from server.py's own descriptions"""
    tools = [t for t in S.TOOLS if t["name"] in S.ACTS]
    lines = ["- %s(%s): %s" % (t["name"], ", ".join(k for k in t["inputSchema"]["properties"] if k != "expect"), t["description"]) for t in tools]
    lines += ["- look(): look at the whole screen (takes about a second).",
              "- read(): read the text on the screen closely, a card of text included (takes as long as reading it).",
              "- done(result: reached | gave_up, belief): you are finished; say what you believe the FM-1's state is."]
    if manual_on:
        lines += ["- manual(do: open | page | search, page, query): the printed controls sheet: its contents, a page, or the lines matching some words.",
                  "- ask(question): ask your friend who has read the controls sheet."]
    return (persona + "\n\nYour tools (each turn, pick one: give its name as `tool` and its arguments in `args`; every FM-1 action "
            "needs `expect`):\n" + "\n".join(lines))


def owner_schema(manual_on, plan=False):
    props = {"button": {"type": "string"}, "knob": {"type": "string"}, "clicks": {"type": "integer"},
             "keys": {"type": "array", "items": {"type": ["integer", "string"]}}, "ms": {"type": "integer"},
             "notes": {"type": "array", "items": {"type": "object", "properties": {"keys": {"type": "array", "items": {"type": ["integer", "string"]}},
                                                                                  "beat": {"type": "number"}, "length": {"type": "number"}}}},
             "start": {"type": "string", "enum": ["next bar line", "now"]}, "result": {"type": "string", "enum": ["reached", "gave_up"]},
             "belief": {"type": "string"}}
    if manual_on:
        props.update({"do": {"type": "string", "enum": ["open", "page", "search"]}, "page": {"type": "integer"},
                      "query": {"type": "string"}, "question": {"type": "string"}})
    names = [t for t in TOOL_NAMES if manual_on or t not in ("manual", "ask")]
    out = {"type": "object", "properties": {"thought": {"type": "string", "description": "a sentence: what you are trying now and why"},
                                            "tool": {"type": "string", "enum": names}, "args": {"type": "object", "properties": props},
                                            "expect": {"type": "string", "description": "what you expect to see or hear right after it"}},
           "required": ["thought", "tool", "args", "expect"]}
    if plan:
        out["properties"]["plan"] = {"type": "string", "description": "your plan for the goal in a sentence or two (what you have done, "
                                                                       "what you will do next); you keep it in mind until you change it"}
    return out


def say_action(tool, a):
    """An action in words, for the observation it heads"""
    x = {k: v for k, v in a.items() if k not in ("expect", "belief")}
    return "You did %s(%s)." % (tool, ", ".join("%s=%s" % (k, json.dumps(v)) for k, v in x.items()))


class Owner:
    """One bounded session: the FM-1 (server.py's session), the owner's notebook and its recent observations"""

    def __init__(self, goal, owner_call, encode_call, coach_call=None, persona="", params=None, manual_on=True):
        self.p = dict(DEFAULTS, **(params or {}))
        self.goal, self.owner_call, self.encode_call, self.coach_call = goal, owner_call, encode_call, coach_call or encode_call
        self.manual_on = manual_on
        self.system = owner_prompt(persona, manual_on)
        self.nb = Notebook(self.p["c"], self.p["note_words"], self.p["dropout"], self.p["seed"])
        self.recent, self.cost, self.done, self.plan = [], 0.0, False, ""
        self.prev = None                            # the last step's record (its drawn screen, its lights)
        self.manual_txt = manual_text() if manual_on else ""
        S.ON_RECORD = self.perceived
        S.session_check()                           # (the start: a glance at the FM-1 as the owner finds it)

    # what the record of each step gets: what the owner perceived of it
    def perceived(self, rec):
        d = lambda f: json.load(open(os.path.join(S.SESSION, f))) if f and os.path.exists(os.path.join(S.SESSION, f)) else None
        drawn, settled = d(rec.get("drawn")), d(rec.get("drawn_settled"))
        before = d(self.prev.get("drawn")) if self.prev else None
        tool, blocks, seen = rec["tool"], [], []
        self._heard = []                             # the hearings the owner is told this step (remember_heard, at observe)
        if tool == "look":
            c = P.card(drawn, self.p["n_words"])
            img = S.png(os.path.join(S.SESSION, "screen.ppm"), os.path.join(S.SESSION, "look-%03d.png" % rec["step"]), c and c["box"])
            rec["look"] = "look-%03d.png" % rec["step"]
            blocks = [{"type": "text", "text": "You look at the whole screen:"}, image(img)]
            if c:
                blocks.append({"type": "text", "text": "A card of text (%s) covers part of it, %d lines: read to read it." % (c["kind"], len(c["lines"]))})
            blocks.append({"type": "text", "text": rec["lights"]})
            seen = [{"how": "looked", "texts": P.visible(drawn, self.p["n_words"])}]
        elif tool == "read":
            c = P.card(before or drawn, self.p["n_words"])
            txt = c["lines"] if c else [ln["s"] for ln in P.lines(before or drawn)]
            blocks = [{"type": "text", "text": "You read the screen's text:\n" + "\n".join(txt)}]
            seen = [{"how": "read", "texts": txt}]
        elif tool in ("manual", "ask", "done"):
            pass                                    # (their words: the caller's)
        else:
            g = P.glance(drawn, before, settled, rec.get("leds"), self.prev.get("leds") if self.prev else None, self.p["k"], self.p["n_words"])
            rec["glance"] = g
            seen = [{"how": "glanced", "texts": [x["s"] for x in g]}]
            blocks = [{"type": "text", "text": "You glance at the FM-1 and notice:\n" + "\n".join("- " + x["s"] for x in g)
                       + "\n(Look to see the whole screen.)"}]
            if tool == "listen":
                blocks.append({"type": "text", "text": rec["heard_said"]})
                self._heard = ["listen"]
            elif tool in ("play_key", "key_down", "play_along"):
                blocks.append({"type": "text", "text": S.heard_words(rec.get("heard", ""), {"play_along": "While you played, you hear"}.get(tool, "While the keys are down, you hear"))})
            if tool == "play_along":
                blocks.append({"type": "text", "text": S.came_in()})
        if tool not in ("listen", "done", "manual", "ask"):
            blocks.append({"type": "text", "text": rec["around"]})
            self._heard = ["around"]
        if rec.get("hands"):
            blocks.append({"type": "text", "text": rec["hands"]})
        if rec.get("sim_rc") == 3:
            blocks.append({"type": "text", "text": "(That action could not be done.)"})
        rec["seen"] = seen
        rec["mode"] = "bounded"
        self._blocks = blocks
        self.prev = rec

    def observe(self, rec, head):
        """The observation of the step just logged: its words and pictures, kept among the last `keep`"""
        obs = [{"type": "text", "text": head}] + self._blocks
        for which in self._heard:                   # (what it was told it heard: the next hearing is compared with it)
            S.remember_heard(rec, which)
        self.recent = (self.recent + [obs])[-self.p["keep"]:]
        return obs

    def turn(self):
        """One turn: the owner picks an action from its goal, notes and recent observations; it is done; the notebook
        fades and is written again from what was perceived. Returns the step's record"""
        ctx = [{"type": "text", "text": "Your goal: %s\n\nYour notes (all you remember beyond the last moments):\n%s\n\nWhat just happened (most recent last):"
                % (self.goal, "\n".join("- " + n for n in self.nb.notes) or "(none)")}]
        for o in self.recent:
            ctx += o
        if self.p["plan"]:
            ctx.insert(1, {"type": "text", "text": "Your plan (you keep it in mind; rewrite it in `plan` when it changes): %s" % (self.plan or "(none yet)")})
        ctx.append({"type": "text", "text": "What do you do next?"})
        d, cost = self.owner_call(self.system, ctx, owner_schema(self.manual_on, self.p["plan"]))
        self.cost += cost
        tool, a = d.get("tool"), dict(d.get("args") or {})
        if tool in S.ACTS:
            a["expect"] = d.get("expect", "")
        rec = self.act(tool, a, d.get("thought", ""))
        gone, notes, ecost = [], list(self.nb.notes), 0.0
        if not self.done:                            # (nothing to remember after done)
            gone = self.nb.forget(rec["step"])
            notes, ecost = encode(self.nb, self.goal, self.recent[-1], self.encode_call)
            self.cost += ecost
        if self.p["plan"] and d.get("plan"):
            self.plan = " ".join(str(d["plan"]).split()[:40])   # (a plan of at most 40 words, kept as written)
        extra = {"thought": d.get("thought", ""), "expect": d.get("expect", ""), "faded": gone, "notebook": list(notes),
                 "owner_cost": cost, "encode_cost": ecost, "plan": self.plan}
        with open(os.path.join(S.SESSION, "bounded.jsonl"), "a") as f:
            f.write(json.dumps(dict(step=rec["step"], tool=tool, **extra)) + "\n")
        return rec

    def act(self, tool, a, thought=""):
        """Do one of the owner's tools on the simulated FM-1, log it (with what it perceived) and keep its observation"""
        p = self.p
        S.RECORD = None
        if tool in S.ACTS:
            wrong = S.invalid(tool, a) if str(a.get("expect", "")).strip() else "say what you expect first (the expect field)."
            if wrong:
                S.run([], tool, a, log=False)
                rec = S.RECORD
                rec["refused"] = wrong
                self._blocks, self._heard = [{"type": "text", "text": "Nothing happened: " + wrong}], []
            else:
                S.run(S.lines_for(tool, a), tool, a, log=False)
                rec = S.RECORD
        elif tool == "look":
            S.run(["wait %d" % p["look_ms"]], tool, a, log=False)
            rec = S.RECORD
        elif tool == "read":
            c = P.card(self._drawn_now(), p["n_words"])
            txt = "\n".join(c["lines"]) if c else "\n".join(ln["s"] for ln in P.lines(self._drawn_now()))
            S.run(P.wait_lines(P.reading_ms(txt, p["wpm"])), tool, a, log=False)
            rec = S.RECORD
        elif tool == "manual" and self.manual_on:
            shown, ls = manual(a, self.manual_txt, p["page_lines"])
            S.run(P.wait_lines(P.reading_ms(shown, p["wpm"])), tool, a, log=False)
            rec = S.RECORD
            rec["seen"] = [{"how": "manual", "texts": ls}]
            self._blocks, self._heard = [{"type": "text", "text": "The controls sheet:\n" + shown}], []
        elif tool == "ask" and self.manual_on:
            said = coach(a.get("question", ""), self.manual_txt, self.coach_call)
            self.cost += said["cost"]
            S.run(P.wait_lines(P.reading_ms(said["question"] + " " + said["told"], p["wpm"])), tool, a, log=False)
            rec = S.RECORD
            rec["coach"] = said
            rec["seen"] = [{"how": "coach", "texts": said["lines"]}]
            self._blocks, self._heard = [{"type": "text", "text": said["told"]}], []
        elif tool == "done":
            json.dump(a, open(os.path.join(S.SESSION, "done.json"), "w"))
            S.run([], tool, a, log=False)
            rec = S.RECORD
            self._blocks, self._heard = [], []
            self.done = True
        else:
            S.run([], tool or "?", a, log=False)
            rec = S.RECORD
            rec["refused"] = "no such tool"
            self._blocks, self._heard = [{"type": "text", "text": "There is no tool %r." % tool}], []
        rec["thought"] = thought
        S.log_write(rec)
        self.observe(rec, say_action(tool, a) + (" You expected: %s" % a["expect"] if a.get("expect") else ""))
        return rec

    def _drawn_now(self):
        f = self.prev and self.prev.get("drawn")
        return json.load(open(os.path.join(S.SESSION, f))) if f else None

    def start(self):
        """The first observation: the FM-1 as the owner finds it (the session's start step, glanced at), noted"""
        rec = json.loads(open(S.LOG).read().splitlines()[-1])
        obs = self.observe(rec, "You have just sat down at the FM-1.")
        notes, cost = encode(self.nb, self.goal, obs, self.encode_call)
        self.cost += cost
        with open(os.path.join(S.SESSION, "bounded.jsonl"), "a") as f:
            f.write(json.dumps({"step": rec["step"], "tool": "start", "notebook": list(notes), "faded": [], "encode_cost": cost}) + "\n")


TURNS_PER_ACTION = 3      # a bounded session's turns at most: this many per action allowed (looks, reads, the manual and the coach
                          # are turns too; the batch of 2026-12-13 took about 2 turns an action)


def run(goal, owner_call, encode_call, coach_call=None, persona="", params=None, manual_on=True, max_steps=150, budget=2.0, on_step=None,
        deadline=None):
    """A bounded session to its end: the owner done, or out of actions (max_steps counts the owner's actions on the
    FM-1, as grade.py does, not its looks, reads, manual reads or questions; its turns are held to TURNS_PER_ACTION
    times that), budget or time (deadline: a time.time()); then done for it: gave_up. The server's session must be
    named first (FM1_SIM_SESSION_NAME, FM1_SIM_PREFIX). Returns the owner's cost"""
    o = Owner(goal, owner_call, encode_call, coach_call, persona, params, manual_on)
    o.start()
    acts = turns = 0
    late = lambda: deadline is not None and time.time() > deadline
    while not o.done and acts < max_steps and turns < TURNS_PER_ACTION * max_steps and o.cost < budget and not late():
        rec = o.turn()
        turns += 1
        acts += rec["tool"] in S.ACTS and not rec.get("refused")
        if on_step:
            on_step(rec, o)
    if not o.done:
        o.act("done", {"result": "gave_up", "belief": "(ran out of %s)" % ("steps" if acts >= max_steps or turns >= TURNS_PER_ACTION * max_steps
                                                                          else "time" if late() else "budget")})
    return o.cost
