// SPDX-License-Identifier: GPL-3.0-only
// Writes firmware/src/defs.h (module definitions for the C engine), firmware/src/presets.h (the factory content as C
// tables, for the host tests and tools), the factory content's two images (#915): firmware/src/factory_tier.h (the
// fallback patch and the firmware tier, compiled in) and the factory region's (web/public/firmware/matryoshka-factory.bin,
// its manifest web/public/firmware/factory-sets.json, and firmware/test/factory_region.h for the host tests),
// firmware/src/controls.h and the README's list of controls (the FM-1's controls, src/controls.ts), firmware/src/aot_gen.h
// (the factory assemblies the FM-1 runs compiled, scripts/gen-aot.ts), firmware/test/choice_names.h (every choice
// parameter's names, for panel_test.c).
// Run from web/: npx vite-node scripts/export-defs.ts
import { PACK_FRAC } from '../src/pack';
import { existsSync, readdirSync, readFileSync, writeFileSync } from 'node:fs';
import { ADSR_LONG, ANALOG_CURVE, ANALOG_DIP, ANALOG_DIP_S, ANALOG_PWO, ANALOG_SKEW, ANALOG_TOL, ASSIGN_MODES, DEFS, ESP_ATTACK, FILTER_OSC_CLIP, FILTER_OSC_FROM, FILTER_OSC_GAIN, FILTER_OSC_K, FILTER_OSC_SEED, FILTER_DRIVE_KNEE, FILTER_DRIVE_TOP, DIODE_W180, DIODE_KCRIT, ESP_CLIP, ESP_FLOOR, ESP_GLIDE_SHIFT, ESP_MAX_PERIOD, ESP_MIN_PERIOD, ESP_PEAK_SHIFT, ESP_RELEASE, DELAY_DIVS, DELAY_CLK_PPQN, DELAY_LENGTH_MAX, DELAY_REACH_MAX, DELAY_RATES, DELAY_TAIL, delayAaCoefs, DEVICE_SR, DELAY_TAPE_LP, DELAY_TAPE_HP, delayTapePole, DELAY_WOW_HZ, DELAY_FLUTTER_HZ, DELAY_WOW_MS, DELAY_FLUTTER_MS, turnInc, delayDepth8, DELAY_HEADS, DELAY_HEAD_MASK, DELAY_HEAD_GAIN, DELAY_LENGTH_MIN, DELAY_NOTES, DELAY_SYNC_TOP, DELAY_SWELL_DEN, DELAY_SWELL_NUM, LEGATO_MODES, LFO_MULTS, LFO_RANGE_K, LFO_TEMPO, RATIO_OCT, RATIO_DETUNE_OCT, PRIORITIES, RANGE_T_MAX, SHREG_FLIP_SEED, SHREG_PAT_SEED, SHREG_PAT_ZERO, SHREG_STAGES, TRACK_POLY, METERS, METER_DEFAULT, CLICK_MS, CLICK_LEVEL_Q16, CLICK_HZ, CLICK_ACCENT_HZ } from '../src/modules';
import { LPG_ATTACK, LPG_CLIP, LPG_RES_K, RIGHT_IN, RIGHT_OUT, SHAPE_DC_LIM, shapeDcA } from '../src/modules';
import { catalogEffectDef, dcEffectForms, EFFECT_CATALOG, effectKind, legacyEffectDef } from '../src/fx-drawer';
import { effectDefinition, EFD1_FLAG_LEGACY, EFD1_FLAG_STEREO_DRY, type EffectDefinition } from '../src/effect-def';
import { EQ_LIM, EQ_SHELF_Q, EQ_SHELF_TOP, EUCLID_RATE_TICKS, EUCLID_STEPS_MAX, LIMIT_AHEAD, LIMIT_CHUNK, LIMIT_KA, NOTE_OUT_CC_VALUE, NOTE_OUT_VEL, STU_DELAY_MAX } from '../src/modules';
import { encodePatch, TYPE_ORDER, toQ16, VERSION, deviceBudget, DEVICE, FORMAT_1_30 } from '../src/patchbin';
import { FLAW_RANGE, MAX_PARTS, NOTE_NAMES, STEP_NOTE, STEP_VEL, STEPS_MAX, thruInput, TRACK_NAME_MAX, trackName, type ParamDef } from '../src/patch';
import { ACCENT_VEL, FLAM_CODE, FLAM_MS, MICRO_MAX, MICRO_STEPS, RATCHET_MAX, TRACK_NOTES_MAX } from '../src/track';
import { CODED_CHOICES, DRUM_MAP_DEFAULT, DRUM_ROWS, RATIOS, SIDE_MSGS, STEPS_HITS } from '../src/modules';
import { MAX_POLY, MAX_POLY_VOICES } from '../src/poly';
import { FM1_PRESETS } from '../src/presets';
import { FALLBACK_NAME, fallbackPatch } from '../src/fallback';
import { factoryPresets, factoryRackPresets } from '../src/factory-presets';
import { drawerPresetInfo } from '../src/fx-preset-format';
import { compactFactory, factoryEffectMask } from '../src/factory-instrument';
import { assemblyById, rackOf } from '../src/assembly';
import { structureAndRows } from '../src/structure';
import { readmeWithControls } from './controls-h';
import { controlsForImage } from './export-controls';
import { CPU, planCosts } from '../src/cpu';
import { buildRegion, contentVersion, HEADER, imageCopies, KIND_REGION, KIND_TIER, PATCH_REC, readHeader, REGION_SIZE, TIER_SET, type ReleasedCopy } from './factory-region';
import { crc32, fnv32 } from '../src/released-factory';
import { FIRMWARE_TIER, FIRMWARE_TIER_OVERRIDES } from '../src/factory-tiers';
import * as SPK from '../src/speak';
import { aotHeader } from './gen-aot';
import { drawerOlderHeader } from './drawer-older-h';
import patternDefaults from '../src/preset-patterns.json';
import { releasedFactoryHas } from './released-factory-names';
import { packedListC } from './factory-lz';
import { patternCasesHeader } from './pattern-vectors';
import { adpcmCasesHeader } from './adpcm-vectors';
import { helpSection, helpSig, helpSigs, helpText, type HelpText } from './help-section';
import { radioAt, radioSection } from './radio-section';
import { execFileSync } from 'node:child_process';
import { MODERN146 } from '../src/modern146';

// Load the other chart in isolation: its exported bindings, sheet and proof must always agree.
if (MODERN146) throw new Error('Run export-defs without MODERN146 to generate all images');
const modern = controlsForImage();
const modern146: HelpText = JSON.parse(execFileSync(process.execPath,
  [process.argv[1], 'scripts/export-controls.ts'],
  { env: { ...process.env, MODERN146: '1' }, encoding: 'utf8' }));
const FACTORY_PRESETS = [...factoryPresets(), ...factoryRackPresets()];

const up = (s: string): string => s.toUpperCase().replace(/[^A-Z0-9]/g, '_');
const L: string[] = [];
const w = (s = ''): number => L.push(s);

w('/* SPDX-License-Identifier: GPL-3.0-only */');
w('/* Generated by web/scripts/export-defs.ts from web/src/modules.ts. Do not edit. */');
w('#pragma once');
w('#include <stdint.h>');
w();
w(`#define N_TYPES ${TYPE_ORDER.length}`);
w('enum {');
for (const t of TYPE_ORDER) w(`    T_${up(t)},`);
w('};');
w();
for (const t of TYPE_ORDER) {
  const d = DEFS[t];
  w(`/* ${t}: ${d.label} */`);
  d.inputs.forEach((p, i) => w(`#define ${up(t)}_I_${up(p.name)} ${i}`));
  d.outputs.forEach((p, i) => w(`#define ${up(t)}_O_${up(p.name)} ${i}`));
  d.params.forEach((p, i) => w(`#define ${up(t)}_P_${up(p.name)} ${i}`));
  w(`#define ${up(t)}_NIN ${d.inputs.length}`);
  w(`#define ${up(t)}_NOUT ${d.outputs.length}`);
  w(`#define ${up(t)}_NPAR ${d.params.length}`);
  w(`#define ${up(t)}_CVBASE ${d.paramInputs ? d.inputs.findIndex((i) => i.pin === 1) : -1}`);   /* index of p1; p2 follows (ports added later come after them: the Steps module's keys) */
  w(`#define ${up(t)}_NDATA ${d.data ?? 0}`);   /* bytes after the parameters and pins in a record */
  w();
}
{   // stereo mode and the jack pairs (#1141, modules.ts ModuleDef.stereo, RIGHT_IN, RIGHT_OUT): macros, no table bytes
  const of = (pairs: [string, string][]): string => pairs.map(([t, v]) => `(t) == T_${up(t)} ? ${v} : `).join('');
  w(`#define DEF_STEREO(t) (${TYPE_ORDER.filter((t) => DEFS[t].stereo).map((t) => `(t) == T_${up(t)}`).join(' || ')})   /* a type that can run in stereo mode */`);
  w(`#define DEF_EFFECT(t) (${TYPE_ORDER.filter((t) => effectKind(t) !== null).map((t) => `(t) == T_${up(t)}`).join(' || ')})   /* an audio effect type (fx-drawer.ts effectKind): SEL switches a canvas device of one (pages_ui.c fx_sel_effect, D-947) */`);
  w(`#define DEF_RIN(t) (${of(Object.entries(RIGHT_IN).map(([t, r]) => [t, `${up(t)}_I_${up(r)}`]))}-1)   /* the right input of the pair whose left is input 0, -1 none */`);
  w(`#define DEF_ROUT(t) (${of(Object.entries(RIGHT_OUT).map(([t, r]) => [t, `${up(t)}_O_${up(r)}`]))}-1)   /* the right output of the pair whose left is output 0, -1 none */`);
  w();
}
w(`#define DELAY_NDIV ${DELAY_DIVS.length}`);
w(`#define DELAY_CLK_PPQN ${DELAY_CLK_PPQN}`);
w(`#define DELAY_SYNC_TOP ${DELAY_SYNC_TOP}   /* ms: the synced note lengths spread over 1..this (modules.ts) */`);
w(`#define DELAY_LENGTH_MIN ${DELAY_LENGTH_MIN}   /* ms: the Delay's length row (modules.ts; engine.c dly_samples sizes its line) */`);
w(`#define DELAY_LENGTH_MAX ${DELAY_LENGTH_MAX}`);
w(`#define DELAY_REACH_MAX ${DELAY_REACH_MAX}   /* ms: the longest time, the longest length at the lowest rate (#659) */`);
w(`#define DELAY_NRATE ${DELAY_RATES.length}   /* the Delay's rate row (#659): step r keeps every (1 << r)-th sample */`);
w(`#define DELAY_TAIL ${DELAY_TAIL}   /* samples at the line end with a lower rate or Tape on: the filters' state (modules.ts) */`);
/** a C float literal: the single-precision value nearest c, printed to 9 digits (enough to read back the same float) */
const cFloat = (c: number): string => `${Math.fround(c).toPrecision(9)}f`;
w(`/* the low pass in front of a lower rate's line (modules.ts delayAaCoefs at DEVICE_SR), per rate step 1..: two sections, b0 a1 a2 (engine.c dly_aa, float) */`);
w(`static const float DELAY_AA[DELAY_NRATE - 1][6] = {${[2, 4].map((k) => `{${delayAaCoefs(DEVICE_SR, k).flat().map(cFloat).join(', ')}}`).join(', ')}};`);
w(`/* Tape (#660): the loop's one-pole low pass and high pass per rate step (float, at a line written every 1 << r samples), the
 * wow and flutter increments (u32 turns a sample) and depths at the wow row's top (1/256 samples), the heads (bit j: head
 * j + 1 at j + 1 times the time) and 1 / n of n heads (Q16) */`);
