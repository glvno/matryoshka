# The naive-owner test

Measures how well the FM-1 teaches itself ([D-134](../../docs/ledger/releases.md#D-134)). An agent that plays a new owner tries to reach a goal on a simulated FM-1, with nothing but the screen, the panel and its ears. It writes down a forecast before every action. A grader then checks whether it reached the goal, and a judge checks which forecasts came true.

## The parts

- `firmware/test/fm1_sim.c`: the firmware's panel, screen and engine code, built for the Mac. Each run replays a list of actions from power-on: the bank's first patch, with the quick start card showing, and an empty pattern store. It writes the screen, the screen once any message has gone, a state file for the grader, what was heard, and (with `FM1_SIM_WAV`) the sound of the last action as a WAV file at the FM-1's rate, 44,118 Hz. Every action takes at least 50 ms, with the engine running, before the next one: no hand is faster. `fm1_sim --serve` keeps one session running in one process and plays only each step's new lines, writing a step's outputs from a copy of the process, so a long session's steps stay fast. `server.py` uses it (`FM1_SIM_SERVE=0`: a full replay every step), and `serve_check.py SESSION...` proves that it gives byte for byte what a replay gives.
- `server.py`: the FM-1 as tools for the agent: look, press, hold, release, turn, play keys (one or a chord, by number or by note such as C4), hold keys, release keys, play along (a phrase in time with the music), wait, listen, done. Every action needs a forecast (`expect`). It returns the screen as an image, never as text, with what a person in the room would notice besides: the panel's lights (from the firmware's LED state: PLAY red when stopped, green and breathing when running; lit, breathing and dimly glowing buttons; the keys' lights) and what can be heard going on in the next two seconds (silence, sound, a tail dying away, the notes a sequence plays, whether its timing is even, swung or loose, and how busy it is: below). It refuses an action the panel doesn't have (a button that isn't there) without acting. It uses only Python's standard library.
- `fm1-naive-owner.md`: the agent's definition: how a real owner behaves, its senses, and its tools (only those of `server.py`). It runs on the newest Haiku. The owner has the printed controls sheet (`manual.ts` makes it from `web/src/controls.ts`: the sheet the FM-1 shows with OCT- + OCT+, and the README's list of controls); `run.py --no-manual` takes it away, for the self-teaching test.
- `goals.py`: the goals, each as the owner is told it, and the FM-1 it starts on: power-on, or a prepared FM-1 (a prefix of actions replayed first; the owner sees only the screen it leaves). `goals.py` lists them; `goals.py GOAL` prints one.
- `grade.py`: checks a goal from the session replayed, by its musical result whatever route the owner took: what plays over the whole loop it built (a pattern, or a song's entries with their repeats, with the notes' trig conditions), and the state file's trace of what happened on the way.
- `selftest.py`: proves every check without an agent: for each goal, scripted actions that reach it by different routes, and actions that don't; the owner's senses; how busy it hears the sequence (`selftest.py hearing`: a drum loop and a melodic line, busier, sparser and the same, silence, for both owners); and the bounded owner (`selftest.py bounded`) with a scripted owner and stand-in models on the real simulator: the glance's limits, a toast's expiry, the notebook's cap and its seeded fading, what looks, reads, the manual and the coach log, the coach's grounding, and the measures.
- `judge.md`: the instructions for a judge agent that scores the forecasts, and labels each miss with its learnability kind and the walkthrough question it failed.
- `run.py`: one session from start to summary: the owner agent, then the grader and the judge.
- `perceive.py`, `bounded.py`: the bounded owner (`run.py --bounded`, below).
- `measures.py`: how well the FM-1 conveyed its controls (below); `grade.py` writes it as `measures.json`.
- `bracket.py`: a page that sets each goal's attentive runs (with and without the manual) and its bounded run side by side, regraded alike, and reads each finding by where it fails (even attentive: solid; only bounded: it depends on noticing or remembering; bounded succeeds: convincing), beside the static study.
- `watch.py`: a page that shows a session live, newest action first: each screen with the owner's reasoning and thinking before it (from `transcript.jsonl`; a bounded owner's thought, glance, notes and what faded) and its forecast, the row each action triggered, what each action sounded like, and the measures once graded.

## Running it

1. `tools/fm1_sim/build.sh` (again after any firmware change), then `tools/fm1_sim/selftest.py`.
2. `tools/fm1_sim/watch.py` for the live view: http://localhost:8765/. Press **listen live** to hear each action's sound as it arrives (a browser plays sound only after a tap). `?s=NAME` shows an older session.
3. `tools/fm1_sim/run.py GOAL`, for example `run.py tempo`. It runs Claude Code (`claude -p`) as the owner, on Haiku unless `--model` names another, in an empty folder outside the checkout so the owner never reads the repository's notes. Then it grades the session and runs the judge (`--judge-model`, Sonnet by default; `--no-judge` skips it). The owner's thinking is kept as text (the `showThinkingSummaries` setting; without it only a signature is kept). Everything lands in `build/fm1_sim/sessions/<time>-<goal>-<model>/`: `goal.txt`, `transcript.jsonl`, `grade.json`, `judge.json` and `summary.json`, which names the models used.

Sessions that `run.py` starts can run side by side: each has its own folder, its own server and simulator process, and its own temporary folders for the models, and nothing in `build/fm1_sim/` is shared but `sessions/latest`, which points at the newest (open older ones with `?s=NAME` or the list of all sessions). `build.sh` replaces the simulator by a rename, so a rebuild doesn't break runs going on: a `--serve` process keeps the binary it started with, a replay takes the new one. The agent installed with `install-agent.sh` is different: Claude Code shares one `server.py` between its copies, so run one of those at a time.

To start the agent from a Claude Code conversation instead: `tools/fm1_sim/install-agent.sh` installs it, `printf <label> > build/fm1_sim/NEW_SESSION` (and the prefix's actions in `build/fm1_sim/NEW_SESSION_PREFIX`) starts a fresh session at the next action, and `tools/fm1_sim/grade.py GOAL build/fm1_sim/sessions/latest` grades it. Claude Code shares one `server.py` between every copy of the agent, so two at once press buttons on the same FM-1.

## The bounded owner

A model told to act forgetful does not forget; a limit built into what it is given does (Balog & Bakken, EMNLP 2026 Findings, "Act Like a 5th Grader is Not Enough"). `run.py GOAL --bounded` runs an owner with a person's limits built in. `--attentive`, the default, is the owner above: it sees every screen whole and keeps its whole transcript.

- **It glances, looks and reads** (`perceive.py`). After each action it is told at most K things it noticed: the most salient lines and light changes. Salience comes from the firmware's own draw calls (`fm1_sim` writes them with `FM1_SIM_DRAWN`: each text's box, font height, ink and paper) and its LED state, never from the picture: what is new or changed, a message or toast, large text, a highlighted row, ink contrast, the title bar, a light that changed, a card that appeared or went away. A card of more than N words (the quick start, the controls sheet, the GUIDE) shows only as "a card with L lines of text". `look` shows the whole screen, with such a card covered, and takes a second of simulated time. `read` gives the card's words and takes the time to read them. So a message the firmware shows for 1.5 s is gone by a look that comes too late.
- **It remembers in a notebook** (`bounded.py`). The owner model keeps no transcript: each turn it gets the goal, the last KEEP observations, at most C short notes and its own plan. After each action a separate, cheap encoding call rewrites the notes from what was perceived. Before that, each note fades with probability DROPOUT, from a generator seeded by SEED and the step, so a replay fades the same notes. The plan is the owner's own (at most 40 words, rewritten when it likes): it is shown every turn and never fades, as a person keeps hold of what they set out to do apart from what they remember seeing.
- **The printed controls sheet is a tool** (`manual`: open, page, search) and lasts only through notes; reading it again is allowed and logged. **A coach** (`ask`) answers a question with lines of the sheet alone: only lines it quotes that are in the sheet word for word reach the owner. Each question is logged with its learnability kind (Grossman, Fitzmaurice & Attar, CHI 2009). The attentive owner gets the coach with `--coach`.

| Option | Default | Where it comes from |
|---|---|---|
| `--k` | 4 items a glance | a brief display's whole report holds about 4 items (Sperling 1960); about 4 chunks (Cowan 2001) |
| `--n-words` | 12 words | about two hint lines; people read a fraction of a page's words (Nielsen 2008, 20–28 %, from timings) and skip manuals to start doing (Carroll & Rosson 1987) |
| `--c` | 5 notes | about 4 chunks, give or take one (Cowan 2001); the capacity C of CBUS (Balog & Bakken) |
| `--note-words` | 12 words a note | about one proposition |
| `--plan` | 1 (on) | owner ruling, 2026-12-14: a person keeps hold of what they set out to do, so the plan stands outside the notebook's 4 or so chunks (Cowan 2001); at most 40 words, shown every turn and never faded; `--plan 0` takes it away |
| `--dropout` | 0.1 a note a step | random dropout of kept items matches people's coarse accuracy as well as finer schemes (Leong, Tomlin & Linzen 2026, arXiv 2610.24232); the rate is free, for bracketing (try 0 and 0.25) |
| `--seed` | 1 | which notes fade |
| `--look-ms` | 1000 ms | a saccade of about 230 ms and a few fixations of about 250 ms (Card, Moran & Newell 1983) |
| `--wpm` | 238 words a minute | silent reading of non-fiction (Brysbaert 2019) |
| `--keep` | 2 observations | "the last one or two" |
| `--page-lines` | 20 lines a manual page | a printed page of the sheet |
| `--max-steps` | 150 actions | the owner's actions on the FM-1, as `grade.py` counts them (its looks, reads, manual reads and questions are turns, not actions; a session's turns are held to 3 times its actions); the attentive runs took up to 136 actions, so a bounded owner gets at least their room |
| `--timeout` | `--max-steps` × 3 minutes (7.5 hours) | a safety net only: an action takes about 2 turns and a turn about 35 s (two model calls and a replay), so a clock in minutes would end bounded runs early and bias them towards failure |
| `--budget` | `--max-steps` × USD 0.10 (15) | likewise: a turn, Sonnet and its note, costs about USD 0.038, about 2 an action; the attentive owner's USD 5 would end a bounded run near 65 actions |

