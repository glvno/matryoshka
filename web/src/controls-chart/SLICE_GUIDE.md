# MODERN as a statechart: how to add a slice

MODERN's controls are modelled as a statechart. A build-time checker proves properties of the chart ([D-1964](../../../docs/ledger/device-ui.md#D-1964)). An
agreement run drives the firmware through every transition the chart enumerates and compares the result
([D-1966](../../../docs/ledger/device-ui.md#D-1966)). The chart is checked slice by slice. A slice is one page or mode of MODERN, as listed on the plan page
(build/design/triage/controls-data/rebuild): S1 STEPS, S2 TRACKS, S3 DEVICE, S4 SONG, S5 STEP RECORD, S6 LIVE TAKE,
S7 MENU and GLO, S8 cards, sandbox and palette. This guide is for whoever writes the next slice.

## The files

| file | what it is |
|---|---|
| `format.ts` | The chart format: regions, states, rules, guards, timers, effects, exits. `compile` and `step` run a chart. |
| `check.ts` | The checker. It proves determinism, no dead ends, escape (the help sheet and home), reach, and that every destructive effect fires only from its confirm state. |
| `agree.ts` | `replayPlan` builds the tree of playable transitions. `comparison` checks the firmware's state after each one. |
| `join.ts` | Follows each exit to its destination. Checks each page again whenever it gains a new starting state. |
| `modern-bindings.ts` | MODERN's binding rows, the source of the firmware's 6-byte rows. `rows.test.ts` proves those rows byte for byte against `firmware/src/controls.h`. |
| `bindings.ts` | The translator. It writes the rows out as chart rules, one guard per row per event. |
| `modern/common.ts` | The states every slice shares, including held controls, locks, the help sheet, playback, the PLAY + FX fill and ARP's performance controls. |
| `modern/fires.ts` | What an effect does beyond its row: marks, eats, the knobs an every-pass row acts on. |
| `modern/compose.ts` | The slice contract (below) and `compose`, which builds a chart from the machine, the translated rows and the slices. |
| `modern/slices/*.ts` | One file per slice: `steps.ts` is S1, `tracks.ts` is S2, `device.ts` is S3, `song.ts` is S4, `steprec.ts` is S5, `take.ts` is S6, `menu.ts` is S7, `cards.ts` is S8. |
| `modern/modern.ts` | The charts by name, the button groups, the fixtures, and each chart's agreement runs. |
| `firmware/test/statechart_agree.c` | The firmware side of the agreement run: the host panel core, fixtures by name, one `O` line of state per event and `F` lines for the fixture's data. |

## The slice contract (`compose.ts`)

A slice is a `Slice` object:

- **`pages`**: the states it adds to the machine's `page` region, each with the binding page class its rows
  use (`seq`, `env`, `device`, `song`, `menu`).
- **`regions`**: its own state, such as S1's held step, the clear's question, a drum row's key and the lock view. A
  slice's rules may read:
  - the machine's regions;
  - what the rows did: `#fires:<table>.<fire>@<event>`, `#marks:<BUTTON>@<event>`, `#taken@<event>`,
    `#reaches:<table>.<fire>@<event>`.

  They must never read another slice's regions.

  A region that nothing reads (no guard, def, rest or home names its states, and its rules fire no effect, leave or
  set another region) is left out of the checker's proofs (`withoutObservers` in `format.ts`). The agreement run still
  follows it: S4's `edit`, what the run still knows of the fixture's data, and a page of knobs no rule of the chart reads
  (the machine's `layPg` where K4 is not in the chart, S2's `dfPg`). It costs the proofs nothing.
- **`defs`**: what the rest of the chart asks of the slice, each saying when it holds on the slice's own pages:
  - `cond.<name>`: a `BIND_CONDITIONS` condition that its state decides (`hand`, `step_on`, `oct_banks` ...);
  - `hasLayer:<BUTTON>`: that button's held layer shows here (`controls.h` HL_START for the page's help state);
  - `slice.keys@down <key>`: the page takes the key (it plays no note);
  - `slice.takes@turn <knob>`: the page takes the turn before the knobs' table (S3: learn mode's K1..K4);
  - `slice.masks@<event>`: the page takes a button's edge before the buttons' table (S8: sandbox mode's buttons, which go out
    as MIDI);
  - `slice.asks@up <key>`: a key let go opens SAVE CHANGES? (S8: a palette key tapped with the patch edited);
  - `sem.*`: facts that `fires.ts` reads (`sem.rowKey` ...).

  When several slices give a def of the same name, `compose` ORs them together. A def that no slice gives is false.