w(`static const float DELAY_TAPE_LP[DELAY_NRATE] = {${[1, 2, 4].map((k) => cFloat(delayTapePole(DELAY_TAPE_LP, DEVICE_SR, k))).join(', ')}};`);
w(`static const float DELAY_TAPE_HP[DELAY_NRATE] = {${[1, 2, 4].map((k) => cFloat(delayTapePole(DELAY_TAPE_HP, DEVICE_SR, k))).join(', ')}};`);
w(`#define DELAY_WOW_INC ${turnInc(DELAY_WOW_HZ, DEVICE_SR)}u`);
w(`#define DELAY_FLUTTER_INC ${turnInc(DELAY_FLUTTER_HZ, DEVICE_SR)}u`);
w(`#define DELAY_WOW_D8 ${delayDepth8(DELAY_WOW_MS, DEVICE_SR)}`);
w(`#define DELAY_FLUTTER_D8 ${delayDepth8(DELAY_FLUTTER_MS, DEVICE_SR)}`);
w(`#define DELAY_NHEADS ${DELAY_HEADS.length}`);
w(`static const uint8_t DELAY_HEAD_MASK[DELAY_NHEADS] = {${DELAY_HEAD_MASK.join(', ')}};`);
w(`static const int32_t DELAY_HEAD_GAIN[4] = {${DELAY_HEAD_GAIN.join(', ')}};`);
w(`static const uint8_t DELAY_DIV_NUM[DELAY_NDIV] = {${DELAY_DIVS.map((d) => d.num).join(', ')}};`);
w(`static const uint8_t DELAY_DIV_DEN[DELAY_NDIV] = {${DELAY_DIVS.map((d) => d.den).join(', ')}};`);
w(`static const char *const DELAY_DIV_NAME[DELAY_NDIV] = {${DELAY_DIVS.map((d) => `"${d.name}"`).join(', ')}};`);
w(`#define DELAY_NNOTE ${DELAY_NOTES.length}   /* the synced delay's \`note\` row: 0 = the time knob's length, else this one */`);
w(`static const uint8_t DELAY_NOTE_NUM[DELAY_NNOTE] = {${DELAY_NOTES.map((d) => d.num).join(', ')}};`);
w(`static const uint8_t DELAY_NOTE_DEN[DELAY_NNOTE] = {${DELAY_NOTES.map((d) => d.den).join(', ')}};`);
w(`#define DELAY_SWELL_NUM ${DELAY_SWELL_NUM}   /* swell: the feedback x NUM / DEN */`);
w(`#define DELAY_SWELL_DEN ${DELAY_SWELL_DEN}`);
w(`#define LFO_NMULT ${LFO_MULTS.length}   /* the synced LFO's speeds: its note length x NUM / DEN */`);
w(`static const uint8_t LFO_MULT_NUM[LFO_NMULT] = {${LFO_MULTS.map((d) => d.num).join(', ')}};`);
w(`static const uint8_t LFO_MULT_DEN[LFO_NMULT] = {${LFO_MULTS.map((d) => d.den).join(', ')}};`);
w(`#define LFO_TEMPO ${LFO_TEMPO}   /* the LFO's bpm at its bottom (TEMPO): synced, it runs on the engine's clock (modules.ts) */`);
w(`#define LFO_NRANGE ${LFO_RANGE_K.length}   /* the free LFO's rate ranges: norm, slow (/ 25), fast (x 2), wide (separate rate) */`);
w(`static const int32_t RATIO_OCT[${RATIO_OCT.length}] = {${RATIO_OCT.map(toQ16).join(', ')}};`);
w(`static const int32_t RATIO_DETUNE_OCT[7] = {${RATIO_DETUNE_OCT.map(toQ16).join(', ')}};`);
w(`#define ESP_ATTACK_Q16 ${Math.round(ESP_ATTACK * 65536)}   /* the Follower's envelope: attack and release, s (99 % of a step) */`);
w(`#define ESP_RELEASE_Q16 ${Math.round(ESP_RELEASE * 65536)}`);
w(`#define ESP_FLOOR_Q24 ${Math.round(ESP_FLOOR * (1 << 24))}   /* the band-passed peak below which no crossing counts */`);
w(`#define ESP_MAX_PERIOD ${ESP_MAX_PERIOD}   /* samples: a longer gap starts the period measurement again */`);
w(`#define ESP_MIN_PERIOD ${ESP_MIN_PERIOD}`);
w(`#define ESP_CLIP_Q16 ${ESP_CLIP * 65536}   /* amp is held to +-this (room for the Q24 band-pass states) */`);
w(`#define ESP_PEAK_SHIFT ${ESP_PEAK_SHIFT}   /* the peak hold falls by 1 / 2^this per sample */`);
w(`#define ESP_GLIDE_SHIFT ${ESP_GLIDE_SHIFT}   /* the pitch output glides 1 / 2^this of the way per sample */`);
w(`#define FILTER_OSC_FROM_Q16 ${Math.round(FILTER_OSC_FROM * 65536)}   /* the Multimode filter's self-oscillation (osc on): from this res up */`);
w(`#define FILTER_OSC_K_Q24 ${Math.round(FILTER_OSC_K * (1 << 24))}   /* the damping's fall per unit of res past it */`);
w(`#define FILTER_OSC_GAIN_Q24 ${Math.round(FILTER_OSC_GAIN * (1 << 24))}   /* the damping's growth per unit of res past it, times the band pass squared */`);
w(`#define FILTER_OSC_CLIP_Q20 ${FILTER_OSC_CLIP * (1 << 20)}   /* the band-pass state is held to +-this there */`);
w(`#define FILTER_OSC_SEED_Q20 ${Math.round(FILTER_OSC_SEED * (1 << 20))}   /* the band-pass state a filter at rest starts from */`);
w(`#define FILTER_DRIVE_KNEE_Q20 ${FILTER_DRIVE_KNEE * (1 << 20)}   /* the Multimode filter's drive (#670): the soft clip's knee */`);
w(`#define FILTER_DRIVE_TOP_Q20 ${FILTER_DRIVE_TOP * (1 << 20)}   /* the clip's level drive r |bp| is held to this */`);
w(`#define DIODE_IW180_Q24 ${Math.round((1 << 24) / DIODE_W180)}   /* the Ladder's diode mode (#671): 1 / the loop's -180 degree frequency */`);
w(`#define DIODE_KCRIT_Q24 ${Math.round(DIODE_KCRIT * (1 << 24))}   /* the loop gain that self-oscillates there (res 1) */`);
w(`/* the Oscillator's analog shape (#673, modules.ts analogShape) at analog 1, Q16: the saw's curve, the reset's dip, the
 * tolerance of each, the triangle's peak offset, the pulse width offset; the dip's length in samples at DEVICE_SR (Q16) */`);