`--encode-model` (Haiku) runs the notebook and the coach. `--max-steps` ends a session that neither reaches the goal nor gives up; the budget and the clock only stop one that runs away. A bounded session adds `bounded.jsonl` (each step's thought, notes and faded notes), `calls.jsonl` (every model call), `bounded-params.json` and a `look-N.png` for each look, and each `log.jsonl` line carries its `glance` and what was `seen`. A bounded owner brackets how much the FM-1's teaching depends on attention and memory. It does not predict a person: bounded simulators match people's overall accuracy and their repetition effects, but not which items people find hard, since people misremember where models forget (Leong, Tomlin & Linzen).

## Hearing how busy it is

Owner ruling, 2026-12-14: a person hears at once that a groove got busier. Each hearing the owner is told says roughly how many hits (a drum track) or notes (any other track) a bar the sequence plays, and whether that is more, fewer or the same as the last time the owner heard it, with the earlier figure: "How busy it is: about 20 hits a bar (CL HAT 16, KICK 2, SNARE 2), busier than before (12)." The hearings are what goes on around after an action and what a `listen` hears. Playing keys and play along don't say it.

- **What is counted** is what sounded: the notes the engine's tracks started in the window (`fm1_sim` writes them as `hits:`, from the engine's own key events). A muted track or drum row, or a trig condition that fails, adds nothing. Each hit of a ratchet counts. The pattern's data, which the owner can't hear, is never read.
- **Over a span a loop repeats in.** The hits are counted over a bar's worth of whole beats (or several), from the first beat heard whole; else over a whole half bar, between its bar's half-bar lines; else over the whole beats heard. So a one-bar loop counts the same whatever moment the window starts, and a groove that repeats each half bar does too. The count is then scaled to a bar of the meter at its tempo, so it always says "about". A count from less than a bar says what it came from ("from the half bar you heard whole"). Less than half a bar of whole beats is too short to tell, and it says so. What goes on around lasts 2 s, about one bar at 120 bpm.
- **One figure per track** when several tracks play, each named. A drum track's figure also gives each drum's share.
- **Compared with what the owner was told before**, per track: the same when the rounded figures match; about the same when they differ by less than one hit, or by less than 11 % (adults' number sense tells apart counts about 11 % apart: Halberda & Feigenson 2008); else busier or sparser. A hearing that was never shown to the owner (the 2 s after a `listen`, or a step whose output it never saw) does not count as heard. Silence says nothing about how busy it is and changes nothing: the next hearing is compared with the last one that had a figure. A new session starts with nothing heard.

## The reading model

Owner ruling, 2026-12-14: the effort to learn a control from a screen is counted line by line, and information reached only by scrolling costs much more than information already on screen. The static study (`static/analyze.py`, `EFFORT`) measures it as a **learning effort**: for a row on a page, the cheapest way to a screen that explains it,

`effort = ACTION × (actions to open it + scroll actions) + lines read above the fold + BELOW × lines read below the fold + SCROLL × scroll actions`

- Lines are read from the top of what is shown, in its reading order, down to and including the explaining line: the page's lines as drawn (the hint line is the last), the quick start's title and rows, SEQ's sidebar (one hold action, then its title and rows; #1932), the controls sheet's tab line and rows (8 rows on one screen), the GUIDE's bar and lines to the end of the idea's section (12 on one screen).
- ACTION = 2 line-reads: a deliberate press or click (the keystroke-level model, Card, Moran & Newell 1980: a mental preparation and a press, about 1.6 s) against reading a short line.
- BELOW = 3.4: a line below the first screenful is about 3.4 times less likely to be read (NN/g eyetracking, Fessenden, "Scrolling and Attention", 2018: 57 % of viewing time on the first screenful, 17 % on the second; 80 % above the fold in Nielsen's 2010 study).
- SCROLL = 3.4 per scroll action, on top of its action.
- The alternative "no fold penalty" (BELOW 1, SCROLL 0) shows how much of a ranking the fold decides; the static page reports both.

The bounded owner's `read` and its manual paging must follow the same model at its next change (`bounded.py` is unchanged while the bounded batch is paused):

- `read` gives a screen's lines from the top in reading order, and each line given costs 1 against the turn's reading allowance; a line the owner reaches only by scrolling (a sheet row past the eighth, a GUIDE line past the twelfth) costs BELOW, and each scroll costs an action plus SCROLL.
- The printed manual's first page is the first screenful: its lines cost 1 each; every further page is a scroll, and its lines cost BELOW each. A search's result lines cost 1 each, but opening a page it names costs as paging there.
- Measures that report reading (exposure to use, the coach's lines) count it in the same units, so a bounded run, an attentive run and the static study compare on one scale.

## Known gaps

Owner ruling, 2026-12-13: once a flaw in how the FM-1 conveys a control or a behaviour is clearly established, runs that need it get the information, so they stop relearning it. Each entry of `known_gaps.json` names the row of the controls table (or the behaviour), the conditions it is established in (attentive with the manual, attentive without it, bounded), the sessions that showed it, and the tip. `run.py` gives a run the tips whose condition matches its own and whose row its goal's reference route uses (or whose goals name the goal); `--no-tips` gives none. The tips go into the owner's instructions, so they never fade, for the bounded owner too: they are outside its notebook. `run.json` and `summary.json` list them, and `measures.py` marks the rows they name and leaves them out of exposure to use and first action right. `gaps.py GOAL CONDITION` prints what a run would get. `run.json` also records the commit the simulator was built from.

## The measures

`grade.py` writes `measures.json` beside `grade.json` (a summary goes into both `grade.json` and `summary.json`), and the viewer shows it:

- **The row each action triggered.** The simulator judges it by the row's own effect, the check `panel_test` makes of every row (`firmware/test/controls_effect.h`), never from the owner's words: STATE.json's `rows`.
- **Exposure to use.** For each row the owner used, or the reference route needs: when it was first shown and how, how many actions later the owner first used it, and how often it was shown (glanced, looked, on screen) or read (read, manual, coach) before. A bounded owner was shown what it perceived; an attentive owner was shown every line of every screen, and the whole manual at the start.
- **First action right, per sub-goal.** The sub-goals are the steps of the reference route in `static/walkthrough.json`. For each, the measure asks whether the owner's first action after the previous sub-goal was the right row. Holding the button that starts the right gesture counts. A sub-goal the owner never reached is skipped, since it may have taken another way, and the next is looked for from the same point; the first of a run of them is where it got `stuck`.
- **Secondary measures**: false success (the owner said it reached the goal, the grader says not), destructive fallback (actions whose row clears or deletes work), and lostness (Smith 1996, over the screens the simulator reports in STATE.json's `screens`; below 0.4 is not lost, above 0.5 is lost).
- **From the judge**: each missed or partial forecast's learnability kind (task flow, awareness, locating, understanding, transition) and the first cognitive-walkthrough question it failed (Wharton, Rieman, Lewis & Polson 1994: A, B, C or D).

## The goals

`patch`, `preset`, `layer`, `tempo` and `rowboat` are the first goals. `layer` can't be reached on 1.43: no factory patch has two instruments to layer.

The sequencer goals say what a musician would set out to do, and the owner picks the way: a beat (`beat`, `house`, `rolls`), playing live with it (`jam`, `fill`, `breakdown`), songs (`arrange`, `skip`), keeping a groove (`keepsafe`) and, on the synth's piano roll, fixing and recording (`fixnote`, `tighten`, `octave`, `overdub`, `countin`, `chorus`).

## What it can't tell you

The simulator has no USB, no editor link and no MIDI clock. Its owner plays in time only through play along: it comes in on the next bar line it can hear (of the music, or of a count-in) or at once when it hears no beat (nothing plays, or the transport runs silent: an empty pattern, muted rows, a cancelled count-in's clicks), and each press and release lands about ±10 ms off (at most 25), with a fumble of 40 to 70 ms one time in 20, the same on every replay. Play along reads the engine's clock only to know when that heard bar line falls, never what a track holds; the notes go in as key presses, and the firmware records them as it records a hand. Its clock runs about 8 % slow against the audio: a `wait 1000` renders 48,000 samples, which the FM-1 plays in 1.09 s; the WAV files play at the FM-1's own speed and pitch. The drum kits start with an empty sequencer, and nothing is saved between sessions. "Listen" reports silence or sound, whether two or more sounds play at once (read from which devices are armed, not from the audio), and the notes a sequence plays. It assumes a perfect ear and names drum hits as notes. An agent reads every word and never tires or misclicks, so a run shows whether the information is on the FM-1 and can be found. It doesn't show whether a person on stage would find it in time.
