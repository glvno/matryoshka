# The naive-owner test

Measures how well the FM-1 teaches itself ([D-134](../../docs/ledger/releases.md#D-134)). An agent that plays a new owner tries to reach a goal on a simulated FM-1, with nothing but the screen, the panel and its ears. It writes down a forecast before every action. A grader then checks whether it reached the goal, and a judge checks which forecasts came true.

## The parts

- `firmware/test/fm1_sim.c`: the firmware's panel, screen and engine code, built for the Mac. Each run replays a list of actions from power-on: the bank's first patch, with the quick start card showing, and an empty pattern store. It writes the screen, the screen once any message has gone, a state file for the grader, what was heard, and (with `FM1_SIM_WAV`) the sound of the last action as a WAV file at the FM-1's rate, 44,118 Hz. Every action takes at least 50 ms, with the engine running, before the next one: no hand is faster.
- `server.py`: the FM-1 as tools for the agent: look, press, hold, release, turn, play keys (one or a chord, by number or by note such as C4), hold keys, release keys, play along (a phrase in time with the music), wait, listen, done. Every action needs a forecast (`expect`). It returns the screen as an image, never as text, with what a person in the room would notice besides: the panel's lights (from the firmware's LED state: PLAY red when stopped, green and breathing when running; lit, breathing and dimly glowing buttons; the keys' lights) and what can be heard going on in the next two seconds (silence, sound, a tail dying away, the notes a sequence plays and whether its timing is even, swung or loose). It refuses an action the panel doesn't have (a button that isn't there) without acting. It uses only Python's standard library.
- `fm1-naive-owner.md`: the agent's definition: how a real owner behaves, its senses, and its tools (only those of `server.py`). It runs on the newest Haiku. The owner has the printed controls sheet (`manual.ts` makes it from `web/src/controls.ts`: the sheet the FM-1 shows with OCT- + OCT+, and the README's list of controls); `run.py --no-manual` takes it away, for the self-teaching test.
- `goals.py`: the goals, each as the owner is told it, and the FM-1 it starts on: power-on, or a prepared FM-1 (a prefix of actions replayed first; the owner sees only the screen it leaves). `goals.py` lists them; `goals.py GOAL` prints one.
- `grade.py`: checks a goal from the session replayed, by its musical result whatever route the owner took: what plays over the whole loop it built (a pattern, or a song's entries with their repeats, with the notes' trig conditions), and the state file's trace of what happened on the way.
- `selftest.py`: proves every check without an agent: for each goal, scripted actions that reach it by different routes, and actions that don't.
- `judge.md`: the instructions for a judge agent that scores the forecasts.
- `run.py`: one session from start to summary: the owner agent, then the grader and the judge.
- `watch.py`: a page that shows a session live, newest action first: each screen with the owner's reasoning and thinking before it (from `transcript.jsonl`) and its forecast, and what each action sounded like.

## Running it

1. `tools/fm1_sim/build.sh` (again after any firmware change), then `tools/fm1_sim/selftest.py`.
2. `tools/fm1_sim/watch.py` for the live view: http://localhost:8765/. Press **listen live** to hear each action's sound as it arrives (a browser plays sound only after a tap). `?s=NAME` shows an older session.
3. `tools/fm1_sim/run.py GOAL`, for example `run.py tempo`. It runs Claude Code (`claude -p`) as the owner, on Haiku unless `--model` names another, in an empty folder outside the checkout so the owner never reads the repository's notes. Then it grades the session and runs the judge (`--judge-model`, Sonnet by default; `--no-judge` skips it). The owner's thinking is kept as text (the `showThinkingSummaries` setting; without it only a signature is kept). Everything lands in `build/fm1_sim/sessions/<time>-<goal>-<model>/`: `goal.txt`, `transcript.jsonl`, `grade.json`, `judge.json` and `summary.json`, which names the models used.

Run one owner at a time: the viewer shows the newest session.

To start the agent from a Claude Code conversation instead: `tools/fm1_sim/install-agent.sh` installs it, `printf <label> > build/fm1_sim/NEW_SESSION` (and the prefix's actions in `build/fm1_sim/NEW_SESSION_PREFIX`) starts a fresh session at the next action, and `tools/fm1_sim/grade.py GOAL build/fm1_sim/sessions/latest` grades it. Claude Code shares one `server.py` between every copy of the agent, so two at once press buttons on the same FM-1.

## The goals

`patch`, `preset`, `layer`, `tempo` and `rowboat` are the first goals. `layer` can't be reached on 1.43: no factory patch has two instruments to layer.

The sequencer goals say what a musician would set out to do, and the owner picks the way: a beat (`beat`, `house`, `rolls`), playing live with it (`jam`, `fill`, `breakdown`), songs (`arrange`, `skip`), keeping a groove (`keepsafe`) and, on the synth's piano roll, fixing and recording (`fixnote`, `tighten`, `octave`, `overdub`, `countin`, `chorus`).

## What it can't tell you

The simulator has no USB, no editor link and no MIDI clock. Its owner plays in time only through play along: it comes in on the next bar line it can hear (of the music, or of a count-in) or at once when it hears no beat (nothing plays, or the transport runs silent: an empty pattern, muted rows, a cancelled count-in's clicks), and each press and release lands about ±10 ms off (at most 25), with a fumble of 40 to 70 ms one time in 20, the same on every replay. Play along reads the engine's clock only to know when that heard bar line falls, never what a track holds; the notes go in as key presses, and the firmware records them as it records a hand. Its clock runs about 8 % slow against the audio: a `wait 1000` renders 48,000 samples, which the FM-1 plays in 1.09 s; the WAV files play at the FM-1's own speed and pitch. The drum kits start with an empty sequencer, and nothing is saved between sessions. "Listen" reports silence or sound, whether two or more sounds play at once (read from which devices are armed, not from the audio), and the notes a sequence plays. It assumes a perfect ear and names drum hits as notes. An agent reads every word and never tires or misclicks, so a run shows whether the information is on the FM-1 and can be found. It doesn't show whether a person on stage would find it in time.
