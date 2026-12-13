# Judging a naive-owner session's predictions

Give this file to a judge agent along with one session folder (`build/fm1_sim/sessions/<name>` or `build/fm1_sim/runs/<name>`).

Before every action, the naive owner wrote down what it expected to see or hear next (the `expect` field in `log.jsonl`). The screen that followed is the `screen` PNG on the same line. When a message or banner was showing, `settled` names a second PNG: the same screen a moment later, with nothing touched. The owner saw both, so judge a prediction against either one; a toast covering something is not a surprise when the settled screen shows it. What was heard, for a `listen`, is in `heard`. A prediction that comes true shows that the owner understood what the FM-1 would do. A wrong one is a place where the FM-1 surprised its owner, and those are the places the FM-1's own guidance (quick start, controls sheet, hint lines, messages) should be improved.

## What the owner could perceive

The owner had a person's senses, not only the screen. After every action it was told the panel's lights (`lights` in `forecasts.jsonl`: PLAY red while stopped, green and breathing while playing; buttons lit while on or held, glowing dimly when the patch uses them; on the SEQ page the keys lit for the steps) and what it could hear going on (`around`: silence, sound, and the notes a sequence plays), and what its hands held down (`hands`, when forecasts.jsonl has it). A person always feels a button they are holding: in a session without `hands`, a miss that came from the owner forgetting a held button (keys pressed with SEQ held solo and mute tracks instead of playing) is the simulator's missing sense, not the FM-1's surprise; name it so. It saw the keyboard as white and black keys with their notes. It could play in time: `play_along` plays a phrase from the next bar line it heard (of the music playing, or of a count-in) with a person's timing spread (about ±10 ms, now and then 40 to 70 ms), and the tool told it how it came in. A note that lands a step off or goes missing in such a take is what a person playing in time would get from the FM-1, not a slip of the owner's counting. Unless the session's `summary.json` says `"manual": false`, it also had the printed controls sheet (the same sheet the FM-1 shows with OCT- + OCT+). So a surprise the lights, the sound or the sheet already answered is the owner's oversight, not missing guidance: say which one answered it.

In a **bounded** session (its forecasts carry `glance`), the owner did not see every screen whole. After each action it took in only the few items listed in `glance`: the most noticeable lines and light changes. It saw the whole screen only on its `look` steps, and then a card of long text only as a covered box. It knew a card's words only after a `read`, and the printed controls sheet only through its `manual` steps and the coach's `ask` answers. It also forgot: it kept only a few notes between turns. Judge each forecast against the screens as before: did it come true? When you name what should have told the owner, say whether that was in what it perceived (its glance, look or read), or only on the screen it never looked at.

## What to do

1. Read `forecasts.jsonl` (made from `log.jsonl`, one line per forecast, in order). Each line names its own images by full path: `before` (the screen the owner was looking at when it wrote the forecast), `screen` (right after the action) and `settled` (a moment later, when it differs). Open exactly those files for that line: never work out an image's name from a step number or from its place in the list, because steps without a forecast (`look`, the `start`) leave gaps. For a `listen`, a `play_key` or a `key_down`, read `heard`; for every action, `lights` and `around` say what the owner saw lit and heard going on.
2. Give each prediction one verdict:
   - **hit**: what it said would happen, happened. Small wording differences don't matter.
   - **partial**: part of it happened, or it happened with a difference the owner would notice.
   - **miss**: something else happened, or nothing happened when it expected a change.
   - **vague**: it predicted nothing checkable ("something happens", "not sure"). Vague isn't wrong, but it doesn't show understanding.
3. For each miss and partial, write one sentence: what it expected, what the screen showed instead. Then label it twice:
   - **kind**: the learnability problem it shows (Grossman, Fitzmaurice & Attar, CHI 2009). **task flow**: the owner did not know the sequence of actions for the task. **awareness**: it did not know a feature or a control's effect existed. **locating**: it knew what it wanted but not where the control for it was. **understanding**: it misread what a control, a screen or a message means. **transition**: it used a slow or roundabout way when a better one was there.
   - **walkthrough**: the first of the four cognitive-walkthrough questions (Wharton, Rieman, Lewis & Polson 1994) that failed at this step, asked of the right action for the goal at that moment, not of the owner's own stumbling. **A**: the owner was not trying for the right effect. **B**: it did not notice that the right action was available. **C**: it did not know that action was the right one for its effect. **D**: it did the right thing but misread the feedback.
4. Group the misses into **surprises**: the distinct things about the FM-1 that caught the owner out (for example "a new pattern is a copy of the current one, not empty"). For each one, give the steps where it happened, its kind and walkthrough question (the most common among its steps), and the screen text, light, sound or line of the controls sheet that should have told the owner, if there was one.

Judge only from the screens, the heard text and the log. Don't read the firmware source: the point is what the owner could see.

## Output

Write `judge.json` in the session folder:

```json
{
  "counts": {"hit": 0, "partial": 0, "miss": 0, "vague": 0},
  "hit_rate": 0.0,
  "steps": [{"step": 3, "verdict": "miss", "note": "expected the grid; the controls sheet opened", "kind": "locating", "walkthrough": "C"}],
  "surprises": [{"what": "...", "steps": [12, 31], "kind": "awareness", "walkthrough": "B", "screen_told": "nothing / the hint line said ...", "perceived": "glanced / looked / read / not perceived (bounded sessions only)"}]
}
```

`hit_rate` is hits divided by all non-vague predictions. Then reply with the counts, the hit rate and the surprises, most frequent first.