w(`#define ANALOG_CURVE_Q16 ${Math.round(ANALOG_CURVE * 65536)}`);
w(`#define ANALOG_DIP_Q16 ${Math.round(ANALOG_DIP * 65536)}`);
w(`#define ANALOG_TOL_Q16 ${Math.round(ANALOG_TOL * 65536)}`);
w(`#define ANALOG_SKEW_Q16 ${Math.round(ANALOG_SKEW * 65536)}`);
w(`#define ANALOG_PWO_Q16 ${Math.round(ANALOG_PWO * 65536)}`);
w(`#define ANALOG_DIP_SAMPLES_Q16 ${Math.round(ANALOG_DIP_S * DEVICE_SR * 65536)}`);
w(`/* the saw's curve: (1 - e^-x) / x at x = i / 256 (0 .. 0.5), Q30 (engine.c ana_saw) */`);
w(`static const int32_t ANALOG_SAWC_T[129] = {${Array.from({ length: 129 }, (_, i) => { const x = i / 256; return Math.round((x ? -Math.expm1(-x) / x : 1) * 2 ** 30); }).join(', ')}};`);
w(`#define RANGE_T_MAX ${RANGE_T_MAX}   /* the Range module (#526): t within +-this input ranges with clamp off */`);
w(`#define LIMIT_AHEAD ${LIMIT_AHEAD}   /* the Limiter's lookahead line, samples (#1019) */`);
w(`#define LIMIT_CHUNK ${LIMIT_CHUNK}   /* its line's chunks, whose peaks it keeps */`);
w(`#define LIMIT_KA ${Math.round(LIMIT_KA * 2 ** 30)}   /* its attack with lookahead, Q30: 99.9 % of a step in LIMIT_AHEAD samples */`);
w(`#define EUCLID_STEPS_MAX ${EUCLID_STEPS_MAX}   /* Euclid's longest pattern, steps (#1018) */`);
w(`static const uint8_t EUCLID_RATE_TICKS[${EUCLID_RATE_TICKS.length}] = {${EUCLID_RATE_TICKS.join(', ')}};   /* its rates on the engine's clock: clock ticks a step */`);
w(`#define STU_DELAY_MAX ${STU_DELAY_MAX}   /* the Stereo utility's longest delay, ms (#1324) */`);
w(`#define NOUT_VEL_DEFAULT ${NOTE_OUT_VEL}u   /* Note Out's velocity with nothing in vel (D-1271) */`);
w(`#define NOUT_CC_VALUE_DEFAULT ${NOTE_OUT_CC_VALUE}u   /* the value a Note Out's rise sends as a CC with nothing in vel (D-1368) */`);
{   // Speak (#1553, speak.ts): its phonemes and timing
  const f = (x: number): string => { const s = String(Number(x.toPrecision(9))); return `${/[.e]/.test(s) ? s : `${s}.0`}f`; };
  const rows = (t: number[][]): string => t.map((r) => `{${r.map(f).join(', ')}}`).join(', ');
  const P = SPK.PHONEMES;
  w(`#define SPK_NPH ${P.length}   /* Speak's phonemes (speak.ts PHONEMES; a data byte's bits 0..5 are one's index + 1) */`);
  w(`#define SPK_SEP ${SPK.SPEAK_SEP}u   /* a data byte that ends a phrase and starts the next */`);
  w(`#define SPK_STRESS ${SPK.SPEAK_STRESS}u   /* a data byte's stressed-vowel bit */`);
  w(`#define SPK_WORD ${SPK.SPEAK_WORD}u   /* a data byte's bit for the first phoneme of a word */`);
  w(`#define SPK_STOP ${SPK.SPEAK_STOP - 1}   /* the sentence end's phoneme index */`);
  w(`#define SPK_LINE ${SPK.SPEAK_LINE}u   /* a copy's line: its phrase and its state (speak_t) */`);
  for (const [name, v] of Object.entries(SPK.K)) w(`#define SPK_K_${name.toUpperCase()} ${v}`);
  for (const [name, v] of Object.entries(SPK.SPEAK_MS)) w(`#define SPK_MS_${name.toUpperCase()} ${f(v)}   /* ms */`);
  w(`#define SPK_UNSTRESSED ${f(SPK.SPEAK_UNSTRESSED)}   /* an unstressed vowel's length factor */`);
  w(`#define SPK_FINAL ${f(SPK.SPEAK_FINAL)}   /* a sentence's last vowel's length factor */`);
  w(`#define SPK_FALL ${f(SPK.SPEAK_FALL)}   /* that vowel's pitch falls to -this x inton */`);
  w(`#define SPK_DECL ${f(SPK.SPEAK_DECL)}   /* the pitch's decline, octaves a second since the last pause */`);
  w(`#define SPK_ASP ${f(SPK.SPEAK_ASP)}   /* an aspirated stop's aspiration level */`);
  w(`static const uint8_t SPK_KIND[${P.length}] = {${P.map((p) => p.kind).join(', ')}};`);
  w(`static const uint16_t SPK_MSI[${P.length}] = {${P.map((p) => p.ms).join(', ')}};   /* inherent durations, ms */`);
  const lv = P.map((p) => [p.av, p.ah, p.af, p.ab, p.an].map((v) => Math.round(v * 100)));
  if (lv.some((r, i) => r.some((v, j) => v / 100 !== [P[i].av, P[i].ah, P[i].af, P[i].ab, P[i].an][j] || v > 255)))
    throw new Error('export-defs: a Speak level is not a whole percent 0..255');
  w(`static const uint8_t SPK_LV[${P.length}][5] = {${lv.map((r) => `{${r.join(', ')}}`).join(', ')}};   /* av ah af ab an, percent */`);
  w(`static const uint8_t SPK_HASFF[${P.length}] = {${P.map((p) => (p.ff ? 1 : 0)).join(', ')}};`);
  w(`static const float SPK_FFOCT[${P.length}] = {${SPK.SPEAK_FFOCT.map(f).join(', ')}};   /* the band pass, octaves from 1 kHz */`);
  if (P.some((p, i) => p.kind <= SPK.K.diphthong && i >= SPK.SPEAK_NV)) throw new Error('export-defs: a Speak vowel after the first consonant');
  w(`#define SPK_NV ${SPK.SPEAK_NV}   /* the vowels and diphthongs: phonemes 0 .. SPK_NV - 1 */`);
  w(`#define SPK_OCT_Q ${SPK.SPEAK_OCT_Q}.0f   /* the formant tables' steps an octave */`);
  for (const [name, t] of [['OCT', SPK.SPEAK_OCT], ['GOCT', SPK.SPEAK_GOCT], ['OCTU', SPK.SPEAK_OCTU], ['GOCTU', SPK.SPEAK_GOCTU]] as const)
    w(`static const int16_t SPK_${name}[${t.length}][3] = {${t.map((r) => `{${r.map((v) => Math.round(v * SPK.SPEAK_OCT_Q)).join(', ')}}`).join(', ')}};   /* speak.ts SPEAK_${name}: F1 F2 F3, octaves from 1 kHz x SPK_OCT_Q */`);
  w(`static const float SPK_REST[${SPK.SPEAK_REST.length}] = {${SPK.SPEAK_REST.map(f).join(', ')}};   /* each track before anything plays */`);
}
w(`#define EQ_LIM ${EQ_LIM * 65536}.0f   /* the EQ's states and output are held to +-this, in steps of Q16 (#1107) */`);
w(`#define EQ_SHELF_Q ${EQ_SHELF_Q}.0f   /* a shelf's q is held to this */`);
w(`#define EQ_SHELF_TOP ${EQ_SHELF_TOP.toPrecision(9)}f   /* a shelf's third matched level is where its zeros are, at most this (radians a sample) */`);
w(`#define SHREG_STAGES ${SHREG_STAGES}   /* the Shift register's stages (#438) */`);
w(`#define SHREG_PAT_SEED 0x${SHREG_PAT_SEED.toString(16)}u   /* mixed with the instance seed: its starting pattern */`);
w(`#define SHREG_FLIP_SEED 0x${SHREG_FLIP_SEED.toString(16)}u   /* mixed with the instance seed: its flip stream */`);
w(`#define SHREG_PAT_ZERO 0x${SHREG_PAT_ZERO.toString(16)}u   /* the starting pattern when the seed gives all zeros */`);
w(`#define LPG_ATTACK_Q16 ${Math.round(LPG_ATTACK * 65536)}   /* the Low pass gate's vactrol attack, s (#1018) */`);
w(`#define LPG_RES_K_Q16 ${LPG_RES_K * 65536}   /* its resonance feedback at res 1 with the gate closed */`);
w(`#define LPG_CLIP_Q24 ${LPG_CLIP * (1 << 24)}   /* its filter's input and inner signal are held to +-this */`);
w(`#define SHAPE_DC_A_Q32 ${Math.round(shapeDcA(DEVICE_SR) * 2 ** 32)}   /* the Waveshaper's DC filter (dc, #1469): 1 - its pole, Q32 */`);
w(`#define SHAPE_DC_LIM_Q16 ${SHAPE_DC_LIM * 65536}   /* its input is held to +-this */`);
w(`#define ADSR_LONG_Q16 ${Math.round(ADSR_LONG * 65536)}   /* the ADSR's long: decay and release x ${ADSR_LONG} */`);
w();
// poly assemblies (patch.ts PolyCfg): the group records of the binary
const names = (a: string[]): string => `{${a.map((c) => `"${c.toUpperCase()}"`).join(', ')}}`;
w(`#define TRACK_STEPS ${STEPS_MAX}        /* a Steps track's most steps (track.ts); its name follows its pins in the record */`);
w(`#define TRACK_NAME_MAX ${TRACK_NAME_MAX}`);
w(`static const char *const DRUM_ROW_NAME[${DRUM_ROWS}] = ${names(Array.from({ length: DRUM_ROWS }, (_, r) => trackName(DRUM_MAP_DEFAULT[r].name)))};   /* a Drum map row's default name (modules.ts DRUM_MAP_DEFAULT): format 64 leaves it out of the binary */`);
w(`#define TRACK_NOTES_MAX ${TRACK_NOTES_MAX}   /* notes per track (the notes section, flag bit 4; track.ts noteWord) */`);
w(`#define TRACK_POLY ${TRACK_POLY}          /* notes a track sounds at once (modules.ts) */`);
w(`#define METER_N ${METERS.length}u           /* the global time signature (#1011, modules.ts METERS): its meters, as listed */`);
w(`#define METER_DEFAULT ${METER_DEFAULT}u      /* ... 4/4: what plays when none was set */`);
w(`static const uint8_t METER_BAR[METER_N] = {${METERS.map((m) => m.bar).join(', ')}};   /* ... a bar in clock ticks */`);
w(`static const uint8_t METER_BEAT[METER_N] = {${METERS.map((m) => m.beat).join(', ')}};   /* ... a count-in click's ticks */`);
w(`static const char *const METER_NAME[METER_N] = {${METERS.map((m) => `"${m.name}"`).join(', ')}};`);
w(`#define RATCHET_MAX ${RATCHET_MAX}u         /* a note's most hits inside its step (#675, track.ts) */`);
w(`#define MICRO_STEPS ${MICRO_STEPS}         /* micro timing's unit, a step's share (#677, track.ts) ... */`);
w(`#define MICRO_MAX ${MICRO_MAX}           /* ... and its most either way */`);
w(`#define FLAM_CODE ${FLAM_CODE}u           /* a flam in a timing word's ratchet field (format 73, track.ts) ... */`);
w(`#define FLAM_N ${FLAM_MS.length}u              /* ... the Steps flam parameter's positions and their ms between the two hits */`);
w(`static const uint8_t FLAM_MS[FLAM_N] = {${FLAM_MS.join(', ')}};`);
w(`#define STEPS_HITS ${STEPS_HITS}u         /* the hits to come every track holds together (modules.ts) */`);
w(`#define CLICK_MS ${CLICK_MS}u           /* ... its click on each beat: ms to nothing, level (Q16), Hz on beats 2..4 and on beat 1 */`);
w(`#define CLICK_LEVEL_Q16 ${CLICK_LEVEL_Q16}`);
w(`#define CLICK_HZ ${CLICK_HZ}u`);
w(`#define CLICK_ACCENT_HZ ${CLICK_ACCENT_HZ}u`);
w(`#define STEP_NOTE ${STEP_NOTE}           /* a new step's note and velocity (track.ts), an accent's velocity */`);
w(`#define STEP_VEL ${STEP_VEL}`);
w(`#define ACCENT_VEL ${ACCENT_VEL}`);
w();
w(`#define POLY_MAX_GROUPS ${MAX_POLY}`);
w(`#define POLY_MAX_VOICES ${MAX_POLY_VOICES}`);
w(`#define POLY_MAX_PARTS ${MAX_PARTS}`);
w(`#define POLY_FLAW_DETUNE ${FLAW_RANGE.detune[1]}  /* a part's flaws (patch.ts PartFlaw): detune -n..n cents, bright -n..n semitones, env -n..n % */`);
w(`#define POLY_FLAW_BRIGHT ${FLAW_RANGE.bright[1]}`);
w(`#define POLY_FLAW_ENV ${FLAW_RANGE.env[1]}`);
w(`static const char *const POLY_ASSIGN_NAME[${ASSIGN_MODES.length}] = ${names(ASSIGN_MODES)};`);
w(`static const char *const POLY_LEGATO_NAME[${LEGATO_MODES.length}] = ${names(LEGATO_MODES)};`);
w(`static const char *const POLY_PRIORITY_NAME[${PRIORITIES.length}] = ${names(PRIORITIES)};`);
w();
const maxOf = (f: (t: string) => number): number => Math.max(...TYPE_ORDER.map(f));
w(`#define MAX_IN ${maxOf((t) => DEFS[t].inputs.length)}`);
w(`#define MAX_OUT ${maxOf((t) => DEFS[t].outputs.length)}`);
w(`#define MAX_PAR ${maxOf((t) => DEFS[t].params.length)}`);
w();
w('typedef struct {');
w('    uint8_t nin, nout, npar;');
w('    int8_t cvbase;          /* index of the p1 input (p2 follows), -1: the module has no parameter inputs */');
w('    int8_t thru;            /* the input a bypassed module passes to all of its outputs, -1: they are silent */');
w('    uint8_t ndata;          /* bytes the record carries after the parameters and pins (a Steps module: name + pattern) */');
w('    uint16_t fixed_inputs : 6; /* inputs with independently switchable parameter links */');
w('    uint16_t stretch : 1;      /* 1: a parameter reaches past its max (ParamDef.top, DEF_TOP) */');
w('    uint16_t audio_inputs : 9; /* bit i: input i carries audio, including from a utility output */');
w('    const uint8_t *pkind;   /* per parameter its kind, the place of its range, default, knob click, step, log and unit in the');
w('                             * PAR_KINDS (def_pmin .. def_punit), or 0: no parameters */');
w('    const uint8_t *pchoice; /* per parameter its choice list (0: not a choice; CH_NOTE .. CH_RATIO: one ui.c choice_put');
w('                             * writes by code; else stored, def_choices; def_nchoice counts them), or 0: no choices */');
w('} def_t;');
w('/* parameter j\'s range, Q16.16 */');
w('#define def_kind(d, j) PAR_KINDS[(d)->pkind[j]]');
w('#define def_pmin(d, j) DEF_VALS[def_kind(d, j).lo]');
w('#define def_pmax(d, j) DEF_VALS[def_kind(d, j).hi]');
w('/* the most parameter j of def d takes: its stretch past its max (ParamDef.top), else its max */');
w('#define DEF_TOP(d, j) DEF_VALS[def_kind(d, j).top]');
w('/* 1: a logarithmic parameter, 2: logarithmic and bent (the filter cutoff), 0: linear */');
w('#define def_plog(d, j) def_kind(d, j).curve');
w('/* parameter j\'s default, knob click and step (the editor\'s ParamDef.step, the least a fine knob click moves), Q16.16 */');
w('#define def_pdef(d, j) DEF_VALS[def_kind(d, j).initial]');
w('#define def_pinc(d, j) DEF_VALS[def_kind(d, j).inc]');
w('#define def_pstep(d, j) DEF_VALS[def_kind(d, j).step]');
{
  // the rows set when a patch loads (ParamDef.fixed): no knob, preset, input or edit moves them while it plays
  const fixed = TYPE_ORDER.flatMap((t) => DEFS[t].params.filter((p) => p.fixed).map((p) => `((t) == T_${up(t)} && (j) == ${up(t)}_P_${up(p.name)})`));
  w('/* parameter j of type t is set when a patch loads (ParamDef.fixed: a Delay\'s length, its line\'s size), never while it plays */');
  w(`#define DEF_FIXED(t, j) (${fixed.join(' || ') || '0'})`);
}
{
  // the wider bounds of the values patches hold past min..top on purpose (ParamDef.limits): the FM-1's clamp of a loaded or
  // set value (engine.c par_fit, D-1129) takes these, so it changes no factory or community patch. lo is -hi below a
  // negative min, else min
  const lim = TYPE_ORDER.flatMap((t) => DEFS[t].params.flatMap((p, j) => {
    if (!p.limits) return [];
    const [lo, hi] = p.limits;
    if (!Number.isInteger(hi) || hi < 1 || hi > 255 || lo !== (p.min < 0 ? -hi : p.min)) throw new Error(`${t}.${p.name}: limits must be [-hi, hi] (a negative min) or [min, hi], hi a whole 1..255`);
    return [`{T_${up(t)}, ${j}, ${hi}}`];
  }));
  w('/* the values past min..top patches hold on purpose (ParamDef.limits): type, parameter, the top in whole units (the');
  w(' * bottom: -top under a negative min, else min); engine.c par_fit (D-1129) */');
  w(`#define PAR_LIMITS_N ${lim.length}u`);
  w(`static const uint8_t PAR_LIMITS[PAR_LIMITS_N][3] = {${lim.join(', ')}};`);
}
w();
// the long choice lists whose names follow a rule: the firmware writes them by code (ui.c choice_put) instead of storing
// 4.5 KB of strings (modules.ts CODED_CHOICES). A parameter's list is its number, CH_NOTE .. CH_RATIO;
// firmware/test/choice_names.h holds every list as text, and panel_test.c checks the LCD writes each name the same
const CODED = CODED_CHOICES;
const quoted = (list: string[]): string => list.map((c) => `"${c.toUpperCase()}"`).join(', ');
// names packed into one C string, each NUL-ended (its own literal, so a name after \0 never reads as an octal escape)
const packed = (list: string[]): string => list.map((c, i) => `"${c.toUpperCase()}${i < list.length - 1 ? '\\0' : ''}"`).join(' ');
if (SIDE_MSGS.length !== 256 || SIDE_MSGS.some((s, i) => s !== (i < 128 ? `CC ${i}` : `note ${NOTE_NAMES[i - 128]}`))) throw new Error('SIDE_MSGS: ui.c choice_put writes CC n, then NOTE and a note name');
if (RATIOS.some((r) => Math.round(r * 100) / 100 !== r)) throw new Error('RATIOS: ui.c choice_put writes two decimals');
w('/* a packed list: names one after another, each NUL-ended; its name j */');
w('static inline const char *def_nth(const char *s, uint32_t j)');
w('{');
w('    while (j--)');
w('        while (*s++)');
w('            ;');
w('    return s;');
w('}');
w('/* a choice parameter\'s list (def_t pchoice): 0 none, then the lists whose names the firmware writes by code (ui.c');
w(' * choice_put), then from CH_STORED the stored ones (def_choices) */');
w(`enum { CH_NONE, ${CODED.map((c) => c.name).join(', ')}, CH_STORED };`);
w(`static const uint16_t CHOICE_CODED_N[CH_STORED - 1] = {${CODED.map((c) => c.list.length).join(', ')}};`);
w('/* the ratios\' names in hundredths (modules.ts RATIOS) */');
w(`static const uint16_t RATIO_X100[${RATIOS.length}] = {${RATIOS.map((r) => Math.round(r * 100)).join(', ')}};`);
w();
// a list of choices written once and shared (the Drum map's eight note rows, the allocator's key range: NOTE_NAMES)
const choiceLists = new Map<string, number>(CODED.map((c, k) => [quoted(c.list), k + 1]));
const stored: string[][] = [];                                     // the stored lists, from CH_STORED
const choiceRef: { t: string; i: number; text: string }[] = [];   // every choice parameter, for firmware/test/choice_names.h
// a knob click: 1/100 of the range, at least the step; a row of whole steps moves a whole number of them, so a click
// stays on its grid (a Delay time of 1 ms went to 7.99, not 8)
const inc = (p: ParamDef): number => {
  const step = p.step ?? 0, c = Math.max(step, (p.max - p.min) / 100);
  return step >= 1 && Number.isInteger(step) ? Math.max(1, Math.round(c / step)) * step : c;
};
// Number each distinct fixed-point value once, including the range endpoints. Each kind then fits in eight bytes.
const values = new Map<number, number>();
const val = (v: number): number => {
  const q = toQ16(v);
  if (!values.has(q)) values.set(q, values.size);
  return values.get(q)!;
};
const units = new Map<string, number>([['', 0]]);                  // DEF_UNITS: 0 is none
const unitOf = (p: ParamDef): number => {
  const u = (p.unit ?? '').toUpperCase();
  if (!units.has(u)) units.set(u, units.size);
  return units.get(u)!;
};
const kinds = new Map<string, number>();
const kindRows: number[][] = [];
const kindOf = (p: ParamDef): number => {
  const k = [val(p.min), val(p.max), val(p.top ?? p.max), val(p.default), val(inc(p)), val(p.step ?? 0), p.log ? (p.bend ? 2 : 1) : 0, unitOf(p)];
  const key = k.join(',');
  if (!kinds.has(key)) { kinds.set(key, kindRows.length); kindRows.push(k); }
  return kinds.get(key)!;
};
// Keep the audio path's direct kind and choice lookups. A single kind pointer also locates the same
// parameter in the two cold columns, so a device def_t needs only 16 bytes.
const paramAt = new Map<string, number>();
const paramKinds: number[] = [], since: number[] = [], nameIds: number[] = [];
const pnames = new Map<string, number>();
for (const t of TYPE_ORDER) {
  const ps = DEFS[t].params;
  if (!ps.length) continue;
  paramAt.set(t, paramKinds.length);
  for (const p of ps) {
    const name = p.name.toUpperCase();
    if (!pnames.has(name)) pnames.set(name, pnames.size);
    paramKinds.push(kindOf(p));
    since.push(p.since ?? 0);
    nameIds.push(pnames.get(name)!);
  }
  // (engine.c keeps a morph B side past max as B - min in 1/2048 of a unit, in 16 bits: a stretch is under 32 wide)
  for (const p of ps) if (p.top !== undefined && (p.log || p.top - p.min >= 32)) throw new Error(`${t}.${p.name}: a stretch (top) must be linear and under 32 wide`);
  // (engine.c eng_npar drops the last parameters newer than a binary's format: `since` only on a type's last ones, rising)
  ps.forEach((p, i) => {
    if ((ps[i - 1]?.since ?? 0) > (p.since ?? 0)) throw new Error(`${t}.${p.name}: a parameter with \`since\` must come after the older ones`);
    if ((p.since ?? 0) > VERSION) throw new Error(`${t}.${p.name}: since ${p.since} is past the format ${VERSION}`);
  });
  const ch = ps.map((p, i) => {
    if (!p.choices) return 0;
    if (p.choices.some((c) => !c)) throw new Error(`${t}.${p.name}: an empty choice name would end its packed list`);
    const text = quoted(p.choices);
    choiceRef.push({ t, i, text });
    if (!choiceLists.has(text)) {
      choiceLists.set(text, CODED.length + 1 + stored.length);
      stored.push(p.choices);
    }
    return choiceLists.get(text)!;
  });
  if (ch.some((c) => c)) w(`static const uint8_t ${up(t)}_CH[] = {${ch.join(', ')}};`);
}
if (CODED.length + 1 + stored.length > 256) throw new Error('def_t pchoice numbers the choice lists in 8 bits');
if (units.size > 256 || pnames.size > 256) throw new Error('Parameter units and names are numbered in 8 bits');
if (kindRows.length > 256) throw new Error('def_t pkind numbers the parameter kinds in 8 bits');
if (values.size > 256) throw new Error('Parameter kinds number their fixed-point values in 8 bits');
w('/* One row per distinct parameter kind. The first six fields index DEF_VALS (Q16.16), the last indexes DEF_UNITS. */');
w(`static const int32_t DEF_VALS[${values.size}] = {${[...values.keys()].join(', ')}};`);
w('/* the fractions a packed setting names in one byte, Q16 (format 82, web/src/pack.ts PACK_FRAC; one more, 0, that nothing names) */');
w(`static const uint16_t PACK_FRAC[${PACK_FRAC.length + 1}] = {${PACK_FRAC.join(', ')}, 0};`);
w('typedef struct { uint8_t lo, hi, top, initial, inc, step, curve, unit; } par_kind_t;');
w(`static const par_kind_t PAR_KINDS[${kindRows.length}] = {`);
for (const row of kindRows) w(`    {${row.join(', ')}},`);
w('};');
w('/* Three parallel columns in one array: parameter kind, patch format that appended it (0 = original), name. */');
w(`#define DEF_PARAMS_N ${paramKinds.length}u`);
w('static const uint8_t DEF_PARAMS[3 * DEF_PARAMS_N] = {');
for (const column of [paramKinds, since, nameIds]) w(`    ${column.join(', ')},`);
w('};');
w('#define def_since(d, j) ((d)->pkind[DEF_PARAMS_N + (j)])');
// Bound the walk to at most 15 names, even when every type shares one dictionary.
const nameBlocks: number[] = [];
let nameBytes = 0;
for (const [name, i] of pnames) {
  if (!(i % 16)) nameBlocks.push(nameBytes);
  nameBytes += Buffer.byteLength(name) + 1;
}
if (nameBytes > 65536) throw new Error('Parameter name blocks have 16-bit offsets');
w(`static const char DEF_PNAMES[] = ${packed([...pnames.keys()])};`);
w(`static const uint16_t DEF_PNAME_AT[] = {${nameBlocks.join(', ')}};`);
w('static inline const char *def_pname(const def_t *d, uint32_t j)');
w('{');
w('    uint32_t i = d->pkind[2u * DEF_PARAMS_N + j];');
w('    return def_nth(DEF_PNAMES + DEF_PNAME_AT[i >> 4], i & 15u);');
w('}');
w('/* Input labels are read by type, so the linker can drop the unused lists. */');
w('static const char *const DEF_INNAMES[N_TYPES] = {');
for (const t of TYPE_ORDER) w(`    ${packed(DEFS[t].inputs.map((p) => p.name)) || '0'},`);
w('};');
w('#define def_inname(d, j) def_nth(DEF_INNAMES[(d) - DEFS], j)');
w('/* the units, packed (0 is none) */');
w(`static const char DEF_UNITS[] = ${packed([...units.keys()])};`);
w('/* parameter j\'s unit\'s place in DEF_UNITS (0: none), and its name ("": none) */');
w('#define def_punit_n(d, j) def_kind(d, j).unit');
w('#define def_punit(d, j) def_nth(DEF_UNITS, def_punit_n(d, j))');
w('/* the stored choice lists, packed, each ended by an empty name; list k from CH_STORED at CHOICE_AT[k - CH_STORED] */');
{
  // (each name its own literal with its NUL; a list's empty name its own "\0", the last one the array's NUL)
  const offsets: number[] = [];
  let at = 0;
  const text = stored.map((l, k) => {
    offsets.push(at);
    at += l.reduce((n, c) => n + Buffer.byteLength(c.toUpperCase()) + 1, 1);
    return l.map((c) => `"${c.toUpperCase()}\\0"`).join(' ') + (k < stored.length - 1 ? ' "\\0"' : '');
  });
  w(`static const char CHOICE_NAMES[] = ${text.join('\n    ')};`);
  w(`static const uint16_t CHOICE_AT[${stored.length}] = {${offsets.join(', ')}};`);
}
w('/* the names of stored choice list k (def_t pchoice >= CH_STORED) */');
w('#define def_choices(k) (CHOICE_NAMES + CHOICE_AT[(k) - CH_STORED])');
w('/* the number of names of choice parameter j of def d, 0: not a choice */');
w('static inline uint32_t def_nchoice(const def_t *d, uint32_t j)');
w('{');
w('    uint32_t k = d->pchoice ? d->pchoice[j] : CH_NONE, n = 0;');
w('    const char *s;');
w('    if (k < CH_STORED)');
w('        return k ? CHOICE_CODED_N[k - 1u] : 0u;');
w('    for (s = def_choices(k); *s; n++)');
w('        while (*s++)');
w('            ;');
w('    return n;');
w('}');
w();
// The types' names and audio output masks are read by type, outside the render loop.
const typeName = new Map<string, number>();
let typeNamesAt = 0;
for (const t of TYPE_ORDER) {
  const s = DEFS[t].label.toUpperCase();
  if (typeName.has(s)) continue;
  typeName.set(s, typeNamesAt);
  typeNamesAt += Buffer.byteLength(s) + 1;
}
if (typeNamesAt > 65536) throw new Error('Type name offsets must fit in 16 bits');
w(`static const char DEF_NAMES[] = ${packed([...typeName.keys()])};`);
w(`static const uint16_t DEF_NAME_AT[N_TYPES] = {${TYPE_ORDER.map((t) => typeName.get(DEFS[t].label.toUpperCase())).join(', ')}};`);
w('#define def_name(d) (DEF_NAMES + DEF_NAME_AT[(d) - DEFS])');
w('/* audio outputs (bit i: output i), weighted in the paraphonic mix (engine.c para_w) */');
const audioMasks = TYPE_ORDER.map((t) => DEFS[t].outputs.reduce((mask, o, i) => mask | (o.kind === 'audio' ? 1 << i : 0), 0));
w(`static const uint16_t DEF_AOUT[N_TYPES] = {${audioMasks.join(', ')}};`);
w('static const def_t DEFS[N_TYPES] = {');
for (const t of TYPE_ORDER) {
  const d = DEFS[t];
  const has = d.params.length > 0;
  const n = up(t);
  const hasChoice = d.params.some((p) => p.choices);
  const fixed = d.inputs.reduce((mask, port, i) => mask + (d.params.some((pd) => pd.input === port.name) ? 2 ** i : 0), 0);
  const audio = d.inputs.reduce((mask, port, i) => mask + (port.kind === 'audio' ? 2 ** i : 0), 0);
  if (fixed >= 2 ** 6 || audio >= 2 ** 9) throw new Error(`${t}: input mask exceeds def_t`);
  w(`    {${n}_NIN, ${n}_NOUT, ${n}_NPAR, ${n}_CVBASE, ${(() => { const t = thruInput(d); return t ? d.inputs.findIndex((p) => p.name === t) : -1; })()}, ${n}_NDATA, ${fixed}, ${d.params.some((p) => p.top !== undefined) ? 1 : 0}, ${audio}, ${has ? `DEF_PARAMS + ${paramAt.get(t)}` : '0'}, ${hasChoice ? `${n}_CH` : '0'}},   /* ${t} */`);
}
w('};');
// what one copy of each type costs a block, in 64 cycles: what the two-core plan balances (engine.c sched_build, #802; cpu.ts
// planCosts, the editor's mirror), measured on the test rig and from the CPU table
const PLAN_COSTS = planCosts(CPU);
w('/* one copy of each type, a block: what the two-core plan balances (engine.c sched_build, #802), in 64 cycles: its median');
w(' * time measured on the test rig (web/src/plan-costs.json; cpu.ts planCosts rig) */');
w(`static const uint16_t DEF_COST[N_TYPES] = {${TYPE_ORDER.map((t) => PLAN_COSTS.rig.cost(t)).join(', ')}};`);
w('/* a module bypassed when the patch loads, in the same units: passing an input through (D-1104) */');
w(`#define DEF_COST_BYPASS ${PLAN_COSTS.rig.bypass}u`);
w('/* the same from web/src/cpu-costs.json: its run and parameter inputs, and its bypass (cpu.ts planCosts table) */');
w(`static const uint16_t DEF_TCOST[N_TYPES] = {${TYPE_ORDER.map((t) => PLAN_COSTS.table.cost(t)).join(', ')}};`);
w(`#define DEF_TCOST_BYPASS ${PLAN_COSTS.table.bypass}u`);
w('/* Gate-port kinds for pattern authorization, independent of environment grouping (bit n: port n is a gate; each table');
w('   the narrowest type its largest mask fits) */');
for (const [name, ports] of [['IN', 'inputs'], ['OUT', 'outputs']] as const) {
  const masks = TYPE_ORDER.map((t) => DEFS[t][ports].reduce((bits, p, i) => bits + (p.kind === 'gate' ? 2 ** i : 0), 0));
  const top = Math.max(...masks), type = top < 2 ** 8 ? 'uint8_t' : top < 2 ** 16 ? 'uint16_t' : 'uint32_t';
  w(`static const ${type} PRESET_GATE_${name}[] = {${masks.map((m) => m + 'u').join(',')}};`);
}
w();
writeFileSync(new URL('../../firmware/src/defs.h', import.meta.url), L.join('\n'));
{
  // every choice parameter's names as modules.ts lists them, for panel_test.c: what the LCD writes for each value
  const C: string[] = ['/* SPDX-License-Identifier: GPL-3.0-only */',
    '/* Generated by web/scripts/export-defs.ts from web/src/modules.ts. Do not edit. Every choice parameter\'s names as the',
    '   editor lists them, for panel_test.c: the LCD (ui.c put_param) writes each one the same, stored or written by code. */',
    '#pragma once', ''];
  const lists = new Map<string, string>();
  for (const { text } of choiceRef) if (!lists.has(text)) {
    lists.set(text, `CHREF_${lists.size}`);
    C.push(`static const char *const CHREF_${lists.size - 1}[] = {${text}, 0};`);
  }
  C.push(`#define CHOICE_REF_N ${choiceRef.length}u`);
  C.push('static const struct { uint8_t type, par; const char *const *names; } CHOICE_REF[CHOICE_REF_N] = {');
  for (const { t, i, text } of choiceRef) C.push(`    {T_${up(t)}, ${i}, ${lists.get(text)}},`);
  C.push('};', '');
  writeFileSync(new URL('../../firmware/test/choice_names.h', import.meta.url), C.join('\n'));
}