- **`exits`**: every fire that leaves one of its pages. Each fire maps to `{ slice, entry }`, or to a list of
  `{ if, exit }` when the target depends on state (S1: REC tapped goes to S5 when stopped and to S6 when running). A
  fire can also map to a name such as `'pattern'` or `'new patch'` when the chart does not model the data it reaches.
  - If the target slice is in the chart, the exit becomes an entry: the `page` region and the target's regions are set
    to `entries[entry]`, and the leaving slice's regions to its `leave`.
  - If the target slice is not in the chart, the chart ends at the exit, and the checker counts the exit as leaving.
  - An entry with no `page` is an overlay: the page and its slice stay, and only the entry's regions are set (S8's
    `palette`: a palette key held over any page).
- **`quiet`**: the slice's part of rest (nothing pending).
- **`conds`**: the data conditions (`@name`) it reads. The fixture's `env` sets them.
- **`home`** (optional): where HOME taps lead, on the slice that has it (S3's device page with no list). A chart
  without it checks escape through the exit `S3:home`.
- **`starts`** (optional): more states the slice starts in, for an entry from a slice not written yet (S3: learn mode,
  which the menu's LEARN row turns on). The join check replaces them with the real entries.
- **`learn`** (optional): learn mode can be on here. The machine then has its `learn` region, which outlives the page.

The machine's state crosses every exit unchanged: the held set, marks, lock, cards, transport and fill.

When adding a page, distinguish playback from editing. With PLAY held, B1 changes a mute and W1 changes a solo.
They address track 1 even on SONG and during recording. Only a drum grid redirects both to rows.
Releasing PLAY after either key must not start or stop playback. On SONG it is SEQ that takes B1 for song 1
and W1 for a cue. SEL with W1 selects an entry instead. On STEPS check SEL with B1 on both grids:
it must neither play a note nor change pitch or solo. On a device page test both cases for SEL with B1:
a choice of instruments for the keyboard and no choice ([D-2080](../../../docs/ledger/device-ui.md#D-2080), Decided).
A held ARP shows controls over the page, not an exit to another page.

## Adding a slice

1. Read the firmware for the page: `panel.c` (`bind_fire`, `panel_edges`, `panel_encoders`, `panel_key`), the page's
   own `*_ui.c`, and `held_ui.c` for its layers.
2. Write `modern/slices/<name>.ts`, returning a `Slice`:
   - Model only what the rows do not already say.
   - Give every condition its state decides as a `cond.*` def.
   - Give an exit for every fire that leaves its pages.
3. If an effect marks or eats something itself, add it to `fires.ts`. If the machine is missing a state that crosses
   pages, add it to `common.ts`; that is a change to the machine, so say so in the PR.
4. In `modern/modern.ts`:
   - add the slice to `SLICES`;
   - name its fixtures in `RUNS`;
   - add new fixtures to `FIXTURES` and to `statechart_agree.c` (`FIXTURES[]`: a `ct_enter` state and variant from
     `panel_test.c`, transport running, quick start).
   - If the fixture's data matters, print it as an `F` line in `setup()` and list what the chart assumes in
     `modernAgree` (`facts`). The run then stops when a fixture does not match.
5. Run the checker and the agreement run (below) until both report 0. Then join the slice with its neighbours:
   `CHARTS['S1+S2']` shows the pattern.

## Running the checks (in `web/`)

Start with `npm run chart-quick`. It prepares the panel fixtures and replays the input sequences that
previously disagreed with the firmware. To check one starting point, run
`npm run chart-quick -- --chart S1/keys --fixture steps-drum`. If there is no saved sequence for your
choice, it tries each possible first input instead. A pass covers just those inputs, not the whole chart.

For a broader check, choose how many controls can be held at once with `--held`:

```sh
npm run chart-check -- --chart S1 --held 3          # the proofs; --chart S1/play, S2/tempo, S1+S2 ..; --broken: the checker's own test
npm run chart-check -- --independence --chart S1+S2 # which button groups' proofs compose (below)
npm run chart-agree -- --chart S1 --held 2          # the agreement run from the chart's first fixture
npm run chart-agree -- --chart S1 --fixture steps-roll --held 2
npx vitest run src/controls-chart                    # the rows' bytes, the checker on mini and the spike chart, the broken copies
```

If you skipped `chart-quick`, prepare the panel fixtures before `chart-agree`:
`npx vite-node scripts/golden.ts --panel-fixtures`. Prepare them again if their data changes.
To see all starting points for a chart, run `npx vite-node scripts/controls-chart/list-runs.ts -- S1`.
For a large run, `--part 2/6` replays the second of six parts. Run all six on the same revision and fixture
to cover the whole tree. Each part reports the whole tree's size but counts only the transitions it tests.
Use `--shards 4` to divide a part among four processes on one machine.

For pull requests that touch the controls, run `npm run chart-quick -- --representative` in `web/`.
It replays earlier failures and tries every available first input from each starting point.
Run `sh tools/panel_test.sh` from the repository root for the panel tests.

For a frozen release candidate, choose `rc` in the controls workflow and supply its full commit hash.
It checks the hash, runs the pull request checks above and verifies the proof record below.
Only choose `exhaustive` to run every chart from scratch with up to three controls held.
That run is optional. It does not block a release or run automatically.

Before exporting changed controls, run `npm run chart-join -- --stamp`. It checks every button group with
ASK TO SAVE both on and off. Commit `proof.json` with the chart. To divide the work, run one command per
group and setting, for example `npm run chart-join -- --group core --setting 0 --json ../build/join-core-0.json`.
Use `0` for on and `1` for off. Combine all results with `npm run chart-join -- --combine ../build/join-*.json --stamp`.
Missing, duplicate or stale results cannot produce a record. `npm run chart-join -- --verify` checks that the
record is current and lists no problems.

For large charts use `npm run chart-check -- --chart S1/keys --held 3 --symbolic`. It follows sets of
states together instead of storing a list of every transition. The join uses this method by default.
The same data condition keeps its value until the event and all its automatic follow-on rules finish.
The firmware comparison still plays individual gestures.
For STEPS and TRACKS together, use `npm run chart-check -- --chart 'S1+S2/*' --held 3 --symbolic`.
This checks each button group separately, then lists what none of them can reach on those two pages.
For example, erasing automation needs a live take, which this pair does not include.
The full join must reach every rule across all pages, groups and settings.

Button groups: a chart with all fourteen buttons is too large to prove (S1 alone at 2 held is over 3 million
configurations). Each chart therefore has the core buttons (SEQ REC SEL HOME ENV OCT- OCT+) and one group:

| group | buttons |
|---|---|
| `core` | the core only |
| `play` | PLAY, FX, ARP |
| `tempo` | GLO, PLAY, ARP |
| `layers` | FX, LFO, EDIT, GLO, SAVE, ARP |
| `keys` | FX, LFO, GLO, SAVE, ARP, PLAY |
| `verbs` | SAVE, PLAY |
| `history` | EDIT, PLAY, FX, SAVE |

Group charts have the keys W1, W2, B1 and the knobs SELECT, ALGO, K2 and PRESET. K2 stands for the other knobs when they have the same job.
The `tempo` charts also have K4 for ONCE on GLO's second page. A slice whose knobs differ names them in `SLICE_KNOBS` (`modern.ts`).
SONG checks all four, including SHIFT and TIMES separately. The
menu's charts (S7) have all four: on each page of settings every knob turns another row, and K1, K2 and K4 arm a row
that takes GLO's 2 s hold. The checker
counts a locked layer as one held control (`Region.latch`). A slice alone is `partial`: anything it cannot reach
without another slice (the ring on STEPS, a row's other pages) is listed but is not a failure. The joined chart
answers for those.

What a button does with another group's button held is outside every group's proof. The independence check
(`independence.ts`, `--independence`) reads the rules of the chart with all fourteen buttons, explores nothing, and
lists each pair of buttons from different groups that one rule depends on together (its trigger, its guard, a region
one of them owns or a state only one of them reaches). A guard that treats the button as it treats a core button
(every other button up) is no dependence. It ends with the sets of buttons that would have to be proved together for
the group proofs to compose.

## Reading a difference

The agreement run prints each kind of difference once, with the first path that shows it, the model's
configuration before and after, and the effects. Only the first difference on a path counts; what follows it
differs because of it. Each difference is either a model bug or a firmware bug:

- **Model bug**: the chart says something the firmware never meant. Read the firmware code the rule cites, fix the
  slice or machine, and run again.
- **Firmware bug**: the firmware does something the owner's rules (the ledger, the controls sheet) say it must
  not, or the checker rejects what the firmware does (a dead end, a destructive effect without its question). Name
  it and fix it in its own PR, never inside the chart PR:
  1. Branch off `controls-redesign`.
  2. Add a host test that fails before the fix and passes after it (a suite in `firmware/test`, hooked into
     `panel_test.c`).
  3. Fix the firmware and add a CHANGELOG line.
  4. Run `panel_test` and the slice's agreement run.
  5. Put the build on rig A, then on GAUZE: `build/gauze-fast/push.sh <worktree> --then-gauze`. Check that no other
     push is running first: `pgrep -fl gauze-fast/push.sh`.
  6. Merge on green.

  After the fix lands, the chart models the fixed behaviour.

A binding row that never fires in the joined chart is dead: remove it in its own PR ([D-1964](../../../docs/ledger/device-ui.md#D-1964)). A row that only
another row before it ever pre-empts is shadowed: list it for the owner and leave it unchanged.