// presets.h: the whole factory content as C tables, for the host tests and tools only. The firmware does not compile it: it
// reads its firmware tier (factory_tier.h) and the factory region (factory-region.ts, firmware/src/factory.c), #915
const P: string[] = ['/* SPDX-License-Identifier: GPL-3.0-only */',
  '/* Generated by web/scripts/export-defs.ts. Do not edit. The factory content as C tables for the host tests and tools: the',
  '   firmware does not compile this file, it reads the same content from the factory region (factory.c, #915). */',
  '#pragma once', '#include <stdint.h>', ''];
const presetNames = Object.keys(FM1_PRESETS);
// Keep factory reset slot numbers, leaving holes for patches that aren't a single part.
const partNames: string[] = [];
const binaries = presetNames.map((name, slot) => {
  const patch = compactFactory(FM1_PRESETS[name]());
  const single = patch.modules.filter(m => m.type === 'steps').length === 1;
  partNames.push(single ? name : '');
  // The device can reuse the stored factory graph and unplug its optional drawer.
  // Never treat an authored wet default as an empty drawer.
  if (single && factoryEffectMask(patch)) throw new Error(`${name}: track install needs active default effects`);
  const budget = deviceBudget(patch, 1);
  if (!budget.lines.fits || budget.over.some(item => item.key !== 'cpu'))
    throw new Error(`${name}: selected factory patch exceeds native resource limits`);
  const binary = encodePatch(patch, true, 0, 1);
  if (binary.length > DEVICE.bytes) throw new Error(`${name}: selected factory patch exceeds native byte limit`);
  return binary;
});
// the built-in factory effects (Q17, #1546, firmware/src/drawer.c, kept in the factory region: factory-region.ts layout 5):
// every Library effect in its 1.27 form, the legacy Drive and Reverb (the 1.26 drawers' and converted buses' forms; legacy
// Chorus and Delay are the 1.27 ones), a Drive's and an Overdrive's forms with and without the dc row (#1513, fx-drawer.ts
// dcEffectForms: the factory drawers' Drives have it, drawers saved before it do not), a wet effect's send form (its
// kernel alone, a send-mode drawer's, #1788), one EFD1 record (src/effect-def.ts) per structure. The factory Compressor of
// the melodic drawers (factory-compressor.ts) is the Library Compressor's structure and name, so its record serves both
// (D-1249)
const builtinEffects = ((): Uint8Array[] => {
  const forms: (() => EffectDefinition)[] = [
    ...EFFECT_CATALOG.map((e) => () => effectDefinition(catalogEffectDef(e), e.name, e.mode === 'wet' ? EFD1_FLAG_STEREO_DRY : 0)),
    ...(['drive', 'chorus', 'delay', 'reverb'] as const).map((k) => () => effectDefinition(legacyEffectDef(k), k[0].toUpperCase() + k.slice(1), EFD1_FLAG_LEGACY)),
    ...dcEffectForms().flatMap((f) => [f.def, f.before].map((def) => () => effectDefinition(def, f.name, f.legacy ? EFD1_FLAG_LEGACY : 0))),
    ...EFFECT_CATALOG.filter((e) => e.wetRow).map((e) => () => effectDefinition(catalogEffectDef(e, { send: true }), e.name)),
  ];
  const seen = new Set<string>();
  return forms.map((make) => make()).filter((d) => !seen.has(d.structure) && !!seen.add(d.structure)).map((d) => d.bytes);
})();
let setId = 0;
{ // the factory set's fingerprint (24 bits of FNV-1a over every name and binary, never 0, never the tier-only 0xFFFFFF):
  // stored in the settings record, a change checks new factory names and released copies, without rewriting saved patches
  let h = 0x811c9dc5;
  presetNames.forEach((n, i) => {
    for (const x of [...new TextEncoder().encode(n.toUpperCase()), 0, ...binaries[i]]) h = Math.imul(h ^ x, 0x01000193) >>> 0;
  });
  // then the firmware tier's names and its overrides, when there are any: a region that gains a patch leaving the tier, or
  // a copy of a tier patch, is new content, which the editor offers to an FM-1 that has the region before it
  // (factory-content.ts factoryOffer compares the sets; without it the patches that left the tier play nowhere, D-185)
  for (const x of new TextEncoder().encode(JSON.stringify(FIRMWARE_TIER.map((n) => n.toUpperCase()).sort()))) h = Math.imul(h ^ x, 0x01000193) >>> 0;
  if (FIRMWARE_TIER_OVERRIDES.length) for (const x of new TextEncoder().encode(JSON.stringify(FIRMWARE_TIER_OVERRIDES))) h = Math.imul(h ^ x, 0x01000193) >>> 0;
  // then the built-in effects' records: a changed effect is new content too
  for (const r of builtinEffects) for (const x of r) h = Math.imul(h ^ x, 0x01000193) >>> 0;
  setId = (h & 0xffffff) || 1;
  if (setId === TIER_SET) setId = TIER_SET - 1;
  P.push('', '/* the factory set (PRESET_LIST: names and unpacked bytes, then the firmware tier\'s names and FIRMWARE_TIER_OVERRIDES as', '   JSON, the overrides when it has any, then the built-in effects\' EFD1 records), 24 bits of FNV-1a, never 0: kept in the', '   settings record. A change adds the factory names new to the bank (main.c bank_add) and gives an untouched released copy', '   today\'s patch (bank_upgrade.h). */');
  P.push(`#define FACTORY_SET_ID 0x${setId.toString(16).padStart(6, '0')}u`);
}
P.push('', `#define N_PRESETS ${presetNames.length}`);
P.push('/* the factory patches, packed (lz_unpack.h, web/scripts/factory-lz.ts) */', '#include "lz_unpack.h"');
P.push(...packedListC('PRESET', 'PRESET_LIST', presetNames.map((name, i) => ({ name, binary: binaries[i] }))), '');
const releasedSets = (JSON.parse(readFileSync(new URL('./released-factory.json', import.meta.url), 'utf8')) as { sets: { set: string; tags: string[]; names: string[]; copies?: ReleasedCopy[] }[] }).sets;
// every factory patch a release wrote (legacy-factory.ts): each image lists those of its patches' names unlike today's
const releasedCopies = releasedSets.flatMap((s) => s.copies ?? []);
// which of today's patches each released set had (A released predecessor counts as membership, not a new factory name to add.)
const released = releasedSets.map((s) => ({ set: parseInt(s.set, 16), has: presetNames.reduce((m, n, i) => (releasedFactoryHas(s.names, n.toUpperCase()) ? m | (1n << BigInt(i)) : m), 0n) }));
{ // the factory sets released firmwares wrote (scripts/legacy-factory.ts): after an update, a factory patch the bank's set
  // did not have by name goes into a free slot (main.c bank_add, #630)
  if (presetNames.length > 64) throw new Error('RELEASED_SETS keeps today\'s factory patches in 64 bits');
  P.push('/* the factory sets released firmwares wrote (web/scripts/released-factory.json): the set id (0: a firmware from before', '   the id, 1.6.0 and older) and which of today\'s patches it had by name (bit n: PRESET_LIST[n]) */');
  P.push(`#define N_RELEASED_SETS ${releasedSets.length}`);
  P.push('static const struct { uint32_t set; uint64_t has; } RELEASED_SETS[N_RELEASED_SETS] = {');
  releasedSets.forEach((s, k) => P.push(`    {0x${s.set}u, 0x${released[k].has.toString(16)}ull},   /* ${s.tags[0]}${s.tags.length > 1 ? ' .. ' + s.tags[s.tags.length - 1] : ''} */`));
  P.push('};', '');
}
{ // ROM-only sparse deltas; Q16 values and the preset wire/store format are unchanged.
  const values = FACTORY_PRESETS.map(p => p.values.map(toQ16));
  const dictionary = [...new Set(values.flat())];
  const indexes = new Map(dictionary.map((value, i) => [value, i]));
  const bits = Math.max(1, Math.ceil(Math.log2(dictionary.length)));
  if (bits > 16) throw new Error('Factory value dictionary exceeds 16-bit index capacity');
  const packed = (v: number[]): number[] => {
    const out = new Uint8Array(Math.ceil(v.length * bits / 8) + 2);
    v.forEach((value, i) => {
      const at = i * bits, encoded = indexes.get(value)! << (at & 7);
      for (let byte = 0; byte < Math.ceil((bits + (at & 7)) / 8); byte++) out[(at >> 3) + byte] |= encoded >>> (8 * byte) & 255;
    });
    return [...out];
  };
  P.push(`static const int32_t FP_DICTIONARY[${dictionary.length}] = {${dictionary.join(',')}};`);
  P.push(`static int32_t fp_decode(const uint8_t *values, uint32_t i) { uint32_t bit = i * ${bits}u, at = bit >> 3, word = values[at] | (uint32_t)values[at + 1u] << 8${bits > 9 ? ' | (uint32_t)values[at + 2u] << 16' : ''}; return FP_DICTIONARY[(word >> (bit & 7u)) & ${(1 << bits) - 1}u]; }`);
  const bases = new Map<string, number>();
  const records = values.map((v, i) => {
    const key = `${FACTORY_PRESETS[i].structure}/${v.length}`;
    const base = bases.get(key);
    if (base === undefined || FACTORY_PRESETS[i].name === 'Init') bases.set(key, i);
    const rows = base === undefined ? [] : v.flatMap((value, row) => value === values[base][row] ? [] : [row]);
    // Base records (including Init for migration) are complete; sparse row indices fit one byte.
    const sparse = base !== undefined && FACTORY_PRESETS[i].name !== 'Init' && v.length <= 256 && rows.length * (bits + 8) + 64 < v.length * bits;
    const stored = packed(sparse ? rows.map(row => v[row]) : v);
    P.push(`static const uint8_t FPV_${i}[${stored.length}] = {${stored.join(',')}};`);
    if (sparse) P.push(`static const uint8_t FPR_${i}[${Math.max(1, rows.length)}] = {${rows.length ? rows.join(',') : '0'}};`);
    return { base: sparse ? base : undefined, rows };
  });
  P.push(`#define N_FPRESETS ${FACTORY_PRESETS.length}`);
  P.push(`#define FP_MAX_VALUES ${Math.max(...values.map(v => v.length))}u`);
  // the most factory presets one structure has: sizes the FM-1's preset list (pages_ui.c pr_list), not the whole table
  const perStructure = new Map<string, number>();
  for (const p of FACTORY_PRESETS) perStructure.set(p.structure, (perStructure.get(p.structure) ?? 0) + 1);
  P.push(`#define FP_MAX_LIST ${Math.max(...perStructure.values())}u`);
  P.push('static const struct { uint32_t structure; const char *name; const uint8_t *v, *base, *rows; uint16_t n, changes; } FPRESET_LIST[N_FPRESETS] = {');
  FACTORY_PRESETS.forEach((p, i) => {
    const r = records[i], sparse = r.base !== undefined;
    P.push(`    {0x${p.structure}u, "${p.name.toUpperCase().replace(/[^ -~]/g, '').replace(/"/g, '')}", FPV_${i}, ${sparse ? `FPV_${r.base}, FPR_${i}` : '0, 0'}, ${p.values.length}, ${sparse ? r.rows.length : 0}},`);
  });
  P.push('};', '',
    "/* Exact ROM decoding into existing caller scratch; no allocation or audio-path work. */",
    'static const int32_t *fp_values(uint32_t k, int32_t *scratch, uint32_t capacity)',
    '{',
    '    uint32_t i;',
    '    if (k >= N_FPRESETS) return 0;',
    '    if (FPRESET_LIST[k].n > capacity) return 0;',
    '    const uint8_t *base = FPRESET_LIST[k].base ? FPRESET_LIST[k].base : FPRESET_LIST[k].v;',
    '    for (i = 0; i < FPRESET_LIST[k].n; i++) scratch[i] = fp_decode(base, i);',
    '    for (i = 0; i < FPRESET_LIST[k].changes; i++) scratch[FPRESET_LIST[k].rows[i]] = fp_decode(FPRESET_LIST[k].v, i);',
    '    return scratch;',
    '}', '');
}
P.push('/* Separate factory drum demonstration patterns (#833), packed note words. */');
P.push('typedef struct { uint32_t identity; uint32_t structure; const char *name; const uint32_t *notes; uint16_t n; uint8_t len, rate, swing, dir; int32_t gate; } preset_pattern_t;');
patternDefaults.forEach((p, i) => P.push(`static const uint32_t FPN_${i}[] = {${p.notes.map((w) => `${w}u`).join(',')}};`));
P.push(`#define N_PRESET_PATTERNS ${patternDefaults.length}`);
P.push('static const preset_pattern_t PRESET_PATTERNS[N_PRESET_PATTERNS] = {');
// Hashes are data, like the packed note words: decimal keeps arbitrary identities
// from looking like literal hardware addresses to the firmware build safeguard.
patternDefaults.forEach((p, i) => P.push(`    {${Number.parseInt(p.id, 16)}u, 0x${p.structure}u, "${p.name.toUpperCase()}", FPN_${i}, ${p.notes.length}, ${p.len}, ${p.rate}, ${p.swing}, ${p.dir}, ${toQ16(p.gate)}},`));
P.push('};', '');
writeFileSync(new URL('../../firmware/src/presets.h', import.meta.url), P.join('\n'));

// the factory content's two images (#915, factory-region.ts): the firmware tier (factory_tier.h FC_TIER, compiled in:
// web/src/factory-tiers.ts FIRMWARE_TIER) and the factory region's (every other factory patch, the firmware-tier patches
// listed in FIRMWARE_TIER_OVERRIDES, every factory engine preset, every drum pattern). No firmware-tier patch needs a drum
// pattern to boot (a patch carries its own patterns), so the tier carries none. The region's released sets say which
// factory patches a released set had, and its released copies how a release wrote each patch unlike today's
// (firmware/src/bank_upgrade.h): its own patches, then the tier's others by name (1.37, flash plan C: only main.c
// factory_sync reads them, and only with a region, so the tier carries none)
const regionPresets = FACTORY_PRESETS.map((p) => ({ structure: p.structure, name: p.name, values: p.values.map(toQ16) }));
const regionPatterns = patternDefaults.map((p) => ({ identity: Number.parseInt(p.id, 16), structure: p.structure, name: p.name, notes: p.notes, len: p.len, rate: p.rate, swing: p.swing, dir: p.dir, gate: toQ16(p.gate) }));
const version = contentVersion(setId, releasedSets);
const bankIndex = (name: string): number => {
  const i = presetNames.findIndex((n) => n.toUpperCase() === name.toUpperCase());
  if (i < 0) throw new Error(`factory-tiers.ts names ${name}, which is not a factory patch`);
  return i;
};
const tierIndexes = FIRMWARE_TIER.map(bankIndex).sort((a, b) => a - b);   // (in slot order)
for (const name of FIRMWARE_TIER_OVERRIDES) if (!tierIndexes.includes(bankIndex(name))) throw new Error(`FIRMWARE_TIER_OVERRIDES: ${name} is not in the firmware tier`);
const regionIndexes = presetNames.map((_, i) => i).filter((i) => !tierIndexes.includes(i) || FIRMWARE_TIER_OVERRIDES.some((n) => bankIndex(n) === i));
const imageReleased = (indexes: number[]): { set: number; has: bigint }[] =>
  released.map((r) => ({ set: r.set, has: indexes.reduce((m, i, k) => (r.has >> BigInt(i) & 1n ? m | (1n << BigInt(k)) : m), 0n) }));
const imagePatches = (indexes: number[]): { name: string; binary: Uint8Array; slot: number }[] => indexes.map((i) => ({ name: presetNames[i], binary: binaries[i], slot: i }));
const otherIndexes = tierIndexes.filter((i) => !regionIndexes.includes(i));   // (the tier's patches the region does not hold)
const tierPatches = imagePatches(tierIndexes), regionPatches = imagePatches(regionIndexes), otherPatches = imagePatches(otherIndexes);
const tier = buildRegion({ kind: KIND_TIER, set: setId, version, released: [], copies: [], patches: tierPatches, presets: [], patterns: [] });
// the region names at least format 71 (1.30): its device order (the Tidy layout, D-1458) opens the Harmonizer-first
// patches on their instrument only on firmware 1.30 (pages_ui.c), so 1.26.3..1.29.x keep the frozen v24 df0852 image
// (D-1020). Its patches with SC OUT or the factory Compressor are format 73 (1.33, D-1246), so 1.30..1.32 keep v1.32.0's
// v27 b749a2. buildRegion raises the header to the newest patch's format: for Oracle V that's 82. Layout 7 readers
// below that keep v1.46.0's v35 5fb9dc, both controls layouts frozen with their own HELP signatures.
// It ends with the radio section (radio-section.ts: the Bluetooth radio's start-up program, firmware 1.38, D-1374), today's
// HELP section (help-section.ts: the controls sheet's and the GUIDE's words, firmware 1.36, D-1466) and the boot logo
// (tools/gen_splash.py: firmware 1.35's loading screen), all outside the set's fingerprint
// One firmware image per controls layout, each with its own factory region (D-1962): the same set, only the HELP section
// differs, holding that layout's controls sheet alone (help-section.ts helpText). MODERN's is matryoshka-factory.bin,
// LEGACY's matryoshka-factory-legacy.bin (tools/build.py LAYOUTS); the host tests build both layouts and read a region with
// both layouts' sheets (test/factory_region.h), which no FM-1 gets. That region leaves the boot logo out, so both sheets
// fit; the loading screen's tests read the logo from the MODERN image (firmware/test/ui_preview.c preview_logo_region)
const splashLogo = new Uint8Array(readFileSync(new URL('./splash-logo.bin', import.meta.url)));
const regionWith = (help: HelpText, logo?: Uint8Array): Uint8Array => buildRegion({
  kind: KIND_REGION, set: setId, version, released: imageReleased([...regionIndexes, ...otherIndexes]), minFormat: FORMAT_1_30,
  copies: imageCopies([...regionPatches, ...otherPatches], releasedCopies), others: otherPatches,
  patches: regionPatches, presets: regionPresets, patterns: regionPatterns, effects: builtinEffects,
  help: [helpSection(help)], radio: radioSection(), logo,
});
const helps = { modern, legacy: helpText('legacy'), modern146, both: helpText() };
const images = { modern: regionWith(helps.modern, splashLogo), legacy: regionWith(helps.legacy, splashLogo), modern146: regionWith(helps.modern146, splashLogo) };
const region = regionWith(helps.both);   // (the host tests': no logo)
const IMAGE_FILE = { modern: 'matryoshka-factory.bin', legacy: 'matryoshka-factory-legacy.bin', modern146: 'matryoshka-factory-modern146.bin' } as const;
const layouts = ['modern', 'legacy', 'modern146'] as const;
for (const lay of layouts) writeFileSync(new URL(`../public/firmware/${IMAGE_FILE[lay]}`, import.meta.url), images[lay]);
{ // the factory sets the editor can install (factory-content.ts): today's, and the older ones kept for older firmwares
  // (web/public/firmware/factory/*.bin, docs/ledger/process.md's content-only update). The editor offers the newest one
  // whose layout the FM-1 reads and whose patch format it plays, of each pair the one with the HELP section its firmware
  // reads; `help`: the signatures of its HELP sections (D-1466); `radio`: the format of its radio section's program (D-1374)
  const kept = new URL('../public/firmware/factory/', import.meta.url);
  const entry = (file: string, img: Uint8Array): Record<string, string | number | string[]> => {
    const h = readHeader(img);
    if (!h || h.kind !== KIND_REGION) throw new Error(`${file} is not a factory region image`);
    const help = helpSigs(img).map((s) => s.toString(16).padStart(8, '0')), radio = radioAt(img);
    return { file, version: h.version, set: h.set.toString(16).padStart(6, '0'), layout: h.layout, format: h.format, bytes: img.length, ...(help.length ? { help } : {}), ...(radio >= 0 ? { radio: img[radio] } : {}) };
  };
  const sets = [...layouts.map((l) => entry(IMAGE_FILE[l], images[l])),
    ...(existsSync(kept) ? readdirSync(kept).filter((f) => f.endsWith('.bin')).sort().map((f) => entry(`factory/${f}`, new Uint8Array(readFileSync(new URL(f, kept))))) : [])];
  writeFileSync(new URL('../public/firmware/factory-sets.json', import.meta.url), JSON.stringify({ sets }, null, 2) + '\n');
}
for (const [name, image] of [['factory_region.h', region], ['factory_region146.h', images.modern146]] as const) {
  writeFileSync(new URL(`../../firmware/test/${name}`, import.meta.url), [
    '/* SPDX-License-Identifier: GPL-3.0-only */',
    '/* Generated by web/scripts/export-defs.ts for simulated flash. Do not edit. */',
    '#pragma once', '#include <stdint.h>',
    `static const uint8_t FACTORY_REGION_IMG[${image.length}] = {${Array.from(image).join(',')}};`, ''].join('\n'));
}
{ // what the firmware compiles in: safe mode's fallback patch and the firmware tier
  const fallback = encodePatch(fallbackPatch());
  // mt_source.h checks the selected record (except its physical address) and the entire decoded patch.
  // Either layout has the same patch records. An equal-revision region override loses to the tier in fc_merge.
  const parts = partNames.map((name, slot) => {
    if (!name) return '    {0, 0},';
    const builtIn = tierIndexes.includes(slot);
    const at = HEADER + PATCH_REC * (builtIn ? tierIndexes : regionIndexes).indexOf(slot);
    const rec = (builtIn ? tier : images.modern).subarray(at, at + PATCH_REC);
    const binary = binaries[slot];
    const crc = crc32([...rec.subarray(0, 20), ...rec.subarray(24), ...binary]);
    return `    {${crc}u, ${fnv32(binary)}u},`;
  });
  // Share effect definitions and values with the existing preset bank. Only
  // the recipe (base, authored drawer and indices into the stage table) is new.
  const stages = new Map<string, number>(), recipes = new Map<string, string>();
  const fxRows: string[] = [];
  for (const preset of factoryRackPresets()) {
    const info = drawerPresetInfo(preset);
    if (!info || recipes.has(info.baseStructure)) continue;
    if (!preset.fx || preset.fx.length !== info.count || info.count > 5) throw new Error(`Invalid rack: ${preset.name}`);
    const ids = preset.fx.map(({ structure, def }) => {
      if (!stages.has(structure)) {
        stages.set(structure, stages.size + 1);
        fxRows.push(`    {0x${structure}u, ${def.params.length + 1}},`);
      }
      return stages.get(structure);
    });
    recipes.set(info.baseStructure, `    {0x${info.baseStructure}u, 0x${preset.structure}u, {${ids.join(', ')}}},`);
  }
  // A kit can have an editable drawer but no bank of instrument presets.
  for (const name of partNames) {
    if (!name) continue;
    const patch = FM1_PRESETS[name]();
    for (const { owner, effects } of rackOf(patch).drawers) {
      if (owner === 'output' || !effects.length) continue;
      const card = (id: number) => structureAndRows(patch, assemblyById(patch, id)!);
      const base = card(owner).structure;
      if (recipes.has(base)) continue;
      if (effects.length > 5) throw new Error(`${name}: too many factory inserts`);
      const ids = effects.map(id => {
        const { structure, rows } = card(id);
        if (!stages.has(structure)) {
          stages.set(structure, stages.size + 1);
          fxRows.push(`    {0x${structure}u, ${rows.length + 1}},`);
        }
        return stages.get(structure);
      });
      recipes.set(base, `    {0x${base}u, 0, {${ids.join(', ')}}},`);
    }
  }
  writeFileSync(new URL('../../firmware/src/factory_tier.h', import.meta.url), [
    '/* SPDX-License-Identifier: GPL-3.0-only */',
    '/* Generated by web/scripts/export-defs.ts. Do not edit. What the firmware keeps of the factory content (#915, factory.c):',
    '   safe mode\'s fallback patch (web/src/fallback.ts) and the firmware tier (web/src/factory-tiers.ts), an image in the',
    `   factory region's layout (web/scripts/factory-region.ts): ${FIRMWARE_TIER.join(', ')}. */`,
    '#pragma once', '#include <stdint.h>',
    `#define FALLBACK_NAME "${FALLBACK_NAME}"`,
    ...([...layouts, 'both'] as const).map((l) => `#define FC_HELP_SIG_${l.toUpperCase()} 0x${helpSig(helps[l]).toString(16).padStart(8, '0')}u`),
    '/* the HELP section this firmware reads (help-section.ts, D-1466): its image\'s (tools/build.py FM1_LAYOUT, D-1962), both',
    '   layouts\' in the host tests */',
    '#if defined(FM1_MODERN146)', '#define FC_HELP_SIG FC_HELP_SIG_MODERN146',
    '#elif !defined(FM1_LAYOUT)', '#define FC_HELP_SIG FC_HELP_SIG_BOTH', '#elif FM1_LAYOUT', '#define FC_HELP_SIG FC_HELP_SIG_MODERN',
    '#else', '#define FC_HELP_SIG FC_HELP_SIG_LEGACY', '#endif',
    '#if !defined(FM1_LAYOUT) || FM1_LAYOUT',
    `#define MT_SOURCES ${partNames.length}u`,
    `static const char MT_NAMES[] = ${packed(partNames)};`,
    'static const struct { uint32_t crc, fnv; } MT_PARTS[MT_SOURCES] = {', ...parts, '};',
    'static const struct { uint32_t structure; uint8_t words; } MT_STAGES[] = {', ...fxRows, '};',
    'typedef struct { uint32_t base, key; uint8_t stage[5]; } mt_recipe_t;',
    'static const mt_recipe_t MT_RECIPES[] = {', ...recipes.values(), '};',
    '#endif',
    `static const uint8_t FALLBACK_PATCH[${fallback.length}] = {${Array.from(fallback).join(',')}};`,
    `static const uint8_t FC_TIER[${tier.length}] = {${Array.from(tier).join(',')}};`, ''].join('\n'));
  console.log(`firmware tier: ${tier.length} bytes (${tierIndexes.length} patches, ${readHeader(tier)!.copies} released copies); factory region: ${regionIndexes.length} patches, ${readHeader(region)!.copies} released copies, ${regionPresets.length} presets, ${regionPatterns.length} patterns, radio ${radioSection().length} bytes`);
  for (const lay of layouts)
    console.log(`  ${lay.toUpperCase()} (${IMAGE_FILE[lay]}): ${images[lay].length} of ${REGION_SIZE} bytes (${REGION_SIZE - images[lay].length} free), HELP ${helpSection(helps[lay]).length} bytes`);
  console.log(`  both layouts, no logo (test/factory_region.h): ${region.length} of ${REGION_SIZE} bytes, HELP ${helpSection(helps.both).length} bytes`);
}
// the stored pattern payload's cross-language vectors (#901, pattern-vectors.ts; firmware/test reads them)
writeFileSync(new URL('../../firmware/test/pattern_cases.h', import.meta.url), patternCasesHeader());
// the stored samples' codec and pieces, cross-language (adpcm-vectors.ts; firmware/test/adpcm_test.c, samplestore_test.c)
writeFileSync(new URL('../../firmware/test/adpcm_cases.h', import.meta.url), adpcmCasesHeader());
{ // the README's list of the FM-1's controls (between its controls markers), from the same table
  const readme = new URL('../../README.md', import.meta.url);
  writeFileSync(readme, readmeWithControls(readFileSync(readme, 'utf8')));
}
writeFileSync(new URL('../../firmware/src/aot_gen.h', import.meta.url), aotHeader());   // the compiled factory assemblies (#808)
writeFileSync(new URL('../../firmware/src/drawer_older.h', import.meta.url), drawerOlderHeader());   // older drawer forms (D-1684)
console.log('wrote defs.h, presets.h, factory_tier.h, public/firmware/matryoshka-factory.bin and matryoshka-factory-legacy.bin, public/firmware/factory-sets.json, controls.h, the README\'s controls, test/factory_region.h, test/pattern_cases.h, test/adpcm_cases.h, aot_gen.h, drawer_older.h');
