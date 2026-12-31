// SPDX-License-Identifier: GPL-3.0-only
import { signalBuffers, type BufferAllocation } from './signal-buffers';
import { feedModel, feeds, outputRead, stereoAt } from './feeds';
import { packRoom, packValue } from './pack';
import { chainedHarmonizer, keyRouteError } from './key-routing';
// Compact binary patch format, read by firmware/src/engine.c (eng_load).
//
//   u8  magic 0xA1, u8 version, u8 module count (minus 255 in format 84), u8 poly group count G (0..MAX_POLY), u16 LE cable count, u16 LE flags
//       (bit 0: a morph B set follows the cables; bit 2: disabled-input masks follow it; bit 3: additional input routes follow masks; bit 4: the tracks' notes follow them; bit 1: macro ranges are last, but for format 65's MIDI mappings;
//       bit 13, format 54: u16 count, then (module u8, pattern u8, identity u32 LE) origins before the final macro ranges;
//       bit 14, format 55..65: graph-proven master FX stages after origins and before macro ranges (engine.h; no longer
//       written); format 66: the FX rack there instead (rackRecord, #1214): u8 E (0..32), the patch's effects in device order,
//       each u8 device (its own device's index), u8 n (0..8), n u8 module indices (its targets: its modules but the
//       helpers, rack-plan.ts; n = 0: it switches by ordinary bypass), then u8 D (0..16), its FX drawers, each u8 owner (the
//       instrument's device index, 0xFF the Output drawer, RACK_OUTPUT), u8 first (its first effect's place in that list),
//       u8 count (0: empty); written only by a patch with an effect or a drawer the device pages list;
//       bit 15, format 59: stored pattern links right after the P-locks (linkRecord);
//       bit 12, format 51: the cables take 3 bytes, FLAG_CABLES3; format 64: they are grouped by the module they go into)
//   (everything below describes the patch's device form, poly.ts deviceView: Voice allocators become Part modules in the
//   poly groups they drive; module indices of the other modules are the patch's)
//   per poly group (poly.ts deviceView order, GROUP_REC bytes): u8 parts (low nibble 1..8, high nibble unison count 0..8; 0 means all), u8 assign, u8 legato (bit 7: unison, bit 6: shared unison), u8 priority (bit 7: no stealing), then for
//                each of MAX_PARTS parts its flaws (patch.ts PartFlaw): i8 detune, u8 drift, i8 bright, i8 env, u8 level, then
//                u8 its notes' source: 0 the keys, else 1 + the module index of the Arpeggiator or Steps module that plays it
//                u8 its MIDI channel (0: the device's, 1..16), u8 its lowest key, u8 its highest key (patch.ts takesKey)
//   with G > 0: one u8 per module, its poly group (0: it runs once, 1..G); delay, reverb, chorus, granular and output are always 0
//   the panel (PANEL_BYTES, always; since format 64 panelBytes): u16 LE the buttons that switch (bit i = PANEL_BUTTONS[i]), u16 LE
//                the switched ones that are on, then PANEL_LABEL_KEYS.length labels of PANEL_LABEL_MAX bytes (ASCII, zero
//                padded): the buttons; format 64 (SLIM, D-1025) writes the labels by their length instead: u8 the labels it
//                holds (bit i: PANEL_LABEL_KEYS[i]), then each of them as u8 length (1..PANEL_LABEL_MAX) and its characters
//   per module:  u8 type index (bit 7 set: the module is bypassed), then one i32 LE per parameter (Q16.16), in the order of the definition;
//                since format 51 (COUNTED, #667) a u8 parameter count n follows the type byte and only the first n parameters
//                follow it: the ones after them are at their defaults on both morph sides (storedParams), and the reader gives
//                them their defaults (engine.c eng_rec_npar);
//                modules with parameter inputs (paramInputs) then add i32 att1, i32 att2 (Q16.16, -2..2 since 1.9, #526; every firmware reads them unclamped) and
//                six matrix masks for the sources p1, p2, k1, k2, k3, k4 (bit n = the n-th parameter), each u16 LE, or u32 LE
//                for a type with more than 16 parameters (maskBytes; since format 35: every type of an older patch has at most 16, so
//                the older layouts are unchanged); the knob columns k1..k4 are written empty (nothing reads them since format 29);
//                format 51 (D-1000, D-1001): bit 7 of the count byte (REC_TEMPLATE) on such a module says att1 = att2 = 1 and the
//                p1 / p2 masks are its type's defaultMap (matrixTemplate), and nothing follows the parameters; without it a
//                presence byte follows them (PRES_ATT1, PRES_ATT2, PRES_P1, PRES_P2) and then only the items it marks, in that
//                order; there are no knob masks; format 67 (#1141): bit 6 of the count byte (REC_STEREO) says the module
//                runs in stereo mode (an eligible type outside every poly group: two copies, L and R);
//                format 83: after the masks, PRES_SEED adds a u8 seed index, then PRES_KEY a u8 Steps black key (0..10);
//                then the module's data (ModuleDef.data bytes): a Steps module's name (TRACK_NAME_MAX bytes, ASCII, zero
//                padded; in format 83 the top bits of bytes 0..6 hold 100 minus the level, low bit first);
//                a Drum map's u8 keys source (0 none, 1 Main's keys, 2 + the module index of a Steps module)
//   per cable:   u8 from module index, u8 from output index, u8 to module index, u8 to input index; with flag bit 12 (format 51,
//                D-1002, when every port index of the patch's cables is under 16): u8 from module index, u8 to module index, u8 from
//                output index << 4 | to input index; format 64 (SLIM, D-1025) with flag bit 12 (cablesGrouped: every port index
//                under 16, at most 15 cables into one module, and smaller than 4 bytes a cable): ceil(module count / 2) bytes
//                of counts, module i's cables in the low nibble of byte i >> 1 when i is even, else the high one, then per
//                module in module order the cables into it, in the patch's order: u8 from module index, u8 from output index
//                << 4 | to input index; format 64 without flag bit 12: 4 bytes a cable, as before format 51
//   format 67 (#1141), in every binary of it: the side section (sideRecord): u8 n, then n (u8 a cable's place in the binary's
//                cable order, ascending, u8 its side: 1 L, 2 R); a side cable carries only that side of a stereo source, and
//                into a stereo module feeds only that copy; format 73 (#1475): the side byte may be 0 (no side), bit 2 of it
//                (SIDE_GAIN): an i32 LE gain (Q16.16) follows, bit 3 (SIDE_OFFSET): an i32 LE offset (Q16.16) follows (after
//                the gain); the cable carries gain × its source + offset
//   with flag bit 0, per module: one i32 LE per parameter its record holds (Q16.16), the B side of the morph (the Main module's morph
//                parameter and input fade every parameter from the record's value to this one)
//   with flag bit 9, after the B values: ceil(module count / 8) bytes, bit i marks module i as having a B side.
//   format 51 (D-1004) writes the B set otherwise (flag bits 0 and 9 together): the module mask first, then per module with a B
//                side, in module order, a bitmap of the parameters its record holds (ceil(n / 8) bytes, bit j: parameter j's B
//                value follows) and those B values (morphDiff: the ones that differ from the A value); the others' B is their A
//   with flag bit 2 before format 73 (legacy, read by the firmware, never written since fixed links became permanent): one u8
//                disabled-input mask per module
//   with flag bit 2 in format 73 (#1473, written only when the patch has its own wavetables: tablesRecord): the patch's
//                wavetables (wt-custom.ts): u8 T (1..WT_CUSTOM_MAX), per table u8 head (bits 0..4 its frame count n,
//                0..WT_TABLE_MAX, 0: the table is not set; bit 7 WT_SHIFTED: shifts follow), n u8 frames (the built-in
//                frames it plays in order, bank x 8 + place), then with bit 7 n i8 pitch shifts (semitones, -48..48)
//   with flag bit 2 from format 76 (#1710, written when the patch has its own wavetables or custom scales: tablesRecord):
//                the wavetables as in format 73 but T may be 0, then the custom scales (scales.ts scaleBytes): u8 S
//                (0..SCALE_CUSTOM_MAX), per scale u8 n (0: the scale is not set; the n together at most SCALE_POOL), then
//                with n a u24 LE period and n u24 LE notes (ascending, under the period), in hundredths of a cent
//   with flag bit 3: u8 count, then u8 module index, u8 input index, the parameter mask per routed input (u16 LE, or u32 LE
//                when the module's type has more than 16 parameters: maskBytes)
//   with flag bit 4: the tracks' notes (#133): u8 count, then per Steps module with notes, in module order: u8 module index,
//                n (1..TRACK_NOTES_1_26; up to TRACK_NOTES_MAX in format 67, written as track.ts countBytes: COUNT_ESC
//                escapes 254..256, #1292), n u32 LE words (track.ts noteWords), sorted by start, then note; bit 31 of a
//                word (format 50, NOTE_WRAP): tied across the loop point; format 60 (#674, FORMAT_CONDS): a note with a trig
//                condition (chance code NOTE_COND) is followed by its condition word (velocity 0), which n counts; format 63
//                (#675, #677, FORMAT_1_20): a note with a ratchet or micro timing is followed by its timing word (velocity 0,
//                bit 31), after its condition word, which n counts too; format 73 (FORMAT_1_33): a flam is FLAM_CODE in its
//                timing word's ratchet field
//   with flag bit 10 (format 48, written only when used: patternRecord): the patterns and songs (track.ts Pattern, SeqState):
//                u8 the selected pattern (0-based), u8 the song playing (0 none, 1..SONGS_MAX); u8 track count, per Steps module
//                with patterns past its first or a SWING NOTE of 8THS, in module order: u8 module index, u8 P (format 80,
//                #1930: bit 7 PAT_8THS, then a u64 LE mask: bit 0 the track's SWING NOTE is 8THS, bit p pattern p + 1's own,
//                swing8Mask; P may then be 0), then patterns 2..P+1, each n: 0xFF the
//                track has no such pattern (it plays its pattern 1), else n words (0..TRACK_NOTES_1_26, format 67 up to
//                TRACK_NOTES_MAX, countBytes), u8 len (bits 0..6: 0 the
//                track's, else 1..STEPS_MAX; bit 7: short words), u8 rate (0xFF the track's, else a STEPS_RATES index), n
//                words: u16 LE short ones (track.ts shortWord, when every note of the pattern fits one: isShortNote) or u32 LE
//                (noteWords, as the notes section's); then u8 song count, per song u8 entry count, per entry u8 pattern, i8 shift. Pattern 1 of every
//                track stays in the notes section, so a patch without patterns is written as before.
//   with flag bit 11 (format 49, #524, written only when used: lockRecord): the P-locks, right after the patterns: u8 track
//                count, per Steps module with locks, in module order: u8 module index, u8 T rows (1..LOCK_ROWS_MAX), per row
//                u8 n (1..LOCK_PAIRS_MAX) and n (u8 module index, u8 parameter index): the parameters it sets, its own
//                first, then the further ones its device page row sets (PageRow.also); then u8 P patterns with locks, per
//                pattern u8 its number (0-based), u8 L (1..LOCKS_MAX), L locks: u8 step, u8 row (0..T-1), i32 LE value
//                (Q16.16, the parameter's own units). Format 81: step bit 7 marks a motion point, bit 6 connects it to
//                the next point, row bits 5..7 hold the eighth of the step. Manual locks keep the old bytes.
//   with flag bit 15 (format 59, #901, written only when a pattern is linked to the FM-1's pattern store: linkPlan): the
//                stored pattern links, right after the P-locks: u8 count (1..63; 64 in format 67), then per link, ascending and
//                unique: u8 pattern index (1..63; format 67 (#1292) 0..63: pattern 1 too, linked only when the patch cannot
//                hold it, LinkStore 'spill'), u16 LE store id (1..LINK_ID_MAX). A linked pattern whose
//                payload (pattern-store.ts) is the one the FM-1's store holds is left out of the patterns and P-locks
//                sections (pattern 1: of the notes section and the P-locks): the FM-1 copies it from the store as it loads
//                the patch. An edited one stays in them (its content plays), and the FM-1's SAVE writes it over the stored
//                one
//   with flag bit 5: the device pages (pages.ts): u8 device count, then per device u8 kind: 0 a plain module, then u8 its
//                module index (the FM-1 makes its pages itself: its parameters in order, four to a page, named as in
//                defs.h); 2 (format 49, #518) a plain module with its own name (ModuleInst.name; not a Steps module, whose
//                record holds its name), then u8 its module index and its name (a text), its pages as kind 0's under that
//                name; 1 an assembly, then its name (a text: u8 length 0..NAME_MAX, ASCII) and u8 page count, per page its
//                name (text), u8 part (0-based), u8 parts, u8 the envelope drawn above it (1 + module index, 0 none), u8 row
//                count (1..PAGE_ROWS), per row u8 module index, u8 parameter index (bit 7: a setting of the poly group of
//                that Part, POLY_ROW_PARAMS; bit 6, format 35: the row's extras follow its label, ROW_MORE), its label
//                (text; format 51, D-1003: empty when it is the parameter's own name, and an empty page name is the device's),
//                and with bit 6 its extras (#357, #358): u8 n, n (u8 module index, u8 parameter index): the further
//                parameters the row sets to its value, then u8 k (0..ROW_NAMES_MAX), k texts: its positions' names (a
//                Selector's, position 1 first; capitals on the FM-1); on a poly row (bit 7; format 51, only the voices
//                row: polyTop) the extras are u8 top instead: the most voices the FM-1's VOICES row offers
//   with flag bit 8 (format 34; with the device pages, right after them): the device extras: u8 device count, then per
//                device u8 track (the device index of the Steps track that drives it, pages.ts Device.track; an assembly with
//                the track inside, #1202 K2: its own index, and it is that track's device; 0xFF none;
//                0xFE none, and it is an engine no keys cable reaches, KEYS_UNREACHED, #215: firmware before 1.9 reads it as
//                none, so any format carries it; 0x80 | t, KEYS_UNREACHED_TRACK, #633: the track t drives it through other
//                cables, and it is an engine no keys cable reaches: firmware before 1.10 reads it as no track),
//                u32 LE structure (an assembly's fingerprint, structure.ts; 0 a plain module), the name of the preset it was
//                set to (a text, AssemblyInst.preset; empty none), u8 n and n (u8 module index, u8 parameter byte as a page
//                row's): its card rows in canonical order (structure.ts rowOrder: the order of a preset's values; 0xFF 0xFF a
//                row the FM-1 has not got); n is 0 for a plain module; u8 m and m u8 module indices: the modules it is made
//                of (a plain module: itself; arming it on the FM-1 lets these hear Main's keys, #191); format 51 (D-1003): three
//                or more in one unbroken run are u8 MEMBER_RUN | m and u8 the first; format 67 (#1286): 128 members or more
//                are u8 MEMBER_WIDE, u8 m, u8 form (0: the m indices follow, 1: one run, u8 the first follows).
//                Format 84 adds form 2 for any count that needs it: m u16 LE indices.
//   with flag bit 6: the button kinds (buttons.ts): PANEL_BUTTONS.length u8 kinds (0 Gate, 1 Nothing, 2 Toggle, 3 Page),
//                then in button order per Toggle button u8 n (0..), n u8 module indices: the modules it bypasses (buttons.ts
//                toggleTargets); per Page button u8 n, n (u8 device, u8 page): its list, in the device pages section's
//                indices (binaryPage; pages that are gone are left out). A patch without it: every button is a Gate. The panel's switched-on mask holds a
//                switching Toggle as on while its targets are bypassed.
//   with flag bit 7 (format 33, the #139 follow-up): the Drum maps' row names: u8 count, then per Drum map in module order u8 module index,
//                DRUM_ROWS names of TRACK_NAME_MAX bytes (ASCII, zero padded; drumRowName: its own, else the default) for the
//                FM-1's SEQ page; format 64 (SLIM, D-1025) writes only the names that are not the row's default
//                (DRUM_MAP_DEFAULT, drumNamed): per Drum map u8 module index, u8 the rows it names (bit r: row r), then each of
//                those names as u8 length (0..TRACK_NAME_MAX) and its characters; the FM-1 shows the default for the others
//   with flag bit 1 (last but for the MIDI mappings: the FM-1 edits it in place): u8 count, then per macro range: u8 module
//                index, u8 pin (0 p1, 1 p2; bit 7, format 49: bipolar, RANGE_BIPOLAR), u8 parameter index, u8 low end, u8 high
//                end (0..255 of the parameter's range, octaves for a log one): the pin's value (0..1, or −1..1 when bipolar)
//                lands between the ends
//   format 65 (#1067, mapRecord), when the patch has MIDI learn mappings the FM-1 plays, no flag: the bytes after the macro
//                ranges (or where they would be) are u8 count (1..MAPS_MAX), then per mapping u8 source (CC 0..119, MAP_BEND
//                for pitch bend, MAP_NOTE + n for note n), u8 the row's module index, u8 its parameter byte, u8 low end, u8 high
//                end (0..255 of the row's range); the FM-1 edits it in place (MIDI learn on the FM-1, MAP)
//
// Type indices are the position in TYPE_ORDER (append only: the firmware has the same list in defs.h).
// Port indices are positions in ModuleDef.outputs / inputs (explicit ports first, then the `<param>_cv` inputs).

import { CODED_CHOICES, DEFS, delayLine, DELAY_LENGTH_DEFAULT, DEVICE_SR, DRUM_MAP_DEFAULT, DRUM_ROWS, drumRowName, LIMIT_AHEAD, PANEL_BUTTONS, RIGHT_IN, stuLineLen } from './modules';
import { KIND_CODE, kindOf, mainOf, switches, toggleEngaged, toggleTargets } from './buttons';
import { cableScaled, defaultMap, EDITOR_ONLY, flawOf, hasMorph, highModuleAllowed, isBipolar, isFlawless, MAX_MODULES, MAX_PARTS, MODULES_1_10, MODULES_1_26, PANEL_LABEL_KEYS, PANEL_LABEL_MAX, panelLabel, SOURCES, TRACK_NAME_MAX, trackName, validInstanceSeed, withinRange, type ModuleInst, type ParamDef, type Patch } from './patch';
import { countBytes, hasTiming, LOCK_ROWS_MAX, lockAtByte, lockIndexByte, noteWords, patternWords, rtByte, swingLevel, TRACK_NOTES_1_26, wordCount, type Pattern } from './track';
import { payloadIs } from './pattern-store';
import { LOCK_TARGETS_MAX, lockPlan, PATCH_LOCKS_MAX } from './locks';
import { deviceView, keysInto, LEGACY_POLY, MAX_POLY, MAX_POLY_VOICES, type DeviceGroup, VOICING_CABLE_INPUTS } from './poly';
import { devicesOf, isVoiceRow, NAME_MAX, type Device, type Page, type PageRow } from './pages';
import { allModules, assembliesOf, assemblyById, assemblyOf, chainHelpers, deviceModules, effectsOf, ownerOf, parentOf, ROW_NAMES_MAX } from './assembly';
import { structureAndRows } from './structure';
import { CPU, cpuEstimate, cpuSettings, planCosts, type CpuEstimate } from './cpu';
import { fittingSchedule, schedule, type Schedule } from './schedule';
import { instIsEngine } from './engines';
import { engineUnreached } from './arm';
import { rackPlan, rackTargets } from './rack-plan';
import { lengthMs, lengthReserved, PARKABLE, fitLines, READS } from './elastic';
export { lengthReserved, reserveLength } from './elastic';
import { longName, moduleTitle } from './labels';
import './device-shown';   // (what the FM-1 shows, for the device compile pass)
import { noteSource, sourceNote, type LearnSource } from './midi-learn';
import { voiceBytes } from './dx7-voice';
import { SPEAK_LINE, speakBytes } from './speak';
import { WT_BUILTIN, WT_TABLE_BYTES, wavetableBytes } from './wt-custom';
import { scaleArenaBytes, scaleBytes, SCALES_1_36 } from './scales';

export const TYPE_ORDER: string[] = Object.keys(DEFS).filter((t) => !EDITOR_ONLY.has(t));
/** bytes of a poly group record: parts, assign, legato, priority, five flaw bytes per part, the note source, the MIDI
 * channel (0 = the device's), the lowest and the highest key (engine.h ENG_GROUP_REC) */
export const GROUP_REC = 4 + 5 * MAX_PARTS + 4;
/** bytes of the panel section before format 64 (engine.h ENG_PANEL_BYTES): two masks and the labels (since: panelBytes) */
export const PANEL_BYTES = 4 + PANEL_LABEL_KEYS.length * PANEL_LABEL_MAX;
import { COPIES_1_45, COPIES_1_47, FORMAT_CABLE16, FORMAT_NMOD9, LEGACY_CABLES, MAX_CABLES, MAX_COPIES, MAX_PATCH_BYTES, NMOD9_MAX, PATCH_HALF } from './patch-limits';
export { FORMAT_CABLE16, FORMAT_NMOD9, LEGACY_CABLES, MAX_CABLES, MAX_PATCH_BYTES, NMOD9_MAX, PATCH_HALF };
export const VERSION = FORMAT_NMOD9; // 84: 255..320 modules, always packed with grouped cables.
/**
 * The lowest format the encoder writes: a patch that uses no parameter appended after it (ParamDef.since past it: a value
 * off its default on either morph side, a pin, macro range, input route or card row on it) is written in this format, its
 * records with this format's parameter counts, so an appended parameter costs bytes only in the patches that use it. The
 * FM-1 reads such a binary as it reads any older one (engine.c eng_npar: the rest at their defaults). Format 47's filter
 * `osc` is the first parameter written this way.
 */
export const WRITE_FLOOR = 46;
/** the formats past WRITE_FLOOR that only add something the encoder writes when the patch uses it (format 48: the patterns
 * and songs, flag bit 10; format 50: a note word's bit 31, NOTE_WRAP; format 51: counted records, when the patch would not
 * fit otherwise, COUNTED; format 59: stored pattern links, flag bit 15; format 60: trig conditions, FORMAT_CONDS; format
 * 61: a cable into a Part's priority input, FORMAT_PRIORITY_CABLE; format 62: the 1.19 module types, FORMAT_1_19; format
 * 63: the 1.20 module types, FORMAT_1_20; format 64: the EQ module, and the shorter panel labels, cables and Drum map row
 * names when the patch would not fit otherwise, FORMAT_1_22, SLIM; format 66: the FX rack, FORMAT_RACK; format 67: the
 * 1.27 things, FORMAT_1_27, uses127); every other format past WRITE_FLOOR appends parameters (ParamDef.since) */
export const SECTION_FORMATS: Record<number, string> = { 48: 'patterns and songs', 50: 'notes tied across the loop point', 51: 'counted records', 52: 'the Harmonizer module', 53: 'chained Harmonizer keys routes', 54: 'factory pattern origins', 55: 'master FX stages', 56: 'the linear envelope fall', 57: 'the ADS envelope', 58: 'the oscillator start phase', 59: 'stored pattern links', 60: 'trig conditions', 61: 'note priority on a cable', 62: 'the 1.19 modules', 63: 'the 1.20 features', 64: 'the EQ module and the shorter panel labels, cables and row names', 65: 'MIDI learn mappings', 66: 'FX drawers', 67: 'more than 128 modules', 71: 'the DX7 module', 72: 'the Stereo utility module', 73: 'the Note Out module, cable gains and flams', 74: 'the Speak module', 75: 'the Sampler module', 76: 'the Quantizer\'s new and custom scales', 77: 'the shorter device page names, labels and position names', 79: 'a pattern\'s own swing and a song entry\'s repeat count', 80: 'SWING NOTE', 81: 'recorded knob motion', 82: 'packed binaries and more than 254 module copies', 83: 'more than 255 cables', 84: 'more than 254 modules' };
/** the flag (u16 at offset 6) of the P-locks section (format 49, #524) */
export const FLAG_LOCKS = 2048;

/** the P-locks section's bytes (see the top of this file; locks.ts lockPlan), [] when no lock plays (`dev`: the device form, without
 * the linked patterns the binary leaves out). A row those patterns lock that decides how much of its line a Delay reads
 * (elastic.ts READS) is written all the same, after the others and with no lock on it: the FM-1 sizes the lines before it
 * has the stored patterns */
export function lockRecord(source: Patch, dev: Patch): number[] {
  const plan = lockPlan(source, dev);
  const locks = (m: ModuleInst): number => (m.locks?.length ?? 0) + (m.patterns ?? []).reduce((n, x) => n + (x?.locks?.length ?? 0), 0);
  const whole = new Map(source.modules.flatMap((m) => (m.type === 'steps' && locks(m) ? [[m.id, m]] : [])));
  if (dev.modules.some((m) => whole.has(m.id) && locks(m) < locks(whole.get(m.id)!))) {
    let targets = plan.reduce((n, t) => n + t.rows.length, 0);
    for (const t of lockPlan(source, { ...dev, modules: dev.modules.map((m) => whole.get(m.id) ?? m) })) {
      const own = plan.find((x) => x.track === t.track) ?? { track: t.track, rows: [], pats: [] };
      for (const row of t.rows) {
        if (!row.some(([i, j]) => dev.modules[i].type === 'delay' && READS.includes(DEFS.delay.params[j].name))
          || own.rows.some(([[i, j]]) => i === row[0][0] && j === row[0][1]) || own.rows.length >= LOCK_ROWS_MAX || targets >= LOCK_TARGETS_MAX) continue;
        own.rows.push(row);
        targets++;
      }
      if (own.rows.length && !plan.includes(own)) plan.push(own);
    }
    plan.sort((a, b) => a.track - b.track);
  }
  if (!plan.length) return [];
  const out: number[] = [plan.length];
  for (const t of plan) {
    out.push(t.track, t.rows.length);
    for (const r of t.rows) out.push(r.length, ...r.flat());
    out.push(t.pats.length);
    for (const x of t.pats) {
      out.push(x.p, x.locks.length);
      for (const l of x.locks) {
        const v = toQ16(l.value);
        out.push(lockAtByte(l.at, l.motion), lockIndexByte(l.row, l.motion), v & 0xff, (v >>> 8) & 0xff, (v >>> 16) & 0xff, (v >>> 24) & 0xff);
      }
    }
  }
  return out;
}
/** the format of the stored pattern links section (#901), and its flag (u16 at offset 6: header byte 7, bit 7) */
export const FORMAT_LINKS = 59;
export const FLAG_LINKS = 1 << 15;
/**
 * The pattern store a binary is written for (the links section): `assume` (the budget, and a binary meant for no FM-1 in
 * particular) holds every link's pattern as the link last saw it; `unknown` (an FM-1 with a store whose list has not been
 * read) holds every linked id, contents unknown; `none` (an FM-1 without a store) holds nothing and takes no links section;
 * `every` (an FM-1 that stores every pattern 2..64, protocol.ts FEATURE25_PATTERNS_STORED, #1202) holds every pattern of the
 * patch that has content, each a clean link (to a stand-in id where the patch links none: for the budget and a binary's
 * length only, never sent; device.ts sends the real ids); `spill` (such an FM-1 that reads format 67, FEATURE5_FORMAT_67,
 * #1292) the same, and pattern 1 too when the patch cannot hold it (layout); else what the FM-1 holds: each stored id's
 * payload hash.
 */
export type LinkStore = 'assume' | 'unknown' | 'none' | 'every' | 'spill' | ReadonlyMap<number, number>;
/** the patterns (1..63, 0-based) some Steps track of `dev` (a device form) has: the ones a FEATURE25_PATTERNS_STORED FM-1
 *  stores and links */
export const patternsWithContent = (dev: Patch): number[] =>
  [...new Set(dev.modules.flatMap((m) => (m.type === 'steps' ? (m.patterns ?? []).flatMap((x, i) => (x ? [i + 1] : [])) : [])))].sort((a, b) => a - b);
/** pattern 1 of some Steps track of `dev` (a device form) has notes or P-locks: what an FM-1 that spills pattern 1 stores
 *  when the patch cannot hold it (#1292) */
export const patternOneHasContent = (dev: Patch): boolean => dev.modules.some((m) => m.type === 'steps' && (!!m.notes?.length || !!m.locks?.length));
/**
 * The links a binary for `store` carries (`dev`: the device form): every link to an id the store holds, ascending; and the
 * linked patterns it leaves out (`refs`): those whose payload the store holds as it is (its hash is the link's and the
 * store's). A link to an id the store has not got is left out, its pattern written as any other. With `every` and `spill`
 * each pattern 2..64 with content is a link and a reference, and pattern 1 too with `one` (a `spill` patch that cannot hold
 * it, layout), and no other pattern is linked.
 */
export function linkPlan(source: Patch, dev: Patch, store: LinkStore, one = false): { entries: [number, number][]; refs: number[] } {
  const links = source.modules.find((m) => m.type === 'fm1')?.seq?.links;
  if (store === 'every' || store === 'spill') {
    const refs = [...(one && patternOneHasContent(dev) ? [0] : []), ...patternsWithContent(dev)];
    return { entries: refs.map((p) => [p, links?.[p]?.id ?? 1]), refs };
  }
  const plan: { entries: [number, number][]; refs: number[] } = { entries: [], refs: [] };
  if (!links || store === 'none') return plan;
  for (const [k, l] of Object.entries(links)) {
    const p = Number(k);
    if (typeof store === 'object' && !store.has(l.id)) continue;
    plan.entries.push([p, l.id]);
    const stored = store === 'assume' ? l.hash : store === 'unknown' ? undefined : store.get(l.id);
    if (stored === l.hash && payloadIs(source, p, l.hash, dev)) plan.refs.push(p);
  }
  plan.entries.sort((a, b) => a[0] - b[0]);
  return plan;
}
/** the stored pattern links section's bytes (see the top of this file), [] without links */
export const linkRecord = (entries: [number, number][]): number[] =>
  entries.length ? [entries.length, ...entries.flatMap(([p, id]) => [p, id & 0xff, id >> 8])] : [];
/** a device form without patterns `refs` (0-based; 0: pattern 1's notes and P-locks) on any track: what the binary leaves
 *  to the store */
function withoutPatterns(dev: Patch, refs: number[]): Patch {
  return { ...dev, modules: dev.modules.map((m) => {
    if (m.type !== 'steps') return m;
    let out = m;
    if (refs.includes(0) && (m.notes || m.locks)) {
      const { notes: _n, locks: _l, ...rest } = out;
      out = rest;
    }
    if (!out.patterns?.some((_, i) => refs.includes(i + 1))) return out;
    const pats = out.patterns.map((x, i) => (refs.includes(i + 1) ? null : x));
    while (pats.length && pats[pats.length - 1] === null) pats.pop();
    const { patterns: _p, ...rest } = out;
    return pats.length ? { ...rest, patterns: pats } : rest;
  }) };
}
/**
 * The 1.9 format (#518, #519): the one format change of release 1.9. Everything it adds is written only when a patch
 * uses it, so a patch without it stays in an older format an FM-1 with older firmware plays: parameters appended with
 * `since: FORMAT_1_9`, values past a top that grew with it (`grew.since`), and what `uses19` lists. Later 1.9 work
 * extends this format (its parameters carry `since: FORMAT_1_9`, its other uses go into uses19), never a new one.
 */
export const FORMAT_1_9 = 49;
/**
 * The 1.10 format (#384): release 1.10's format change. A note tied across the loop point (track.ts StepNote.wrap, a
 * drone among them) sets bit 31 of its word, which only format 50 has. A patch without one stays in an older format.
 * Later 1.10 work extends this format, never a new one.
 */
export const FORMAT_1_10 = 50;
/**
 * The 1.11 format (#667): release 1.11's format change. A module record carries its parameter count (COUNTED) and leaves
 * out the parameters after it, which are at their defaults; it leaves out what is at its usual value elsewhere too: the
 * attenuverters and matrix at their template, the morph B values equal to A, a row label or page name that repeats a
 * name the FM-1 has, a cable's fourth byte, a run of member indices (D-1000..D-1004). The encoder writes it for a patch that uses something of 1.11
 * (a parameter appended with `since: FORMAT_1_11`) or that would not fit the FM-1's bytes in an older format, so every
 * other patch stays in the format an FM-1 with 1.10 firmware plays. Later 1.11 work extends this format, never a new one.
 */
export const FORMAT_1_11 = 51;
/**
 * The 1.12 format (#598): release 1.12's format change. It adds the Harmonizer module (ModuleDef.since), which a group may
 * take its notes from. A patch without one stays in an older format. Later 1.12 work extends this format (parameters
 * appended with `since: FORMAT_1_12`, other uses in uses112), never a new one.
 */
export const FORMAT_1_12 = 52;
/** the first format whose module records carry their parameter count (engine.c ENG_COUNTED) */
export const COUNTED = FORMAT_1_11;
/**
 * The parameters module `m`'s record holds in a binary of format `v`: before COUNTED, every parameter of its type in that
 * format (paramsAt); since, those up to the last one off its default on either morph side (`morph`: the patch has a B set),
 * so the record leaves out the trailing ones at their defaults, and at least the first `keep` (fm1Rows: the ones the FM-1
 * can change in its binary, so a knob or a preset there never makes it grow). Compared as written (Q16.16), as the FM-1
 * reads them.
 */
export function storedParams(m: ModuleInst, v: number, morph: boolean, keep = 0): ParamDef[] {
  const ps = paramsAt(m.type, v);
  if (v < COUNTED) return ps;
  let n = ps.length;
  for (; n > Math.min(keep, ps.length); n--) {
    const pd = ps[n - 1], d = toQ16(pd.default);
    const a = m.params[pd.name] ?? pd.default;
    if (toQ16(a) !== d || (morph && toQ16(m.paramsB?.[pd.name] ?? a) !== d)) break;
  }
  return ps.slice(0, n);
}
/** what a patch uses of FORMAT_1_11 besides its parameters (`dev`: its device form): a cable into a Part's assign or
 * unison input (#681; firmware before 1.11 refuses a cable into a port it does not know); a VOICES row with a top (polyTop:
 * firmware before 1.11 reads no extras on a poly row); more than 64 modules (#721: firmware before 1.11 takes 64) */
function uses111(source: Patch, dev: Patch): boolean {
  if (dev.modules.length > MODULES_1_10) return true;
  const parts = new Set(dev.modules.filter((m) => m.type === 'part').map((m) => m.id));
  if (dev.cables.some((c) => parts.has(c.to.module) && VOICING_CABLE_INPUTS.includes(c.to.port))) return true;
  if (!(source.assemblies ?? []).some((a) => a.params.some((r) => r.top !== undefined))) return false;
  return deviceSection(source, dev).some((d) => d.pages.some((pg) => pg.rows.some((r) => {
    const m = dev.modules.find((x) => x.id === r.module);
    return !!m && polyTop(rowParam(m.type, r.param), r) > 0;
  })));
}
/** what a patch uses of FORMAT_1_12 besides its parameters (`dev`: its device form): a module of a type added with it (the
 * Harmonizer, #598) */
function uses112(dev: Patch): boolean {
  return dev.modules.some((m) => (DEFS[m.type]?.since ?? 0) >= FORMAT_1_12);
}
/**
 * The 1.19 format (#1018, #1019): release 1.19's format change. It adds module types (ModuleDef.since: the Low pass gate,
 * then the Limiter). A patch is written in it only when such a module reaches the FM-1's patch, so every other patch keeps
 * its lower format. Later 1.19 work extends this format (new types with `since: FORMAT_1_19`, other uses in uses119),
 * never a new one.
 */
export const FORMAT_1_19 = 62;
/** what a patch uses of FORMAT_1_19 (`dev`: its device form): a module of a type added with it (the Low pass gate, the Limiter) */
function uses119(dev: Patch): boolean {
  return dev.modules.some((m) => (DEFS[m.type]?.since ?? 0) >= FORMAT_1_19);
}
/**
 * The 1.20 format: release 1.20's one format change, shared by everything in the release that needs one (D-1022). It
 * appends the Arpeggiator's `swing` and lets its `rate` reach the bar rates (ParamDef.since / grew, #1010, #1012), takes
 * the module types added with it (ModuleDef.since: the Euclid, #1018) and Steps notes' timing words (#675, #677). A patch
 * is written in it only when it uses one of these.
 */
export const FORMAT_1_20 = 63;
/** what a patch uses of FORMAT_1_20 besides its parameters (`dev`: its device form): a module of a type added with it, a
 * Steps note with a ratchet or micro timing (a timing word), in any pattern */
function uses120(dev: Patch): boolean {
  return dev.modules.some((m) => (DEFS[m.type]?.since ?? 0) >= FORMAT_1_20 ||
    (m.type === 'steps' && [m.notes, ...(m.patterns ?? []).map((x) => x?.notes)].some((ns) => ns?.some(hasTiming))));
}
/**
 * The format of the release after 1.21 (D-1025): the EQ module appended after the Euclid, written only by a patch that
 * has one; and the panel labels, cables and Drum map row names in fewer bytes (SLIM). A patch is written in it only when
 * it uses one of those types or fits the FM-1's bytes in no older format (layout).
 */
export const FORMAT_1_22 = 64;
/** what a patch uses of FORMAT_1_22 (`dev`: its device form): a module of a type added with it (the EQ) */
function uses122(dev: Patch): boolean {
  return dev.modules.some((m) => (DEFS[m.type]?.since ?? 0) >= FORMAT_1_22);
}
/**
 * The format of the release after 1.22 (D-1027): the MIDI learn mappings, the binary's last section (mapRecord, #1067).
 * A patch with MIDI learn is written in it, any binding (one only the editor plays costs no byte, and the format is
 * decided without the device pages); every other patch keeps its lower format. It has SLIM's layout.
 */
export const FORMAT_1_23 = 65;
/**
 * The format of 1.26.3 (#1214): flag bit 14 holds the FX rack (rackRecord) instead of the master FX bus. A patch with an
 * effect or an FX drawer the device pages list is written in it; every other patch keeps its lower format. The FM-1 still
 * reads a master FX bus of formats 55..65 (engine.c fx_load); the editor turns one into FX drawers as it opens the patch.
 */
export const FORMAT_RACK = 66;
/**
 * The format of 1.27 (D-281, as D-1022): more than MODULES_1_26 modules (#1286; a device of 128 members or more takes
 * MEMBER_WIDE), stereo mode and the effects' `r` jacks (#1141), patterns of more than TRACK_NOTES_1_26 words (countBytes)
 * and a link of pattern 1 (#1292). A patch that uses a 1.27 thing (uses127; a link of pattern 1: layout) is written in it;
 * every other patch keeps its lower format, and firmware without feature bit 36 (protocol.ts FEATURE5_FORMAT_67) is told to
 * update. It has SLIM's layout, and the side section right after the cables (sideRecord).
 */
export const FORMAT_1_27 = 67;
/** The format of 1.28 (D-1040's rule, #1311): the Harmonizer's `invkeys` appended (ParamDef.since). Only a patch that
 *  turns it on is written in it; it has format 67's layout */
export const FORMAT_1_28 = 68;
/** The format of 1.28.1 (D-1040's rule, #1329): the Harmonizer's `retrig` appended (ParamDef.since). Only a patch that
 *  turns it on is written in it; it has format 67's layout */
export const FORMAT_1_28_1 = 69;
/** The format of 1.29 (D-1040's rule, #1337): the Freq shifter's `pm` input and `pm` parameter appended (PortDef.since,
 *  ParamDef.since). Only a patch that cables that input or turns that parameter is written in it; it has format 67's layout */
export const FORMAT_1_29 = 70;
/** The format of 1.30 (D-1040's rule, #1338): the DX7 module type (ModuleDef.since), its voice in the record's data. Only a
 *  patch with a DX7 is written in it (typesSince); it has format 67's layout */
export const FORMAT_1_30 = 71;
/** The format of 1.31 (D-1040's rule, #1324): the Stereo utility module type (ModuleDef.since). Only a patch with one is
 *  written in it (typesSince); it has format 67's layout */
export const FORMAT_1_31 = 72;
/** The format of 1.33 (D-1040's rule, D-1046): the Note Out module type (ModuleDef.since), the cables' gains and offsets
 *  in the side section (#1475, sideRecord), the Waveshaper's `dc` appended (ParamDef.since, #1469), the patch's own
 *  wavetables (#1473, wavetableRecord), the Steps `flam` parameter (ParamDef.since) and a Steps note's flam (track.ts
 *  FLAM_CODE in its timing word). Only a patch with a Note Out, a scaled cable (Cable.gain), a Waveshaper with `dc` on,
 *  its own wavetables, a Wavetable on a custom bank or a flam is written in it (typesSince, cableScaled, usesWavetables,
 *  usesFlam); otherwise it has format 67's layout */
export const FORMAT_1_33 = 73;
/** The format of 1.34 (D-1040's rule, #1553): the Speak module type (ModuleDef.since), its phoneme string the record's
 *  data (speak.ts). Only a patch with a Speak is written in it (typesSince); otherwise it has format 67's layout */
export const FORMAT_1_34 = 74;
/** The format of 1.36 (D-1702): the Sampler (D-1612): the Sampler module type (ModuleDef.since). Only a patch with one is written in
 *  it (typesSince); it has format 74's layout */
export const FORMAT_1_36 = 75;
/** The format of 1.39 (D-1040's rule, #1710): the Quantizer's custom scales after the wavetables in the tables section
 *  (tablesRecord) and its scales past the eleven of format 75. Only a patch with custom scales or a Quantizer on one of
 *  those scales is written in it (usesScales); otherwise it has format 75's layout */
export const FORMAT_1_39 = 76;
/** The format of 1.40 (D-1040's rule, D-1707): the label rules of the device pages section (deviceRecord). A patch is
 *  written in it when no older form fits the FM-1's bytes (layout's LABEL_RULES form: rules P, T and C; then its TABLE form:
 *  also the text table, rule D), or when it needs the format for something else */
export const FORMAT_1_40 = 77;
/** The format of 1.41 (D-1040's rule, #1830): the Quantizer's `root` input and its `move` and `order` rows appended
 *  (PortDef.since, ParamDef.since). Only a patch that cables that input or turns one of those rows off its default is
 *  written in it; it has format 77's layout */
export const FORMAT_1_41 = 78;
/** The format of 1.43 (#1898): a pattern's own swing level in the top half of its rate byte (track.ts rtByte) and a song
 *  entry's repeat count in bits 6..7 of its pattern byte, in the patterns and songs section (patternRecord). Only a patch
 *  with one is written in it (usesSwingRepeat); its bytes read the same in every format */
export const FORMAT_1_43 = 79;
/** a pattern of the patch has its own swing, or a song entry a repeat count (format 79) */
export const usesSwingRepeat = (source: Patch, dev: Patch): boolean =>
  dev.modules.some((m) => m.patterns?.some((x) => x?.swing !== undefined)) || !!source.modules.find((m) => m.type === 'fm1')?.seq?.songs?.some((s) => s.some((e) => (e.times ?? 1) > 1));
/** The format of 1.44 (#1930): SWING NOTE, a track's 8THS mask after its pattern count in the patterns and songs section
 *  (patternRecord, PAT_8THS). Only a patch with a SWING NOTE of 8THS is written in it (usesSwing8); its bytes read the
 *  same in every format */
export const FORMAT_1_44 = 80;
/** bit 7 of a track's pattern count in the patterns section (format 80, engine.h ENG_PAT_8THS): a u64 LE mask follows,
 *  bit 0 the track's SWING NOTE is 8THS, bit p its pattern p + 1 (one with its own swing) has its own 8THS */
export const PAT_8THS = 0x80;
/** a Steps track's SWING NOTE mask as the patterns section writes it (PAT_8THS; `pats`: its patterns 2.. as written) */
export function swing8Mask(m: ModuleInst, pats: readonly (Pattern | null)[] = m.patterns ?? []): bigint {
  let mask = m.swingNote === 8 ? 1n : 0n;
  pats.forEach((x, k) => {
    if (x?.swing !== undefined && x.swingNote === 8) mask |= 1n << BigInt(k + 1);
  });
  return mask;
}
/** a track of the patch has a SWING NOTE of 8THS (format 80) */
export const usesSwing8 = (dev: Patch): boolean => dev.modules.some((m) => m.type === 'steps' && swing8Mask(m) !== 0n);
/** A patch with recorded motion needs an FM-1 that reads it even if its only points live in a linked pattern. */
export const FORMAT_MOTION = 81;
/**
 * The format whose binaries can be packed (#1450, engine.h ENG_PACKED): bit 7 of the poly group count (PACKED_BIT) says so, and
 * one without it has format 81's layout, so a later format's patch can be either. Packed: a poly group's record leaves out the
 * parts with no flaws after the last one with some (groupBytes), the group numbers take 4 bits a module, a record's parameters
 * are a 2-bit code each and then the values they mark (pack.ts), and the cables are always grouped, a port past 14 and a count
 * past 14 in a byte of their own (cableBytes). Written only when no older form fits the FM-1's bytes.
 */
export const PACKED = 82, PACKED_BIT = 0x80;
const flawParts = (cfg: DeviceGroup['cfg']): number => {
  let n = MAX_PARTS;
  while (n && isFlawless(flawOf(cfg, n - 1))) n--;
  return n;
};
/** bytes of the poly groups' records and the modules' group numbers (`packed`: the group's settings, its note source, channel
 * and keys, u8 the parts whose flaws follow, theirs; then the numbers, an even module's in the low 4 bits) */
const groupBytes = (dg: DeviceGroup[], modules: number, packed: boolean): number =>
  !dg.length ? 0 : packed ? dg.reduce((n, g) => n + 9 + 5 * flawParts(g.cfg), 0) + Math.ceil(modules / 2) : GROUP_REC * dg.length + modules;
/** a packed record's parameters: their codes, four to a byte from the lowest bits, then the values' bytes */
function packParams(m: ModuleInst, ps: ParamDef[]): number[] {
  const codes: number[] = new Array(Math.ceil(ps.length / 4)).fill(0), out: number[] = [];
  ps.forEach((pd, j) => {
    const { code, bytes } = packValue(toQ16(m.params[pd.name] ?? pd.default), toQ16(pd.default));
    codes[j >> 2] |= code << 2 * (j & 3);
    out.push(...bytes);
  });
  return [...codes, ...out];
}
/** the bytes the budget keeps in a packed binary for the values the FM-1 can change (`edits`: fm1Edits): each can grow to
 * its parameter's most bytes there (pack.ts packRoom), so a knob or a preset on the FM-1 never finds the patch full */
function packedRoom(p: Patch, edits: Map<number, Set<number>>): number {
  let n = 0;
  for (const m of p.modules) for (const j of edits.get(m.id) ?? []) {
    const pd = DEFS[m.type].params[j];
    n += Math.max(0, packRoom(pd) - packValue(toQ16(m.params[pd.name] ?? pd.default), toQ16(pd.default)).bytes.length);
  }
  return n;
}
export const usesMotion = (source: Patch): boolean => source.modules.some((m) => m.type === 'steps' &&
  (m.locks?.some((l) => l.motion !== undefined) || m.patterns?.some((p) => p?.locks?.some((l) => l.motion !== undefined))));
/** the first format with the label rules (engine.h ENG_LABELS): every binary of it has rules P, T and C; the text table
 *  only when its device count says so (DEV_TABLE) */
export const LABEL_RULES = FORMAT_1_40;
/** a text of the device pages section from format 77 (engine.h ENG_TEXT_TYPE, ENG_TEXT_REF): its u8 length (0..NAME_MAX)
 *  and its characters, or one byte: TEXT_TYPE | form, the type name of its module (rule T: a named module device's own
 *  module, an assembly device's first member, a page's first row's module), or TEXT_REF | i, entry i of the text table
 *  (rule D). The FM-1 draws every name in capitals, so it shows defs.h's name for any form; the form keeps the editor's
 *  case for read-back: TYPE_FORMS[form] of the type's label */
export const TEXT_TYPE = 0x40, TEXT_REF = 0x80;
export const TYPE_FORMS: ((label: string) => string)[] = [(s) => s, (s) => s.toLowerCase(), (s) => s.toUpperCase()];
/** bit 7 of the device pages section's device count (format 77, engine.h ENG_DEV_TABLE): the text table follows the
 *  count: u8 n (1..TABLE_MAX), n texts (u8 length 1..NAME_MAX and its characters) */
export const DEV_TABLE = 0x80, TABLE_MAX = 127;
/** bit 7 of a row's position names count (format 77, engine.h ENG_NAMES_BUILT): the names are the first count & 0x7F
 *  choices of a module parameter (rule C), and u8 type, u8 parameter follow instead of the texts (defs.h pchoice) */
export const NAMES_BUILT = 0x80;
/** the type name text `type`'s module gives in TEXT_TYPE | form (TYPE_FORMS) */
export const typeText = (type: string, form: number): string => deviceText(TYPE_FORMS[form]?.(DEFS[type].label) ?? '');
/** text `s` (as written: deviceText) as a type name byte: TEXT_TYPE | the form of `type`'s label it is, else s itself
 *  (rule T; only a label the FM-1's font draws whole, so defs.h's name, the label in capitals, is what it shows) */
const typeByte = (s: string, type: string | undefined): number | string => {
  const label = type === undefined ? '' : DEFS[type].label;
  const form = s && label && deviceText(label) === label ? TYPE_FORMS.findIndex((_, k) => typeText(type!, k) === s) : -1;
  return form < 0 ? s : TEXT_TYPE | form;
};
/** every choice parameter whose names defs.h holds (not a list the firmware writes by code, CODED_CHOICES): type index,
 *  parameter index and its names as the FM-1 has them (pchoice: in capitals) */
let choiceLists: { t: number; j: number; names: string[] }[] | undefined;
const builtLists = (): { t: number; j: number; names: string[] }[] => choiceLists ??= TYPE_ORDER.flatMap((type, t) => DEFS[type].params.flatMap((pd, j) => {
  if (!pd.choices) return [];
  const names = pd.choices.map((c) => String(c).toUpperCase());
  return CODED_CHOICES.some((c) => c.list.length === names.length && c.list.every((x, i) => x.toUpperCase() === names[i])) ? [] : [{ t, j, names }];
}));
/** [type index, parameter index] of a parameter whose first names.length choices are `names` (as written: deviceText of
 *  the capitals), `own` (the row's) first; undefined when none is (rule C) */
export function builtinNames(names: string[], own?: [number, number]): [number, number] | undefined {
  const starts = (x: { names: string[] }): boolean => x.names.length >= names.length && names.every((n, i) => n === x.names[i]);
  const lists = builtLists();
  const mine = own && lists.find((x) => x.t === own[0] && x.j === own[1]);
  const hit = mine && starts(mine) ? mine : lists.find(starts);
  return names.length && hit ? [hit.t, hit.j] : undefined;
}
/** the first format whose appended parameters (ParamDef.since) a plain module's device does not keep in its record at
 *  their defaults (fm1Edits, D-1049): such a parameter costs bytes only in a patch that sets it, as in any binary of an
 *  older format, and the FM-1 grows the record when one is turned there (engine.c eng_rec_grow). The parameters appended
 *  before stay kept (D-299), so every binary written before 1.33 keeps its bytes */
export const PLAIN_UNKEPT = FORMAT_1_33;
/** bits 2 and 3 of a side section entry's second byte (format 73, #1475; engine.h ENG_SIDE_GAIN, ENG_SIDE_OFFSET): an
 *  i32 LE gain (Q16.16) follows, then an i32 LE offset (Q16.16) */
export const SIDE_GAIN = 4, SIDE_OFFSET = 8;
/** flag bit 2 in format 73 (#1473): the patch's wavetables follow the morph B set (tablesRecord), from format 76 its custom
 *  scales after them (#1710). Before format 73 the same bit marks the disabled-input masks (FLAG_INPUTS), which nothing
 *  writes since fixed links became permanent */
export const FLAG_WAVETABLES = 4;
/** the tables section of a binary of format v (the header's top comment): format 73..75 the wavetables (wt-custom.ts
 *  wavetableBytes) when the patch has some; from format 76 the wavetables (maybe none) then the custom scales (scales.ts
 *  scaleBytes) when it has either; else empty (`dev`: its device form) */
export function tablesRecord(dev: Patch, v: number): number[] {
  if (v >= FORMAT_1_39) return dev.wavetables?.length || dev.scales?.length ? [...wavetableBytes(dev.wavetables ?? []), ...scaleBytes(dev.scales ?? [])] : [];
  return v >= FORMAT_1_33 && dev.wavetables?.length ? wavetableBytes(dev.wavetables) : [];
}
/** the patch needs format 73 for its wavetables: it has some, or a Wavetable's bank (either morph side) is a custom one,
 *  which firmware before it would play as its last built-in bank (`dev`: its device form) */
export const usesWavetables = (dev: Patch): boolean =>
  !!dev.wavetables?.length || dev.modules.some((m) => m.type === 'wavetable' && [m.params.bank, m.paramsB?.bank].some((b) => b !== undefined && Math.round(b) >= WT_BUILTIN));
/** the patch needs format 76 for its scales (#1710): it has custom scales, or a Quantizer's scale (either morph side) is
 *  one added in format 76, which firmware before it would play as its last scale, octaves (`dev`: its device form) */
export const usesScales = (dev: Patch): boolean =>
  !!dev.scales?.length || dev.modules.some((m) => m.type === 'quant' && [m.params.scale, m.paramsB?.scale].some((s) => s !== undefined && Math.round(s) >= SCALES_1_36));
/** the newest format that added the type of a module this patch has (ModuleDef.since), 0 when none (`dev`: its device form) */
export const typesSince = (dev: Patch): number => Math.max(0, ...dev.modules.map((m) => DEFS[m.type]?.since ?? 0));
/** a Steps note with a flam (FORMAT_1_33), in any pattern (`dev`: its device form) */
const usesFlam = (dev: Patch): boolean =>
  dev.modules.some((m) => m.type === 'steps' && [m.notes, ...(m.patterns ?? []).map((x) => x?.notes)].some((ns) => ns?.some((n) => n.flam)));
/** bit 6 of a record's count byte (format 67, #1141; engine.h ENG_REC_STEREO): the module runs in stereo mode */
export const REC_STEREO = 0x40;
/** module m of a device form runs in stereo mode (#1141): ModuleInst.stereo on an eligible type outside every poly group
 *  (engine.ts and feeds.ts count its two copies alike) */
export const stereoIn = (m: ModuleInst, groups: readonly DeviceGroup[]): boolean => !!m.stereo && !!DEFS[m.type].stereo && !groups.some((g) => g.modules.has(m.id));
/** what a patch uses of FORMAT_1_27 (`dev`: its device form, `groups` its poly groups): more than 128 modules, or a device
 * of more than 127 members (MEMBER_WIDE: a plain count of 128 reads as a run before 1.27; only 128 modules without Main
 * can make one); a module in stereo mode, a cable into an appended `r` input (the Delay's, the Reverb's, the Chorus's:
 * modules.ts RIGHT_IN but the Output's) or out of the Reverb's `r` output (#1141); a pattern of more than TRACK_NOTES_1_26
 * words the binary holds (#1292) */
export function uses127(source: Patch, dev: Patch, groups: readonly DeviceGroup[] = deviceView(source, true).groups): boolean {
  if (dev.modules.length > MODULES_1_26) return true;
  if (dev.modules.some((m) => m.type === 'steps' && [m.notes, ...(m.patterns ?? []).map((x) => x?.notes)].some((ns) => wordCount(ns) > TRACK_NOTES_1_26))) return true;
  const typeOf = new Map(dev.modules.map((m) => [m.id, m.type]));
  if (dev.modules.some((m) => stereoIn(m, groups)) || dev.cables.some((c) => {
    const to = typeOf.get(c.to.module)!;
    return (c.to.port === RIGHT_IN[to] && to !== 'output') || (c.from.port === 'r' && typeOf.get(c.from.module) === 'reverb');
  })) return true;
  if (dev.modules.length <= 0x7f) return false;
  const ids = new Set(dev.modules.map((m) => m.id));
  return deviceSection(source, dev).some((d) => {
    const a = d.asm === undefined ? undefined : assemblyById(source, d.asm);
    return !!a && deviceModules(source, a).filter((id) => ids.has(id)).length > 0x7f;
  });
}
/** the cables in the binary's order (`p`: the device form): grouped by the module they go into (cablesGrouped), else the
 *  patch's order */
const cableOrder = (p: Patch, v: number, packed: boolean): Patch['cables'] =>
  packed || cablesGrouped(p, v) ? p.modules.flatMap((m) => p.cables.filter((c) => c.to.module === m.id)) : p.cables;
/** format 67's side section (#1141), right after the cables, in every binary of the format: u8 n, then per listed cable in
 *  the binary's cable order u8 its place there, u8 its side (1 L, 2 R); a side between two mono modules is left out (it
 *  means nothing there). Format 73 (#1475) lists a scaled cable too (cableScaled): side 0 when it has none, bit 2 of that
 *  byte (SIDE_GAIN) with its gain and bit 3 (SIDE_OFFSET) with its offset, each an i32 LE (Q16.16) after it, gain first.
 *  Format 83 widens the count and each index to u16 LE. [] before format 67 (`p`: the device form) */
export function sideRecord(p: Patch, groups: readonly DeviceGroup[], v: number, packed = false): number[] {
  if (v < FORMAT_1_27) return [];
  const st = new Set(p.modules.filter((m) => stereoIn(m, groups)).map((m) => m.id));
  const wide = v >= FORMAT_CABLE16;
  const out = wide ? [0, 0] : [0];
  let count = 0;
  const q32 = (x: number): number[] => { const q = toQ16(x); return [q & 255, q >> 8 & 255, q >> 16 & 255, q >>> 24]; };
  cableOrder(p, v, packed).forEach((c, i) => {
    const side = c.side && (st.has(c.from.module) || st.has(c.to.module)) ? (c.side === 'l' ? 1 : 2) : 0;
    const g = v >= FORMAT_1_33 && (c.gain ?? 1) !== 1, o = v >= FORMAT_1_33 && (c.offset ?? 0) !== 0;
    if (!side && !g && !o) return;
    count++;
    out.push(i & 255);
    if (wide) out.push(i >>> 8);
    out.push(side | (g ? SIDE_GAIN : 0) | (o ? SIDE_OFFSET : 0), ...(g ? q32(c.gain!) : []), ...(o ? q32(c.offset!) : []));
  });
  out[0] = count & 255;
  if (wide) out[1] = count >>> 8;
  return out;
}
/**
 * The first format that writes the panel labels by their length (panelBytes), the cables grouped by the module they go
 * into (cablesGrouped) and only the Drum map row names off their default (drumNamed): the same values in fewer bytes
 * (D-1025, engine.h ENG_SLIM). Every binary of this format has that layout.
 */
export const SLIM = FORMAT_1_22;
/** the panel labels a binary carries (`p`: the device form), PANEL_LABEL_KEYS order, '' none */
const panelLabels = (p: Patch): string[] => {
  const panel = p.modules.find((m) => m.type === 'fm1')?.panel;
  return PANEL_LABEL_KEYS.map((k) => panelLabel(panel?.labels?.[k]));
};
/** bytes of the panel section in format `v` (`p`: the device form): PANEL_BYTES before SLIM; since, the two masks, the
 * byte of the labels it holds and each of them as a text (u8 length, its characters) */
export const panelBytes = (p: Patch, v: number): number =>
  v < SLIM ? PANEL_BYTES : 5 + panelLabels(p).reduce((n, s) => n + (s ? 1 + s.length : 0), 0);
/** a Drum map's row r name as the binary carries it: its own, else the default (trackName of drumRowName) */
const drumRowText = (m: ModuleInst, r: number): string => trackName(drumRowName(m.names, r));
/** does format SLIM write Drum map `m`'s row r name: it is not the row's default (DRUM_MAP_DEFAULT; engine.h DRUM_ROW_NAME) */
export const drumNamed = (m: ModuleInst, r: number): boolean => drumRowText(m, r) !== trackName(DRUM_MAP_DEFAULT[r].name);
/** bytes of the Drum maps' row names section in format `v` (`p`: the device form), 0 without a Drum map: before SLIM every
 * row's name in TRACK_NAME_MAX bytes; since, per map a byte of the rows it names and those names as texts */
export function drumNamesBytes(p: Patch, v: number): number {
  const maps = drumMaps(p);
  if (!maps.length) return 0;
  if (v < SLIM) return 1 + maps.length * (1 + DRUM_ROWS * TRACK_NAME_MAX);
  let n = 1 + 2 * maps.length;   // (the count; per map its index and the byte of the rows it names)
  for (const i of maps)
    for (let r = 0; r < DRUM_ROWS; r++) if (drumNamed(p.modules[i], r)) n += 1 + drumRowText(p.modules[i], r).length;
  return n;
}
/** what a patch uses of FORMAT_1_10 (`dev`: its device form): a note tied across the loop point, in any pattern */
function uses110(dev: Patch): boolean {
  return dev.modules.some((m) => m.type === 'steps' && [m.notes, ...(m.patterns ?? []).map((x) => x?.notes)].some((ns) => ns?.some((n) => n.wrap)));
}
/** the format of trig conditions (#674): a note with chance code NOTE_COND and its condition word after it (track.ts
 * noteWords), in the notes and patterns sections */
export const FORMAT_CONDS = 60;
/** what a patch uses of FORMAT_CONDS (`dev`: its device form): a note with a trig condition, in any pattern */
function usesConds(dev: Patch): boolean {
  return dev.modules.some((m) => m.type === 'steps' && [m.notes, ...(m.patterns ?? []).map((x) => x?.notes)].some((ns) => ns?.some((n) => n.cond)));
}
/** the format of a cable into a Part's priority input (#976: the SH-101's ENV TRIGGER sets the note priority; firmware
 * before it refuses a cable into a port it does not know) */
export const FORMAT_PRIORITY_CABLE = 61;
/** what a patch uses of FORMAT_PRIORITY_CABLE (`dev`: its device form): a cable into a Part's priority input */
function usesPriorityCable(dev: Patch): boolean {
  const parts = new Set(dev.modules.filter((m) => m.type === 'part').map((m) => m.id));
  return dev.cables.some((c) => parts.has(c.to.module) && c.to.port === 'priority');
}
/** a device of the device pages section's kind 2 (format 49): a plain module with its own name */
export const NAMED_MODULE = 2;
/** the name a plain module device carries in the binary (kind NAMED_MODULE), '' when it has none: its own name, as the
 * FM-1's font draws it; never a Steps module's (its record holds its name) */
export function moduleDeviceName(dev: Patch, d: Device): string {
  const m = d.module === undefined ? undefined : dev.modules.find((x) => x.id === d.module);
  return m && m.type !== 'steps' && m.name ? deviceText(m.name) : '';
}
/** what a patch uses of FORMAT_1_9 besides its parameters (`dev`: its device form): a module of a type added with it
 * (ModuleDef.since: the Shift register, the Comparator, #438; Range, #526), a bipolar macro range (RANGE_BIPOLAR, #526),
 * a module device with its own name, P-locks (#524) */
function uses19(source: Patch, dev: Patch): boolean {
  if (dev.modules.some((m) => (DEFS[m.type]?.since ?? 0) >= FORMAT_1_9)) return true;
  if (rangeList(dev).some((r) => r.bi)) return true;
  return (dev.modules.some((m) => m.name && m.type !== 'steps') && deviceSection(source, dev).some((d) => moduleDeviceName(dev, d) !== ''))
    || lockRecord(source, dev).length > 0;
}
/** a type's parameters in a binary of format `v` (appended ones, ParamDef.since, come last) */
export const paramsAt = (type: string, v: number): ParamDef[] => DEFS[type].params.filter((q) => (q.since ?? 0) <= v);
/** Format 55 gives a verified LFO/Harmony Toggle an enabled-state light even without a master FX bus. */
export function harmonyLfo(source: Patch, dev: Patch): boolean {
  if (kindOf(mainOf(source)?.panel, 'lfo') !== 'bypass') return false;
  const targets = toggleTargets(source, 'lfo');
  return targets.length > 0 && targets.every(id => dev.modules.some(m => m.id === id && m.type === 'harm'));
}

/** the format encodePatch writes for this patch: the lowest that holds it (baseFormat), or COUNTED when that one does
 * not fit the FM-1's bytes and the counted records are smaller (`view`: its device form) */
export const formatOf = (source: Patch, view: ReturnType<typeof deviceView> = deviceView(source, true)): number => layout(source, view).v;
/** the newest format that appended a port this patch cables (PortDef.since: an input, or an output such as the Voicing's
 * bend / pressure / timbre), 0 when none (`dev`: its device form) */
export function cabledSince(dev: Patch): number {
  const typeOf = new Map(dev.modules.map((m) => [m.id, m.type]));
  let v = 0;
  for (const c of dev.cables) {
    v = Math.max(v, DEFS[typeOf.get(c.to.module) ?? '']?.inputs.find((p) => p.name === c.to.port)?.since ?? 0);
    v = Math.max(v, DEFS[typeOf.get(c.from.module) ?? '']?.outputs.find((p) => p.name === c.from.port)?.since ?? 0);
  }
  return v;
}
/** Record extensions not understood by the first firmware that read format 83. */
export function usesMultitrack(dev: Patch): boolean {
  return dev.modules.some(m => m.seedIndex !== undefined || m.trackKey !== undefined
    || (m.type === 'steps' && (m.trackLevel ?? 100) !== 100));
}
/** the lowest format that holds what this patch uses: VERSION, or WRITE_FLOOR when it uses nothing appended since (`dev`: its device form) */
export function baseFormat(source: Patch, dev: Patch = deviceView(source, true).patch, groups: readonly DeviceGroup[] = deviceView(source, true).groups): number {
  if (dev.modules.length >= 255) return FORMAT_NMOD9;
  const late = (type: string): ParamDef[] => DEFS[type].params.filter((q) => (q.since ?? 0) > WRITE_FLOOR || (q.grew?.since ?? 0) > WRITE_FLOOR);
  const count = copiesOf(dev, [...groups]);
  if (dev.cables.length > LEGACY_CABLES || usesMultitrack(dev)) return FORMAT_CABLE16;
  // (more copies than a byte counts, #2139: firmware before format 82 would refuse it at the load, so it is told to update)
  const floor = Math.max(dev.modules.reduce((n, m) => n + count(m.id), 0) > COPIES_1_45 ? PACKED : usesMotion(source) ? FORMAT_MOTION : usesSwing8(dev) ? FORMAT_1_44 : usesSwingRepeat(source, dev) ? FORMAT_1_43 : 0, cabledSince(dev), typesSince(dev), usesScales(dev) ? FORMAT_1_39 : 0, dev.cables.some(cableScaled) || usesWavetables(dev) || usesFlam(dev) ? FORMAT_1_33 : 0, uses127(source, dev, groups) ? FORMAT_1_27 : rackPlan(source, { patch: dev, groups: [] }) ? FORMAT_RACK : source.midiLearn?.length ? FORMAT_1_23 : uses122(dev) ? FORMAT_1_22 : uses120(dev) ? FORMAT_1_20 : uses119(dev) ? FORMAT_1_19 : usesPriorityCable(dev) ? FORMAT_PRIORITY_CABLE : usesConds(dev) ? FORMAT_CONDS : harmonyLfo(source, dev) ? 55 : originRecord(dev).length ? 54 : chainedHarmonizer(source) ? 53 : uses112(dev) ? FORMAT_1_12 : uses111(source, dev) ? FORMAT_1_11 : uses110(dev) ? FORMAT_1_10 : uses19(source, dev) ? FORMAT_1_9 : patternRecord(source, dev).length ? 48 : WRITE_FLOOR);
  if (!dev.modules.some((m) => late(m.type).length)) return floor;
  let v = floor;
  const rows = new Set<string>();
  const walk = (x: unknown): void => {
    if (Array.isArray(x)) x.forEach(walk);
    else if (x && typeof x === 'object') {
      const o = x as Record<string, unknown>;
      if (typeof o.module === 'number' && typeof o.param === 'string') rows.add(`${o.module}/${o.param}`);
      Object.values(o).forEach(walk);
    }
  };
  walk(source.assemblies ?? []);
  for (const m of dev.modules)
    for (const pd of late(m.type)) {
      if (pd.grew && [m.params[pd.name], m.paramsB?.[pd.name]].some((x) => x !== undefined && x > pd.grew!.from)) v = Math.max(v, pd.grew.since);
      if ((pd.since ?? 0) <= WRITE_FLOOR) continue;
      const off = (v: number | undefined): boolean => v !== undefined && v !== pd.default;
      const used = off(m.params[pd.name]) || off(m.paramsB?.[pd.name]) || rows.has(`${m.id}/${pd.name}`)
        || SOURCES.some((src) => m.map?.[src]?.includes(pd.name) || (m.range as Record<string, Record<string, unknown> | undefined> | undefined)?.[src]?.[pd.name] !== undefined)
        || Object.values(m.inputMap ?? {}).some((names) => names?.includes(pd.name));
      if (used) v = Math.max(v, pd.since!);
    }
  return v;
}
/** bytes of a parameter mask of this type (the matrix, an input route): u16, u32 past 16 parameters (engine.c eng_mask_bytes) */
export const maskBytes = (type: string): 2 | 4 => (DEFS[type].params.length > 16 ? 4 : 2);
/** the matrix masks a record of a format before COUNTED holds: p1, p2 and the four FM-1 knobs' columns k1..k4, which the
 * encoder writes empty (nothing reads them since format 29; format 51 has only p1 and p2, D-1001) */
export const OLD_MASKS = 6;
/** bytes of a module record of this type in a binary of format `v` before COUNTED (every parameter of its format) */
export const recordSize = (type: string, v = COUNTED - 1): number => {
  if (v >= COUNTED) throw new Error('recordSize: a counted record\'s size depends on its values (moduleRecordSize)');
  return 1 + 4 * paramsAt(type, v).length + (DEFS[type].paramInputs ? 8 + OLD_MASKS * maskBytes(type) : 0) + (DEFS[type].data ?? 0);
};
/** bit 7 of a counted record's count byte (format 51, D-1000): the module's attenuverters and matrix are at their
 * template (matrixTemplate), and the record leaves them out; else a presence byte follows the parameters (PRES_*) and
 * then only the items it marks. A type has fewer than 64 parameters, so bits 6 and 7 of the count are free */
export const REC_TEMPLATE = 0x80;
/** the presence byte's bits (format 51): att1, att2 (i32 each), the p1 mask, the p2 mask (maskBytes each), in that order */
export const PRES_ATT1 = 1, PRES_ATT2 = 2, PRES_P1 = 4, PRES_P2 = 8;
export const PRES_SEED = 16, PRES_KEY = 32;
/** a module's mask of source `s` (bit n: the n-th parameter) */
export const maskOf = (m: ModuleInst, s: 'p1' | 'p2', names = m.map?.[s]): number => {
  const def = DEFS[m.type];
  let mask = 0;
  for (const name of names ?? []) {
    const i = def.params.findIndex((q) => q.name === name);
    if (i >= 0) mask = (mask | (1 << i)) >>> 0;
  }
  return mask;
};
/** the usual attenuverters and matrix of a type with parameter inputs: att1 = att2 = 1, p1 and p2 on their defaultMap
 * (engine.c eng_mask_template) */
export const matrixTemplate = (type: string): { att: [number, number]; p1: number; p2: number } => {
  const dm = defaultMap(DEFS[type]);
  const m = { type, map: dm } as unknown as ModuleInst;
  return { att: [1, 1], p1: maskOf(m, 'p1'), p2: maskOf(m, 'p2') };
};
/** the presence byte of module `m`'s record in format 51: the items off the template (0: the record leaves them all out) */
export function presenceOf(m: ModuleInst): number {
  const t = matrixTemplate(m.type), att = m.att ?? [1, 1];
  return (toQ16(att[0]) !== toQ16(t.att[0]) ? PRES_ATT1 : 0) | (toQ16(att[1]) !== toQ16(t.att[1]) ? PRES_ATT2 : 0)
    | (maskOf(m, 'p1') !== t.p1 ? PRES_P1 : 0) | (maskOf(m, 'p2') !== t.p2 ? PRES_P2 : 0)
    | (m.seedIndex !== undefined ? PRES_SEED : 0) | (m.trackKey !== undefined ? PRES_KEY : 0);
}
/** bytes of a presence byte's items (format 51) for a type */
const presenceBytes = (type: string, pres: number): number =>
  (pres & PRES_ATT1 ? 4 : 0) + (pres & PRES_ATT2 ? 4 : 0) + ((pres & PRES_P1 ? 1 : 0) + (pres & PRES_P2 ? 1 : 0)) * maskBytes(type)
    + (pres & PRES_SEED ? 1 : 0) + (pres & PRES_KEY ? 1 : 0);
/** bytes of module `m`'s record after its type byte, its count and its parameters in format `v`: the attenuverters and
 * masks (format 51: the presence byte and its items, or nothing at the template), then its data */
const recordExtra = (m: ModuleInst, v: number): number => {
  const def = DEFS[m.type];
  let n = def.data ?? 0;
  if (!def.paramInputs) return n;
  if (v < COUNTED) return n + 8 + OLD_MASKS * maskBytes(m.type);
  const pres = presenceOf(m);
  return n + (pres ? 1 + presenceBytes(m.type, pres) : 0);
};
/** bytes of module `m`'s record in a binary of format `v` (`morph`: the patch has a B set; `keep`: storedParams) */
export const moduleRecordSize = (m: ModuleInst, v: number, morph: boolean, keep = 0, packed = false): number =>
  1 + (v >= COUNTED ? 1 : 0) + (packed ? packParams(m, storedParams(m, v, morph, keep)).length : 4 * storedParams(m, v, morph, keep).length) + recordExtra(m, v);
/** the parameters (indices into `ps`, the ones the record holds) whose morph B value a format 51 binary writes: those
 * that differ from the A value (as written, Q16.16); the others take the A value (D-1004) */
export const morphDiff = (m: ModuleInst, ps: ParamDef[]): number[] =>
  ps.flatMap((pd, j) => (toQ16(m.paramsB?.[pd.name] ?? m.params[pd.name] ?? pd.default) !== toQ16(m.params[pd.name] ?? pd.default) ? [j] : []));
/** bytes of the morph B set in format `v` (`p`: the device form, with a B set): before COUNTED every value of every
 * record and the module mask after them; since, the module mask first, then per module with a B side a bitmap of the
 * parameters its record holds (ceil(n / 8) bytes) and the B values it marks (morphDiff) */
const morphBytes = (p: Patch, v: number, keep: Map<number, number>): number => {
  let n = Math.ceil(p.modules.length / 8);
  for (const m of p.modules) {
    const ps = storedParams(m, v, true, keep.get(m.id));
    if (v < COUNTED) n += 4 * ps.length;
    else if (m.paramsB) n += Math.ceil(ps.length / 8) + 4 * morphDiff(m, ps).length;
  }
  return n;
};
/**
 * The bytes the budget keeps for the morph B values the FM-1 may add to its copy (format 51, D-1005): turning a knob or
 * loading a preset there sets a parameter's A value, and a module with a B side whose binary has no B value for it gets
 * one first (proto.c m1_patch_param, engine.c eng_b_keep), so the B side stays where it was. 4 bytes per such parameter
 * the FM-1 can change (fm1Edits) that the B set leaves out.
 */
export function morphRoom(p: Patch, v: number, edits: Map<number, Set<number>>, keep: Map<number, number>): number {
  if (v < COUNTED || !hasMorph(p)) return 0;
  let n = 0;
  for (const m of p.modules) {
    const e = edits.get(m.id);
    if (!m.paramsB || !e) continue;
    const ps = storedParams(m, v, true, keep.get(m.id));
    const kept = new Set(morphDiff(m, ps));
    for (const j of e) if (!kept.has(j)) n += 4;
  }
  return n;
}
/**
 * Per module id, how many of its first parameters the FM-1 can change in its copy of the patch (proto.c m1_patch_param):
 * up to the last one a device page row (or a parameter the row also sets) or a device's card row names, every one of a
 * plain module's device (the FM-1 makes its pages from all of them) but those appended from PLAIN_UNKEPT on, and Main's
 * tempo. A counted record keeps them (storedParams), so the binary keeps its size when the FM-1 turns a knob or loads a
 * preset. `dev`: the device form; `devs`: its device pages (deviceSection).
 */
export function fm1Rows(source: Patch, dev: Patch, devs: Device[]): Map<number, number> {
  return rowsOf(fm1Edits(source, dev, devs));
}
const rowsOf = (edits: Map<number, Set<number>>): Map<number, number> => new Map([...edits].map(([id, e]) => [id, e.size ? Math.max(...e) + 1 : 0]));
/** per module id, the parameters (indices) the FM-1 can change in its copy of the patch that its record keeps (fm1Rows:
 * up to the last of them) */
export function fm1Edits(source: Patch, dev: Patch, devs: Device[]): Map<number, Set<number>> {
  const out = new Map<number, Set<number>>();
  const byId = new Map(dev.modules.map((m) => [m.id, m]));
  const add = (id: number, i: number): void => { let e = out.get(id); if (!e) out.set(id, (e = new Set())); e.add(i); };
  // (`plain`: a row of a plain module's device on its own module, which leaves out what was appended from PLAIN_UNKEPT on)
  const take = (module: number, param: string, plain = false): void => {
    const m = byId.get(module);
    const i = m ? rowParam(m.type, param) : -1;
    if (m && i >= 0 && !(i & POLY_ROW) && m.type !== 'part' && !(plain && (DEFS[m.type].params[i].since ?? 0) >= PLAIN_UNKEPT)) add(module, i);
  };
  for (const d of devs) {
    const own = d.module === undefined ? undefined : byId.get(d.module);
    if (own) {   // (a plain module's device: the FM-1 pages all its parameters)
      if (!out.has(own.id)) out.set(own.id, new Set());
      DEFS[own.type].params.forEach((q, i) => { if ((q.since ?? 0) < PLAIN_UNKEPT) add(own.id, i); });
    }
    for (const pg of d.pages) for (const r of pg.rows) {
      take(r.module, r.param, r.module === own?.id);
      for (const t of r.also ?? []) take(t.module, t.param);
    }
    const a = d.asm === undefined ? undefined : assemblyById(source, d.asm);
    if (a) for (const r of cardRows(source, a).rows) take(r.module, r.param);
  }
  for (const m of dev.modules) if (m.type === 'fm1') take(m.id, 'tempo');
  return out;
}
/** structureAndRows, worked out once per assembly while `layout` runs (it sizes the patch in two forms, each with its
 * device extras); the patch does not change meanwhile */
let rowsMemo: Map<object, ReturnType<typeof structureAndRows>> | null = null;
/** the device pages and extras sections' bytes by the preset names they carry, while `layout` runs */
let sizesMemo: Map<string, number> | null = null;
const cardRows = (source: Patch, a: Parameters<typeof structureAndRows>[1]): ReturnType<typeof structureAndRows> => {
  let r = rowsMemo?.get(a);
  if (!r) {
    r = structureAndRows(source, a);
    rowsMemo?.set(a, r);
  }
  return r;
};
export const Q = 65536;

/** bit 7 of a module record's type byte: the module is bypassed */
export const BYPASS_BIT = 0x80;
/** header flags (u16 at offset 6) */
export const FLAG_MORPH = 1;
/** one bit per module after the B set: only modules with a B side morph (#355, format 36) */
export const FLAG_MORPH_MODULES = 512;
/** Format 54: explicit factory pattern provenance, immediately before macro ranges. */
export const FLAG_PATTERN_ORIGINS = 1 << 13;
function patternOrigins(p: Patch) {
  const records: { module: number; pattern: number; id: string }[] = [];
  p.modules.forEach((m, module) => {
    if (m.type !== 'steps' || !m.factoryPatterns || m.factoryPatterns.version !== 1) return;
    if (m.factoryPatterns.ids.length > 64) throw new Error('Factory pattern index exceeds 63');
    m.factoryPatterns.ids.forEach((id, pattern) => {
      if (id === null) return;
      if (!/^[0-9a-f]{8}$/.test(id) || id === '00000000') throw new Error('Invalid factory pattern identity');
      records.push({ module, pattern, id });
    });
  });
  if (records.length > 16 * 64) throw new Error('Too many factory pattern origins');
  return records;
}
export function originRecord(p: Patch): Uint8Array {
  const records = patternOrigins(p);
  if (!records.length) return new Uint8Array();
  const bytes = new Uint8Array(2 + 6 * records.length), view = new DataView(bytes.buffer);
  view.setUint16(0, records.length, true);
  records.forEach((r, i) => {
    const at = 2 + 6 * i;
    if (r.module >= MAX_MODULES) throw new Error('Format 84 cannot address high modules in pattern origin metadata');
    bytes[at] = r.module; bytes[at + 1] = r.pattern;
    view.setUint32(at + 2, parseInt(r.id, 16), true);
  });
  return bytes;
}
/** flag bit 14: formats 55..65 a master FX bus (no longer written), format 66 the FX rack (rackRecord, engine.h ENG_FX_*) */
export const FLAG_RACK = 1 << 14;
/** a drawer's owner byte in the FX rack: the Output drawer (engine.h ENG_RACK_OUTPUT) */
export const RACK_OUTPUT = 0xff;
/** the FX rack section (see the top of this file; rack-plan.ts rackPlan), [] when the patch has none. `dev`, `groups`:
 *  its device form; `devs`: its device pages as the binary lists them. Resolved after compilation: editor ids are never
 *  module or device indices. */
export function rackRecord(source: Patch, dev: Patch, devs: Device[], groups: readonly DeviceGroup[]): number[] {
  const plan = rackPlan(source, { patch: dev, groups });
  if (!plan) return [];
  const index = new Map(dev.modules.map((m, i) => [m.id, i]));
  const deviceOf = (asm: number): number => {
    const d = devs.findIndex((x) => x.asm === asm);
    if (d < 0) throw new Error('An FX rack device was dropped by compilation');
    return d;
  };
  const devices = plan.effects.map((e) => deviceOf(e.asm));
  const out = [plan.effects.length];
  plan.effects.forEach((e, i) => out.push(devices[i], e.targets.length, ...e.targets.map((id) => index.get(id)!)));
  out.push(plan.drawers.length);
  // (an empty drawer's first: where its first effect's device would go, after its instrument's or before the Output's)
  const outputId = dev.modules.find((m) => m.type === 'output')?.id;
  const outputAt = devs.findIndex((x) => x.module !== undefined && x.module === outputId);
  for (const d of plan.drawers) {
    const at = d.effects.map((id) => plan.effects.findIndex((e) => e.asm === id));
    if (at.some((x, k) => x !== at[0] + k)) throw new Error('An FX drawer\'s effects are not consecutive devices');
    const owner = d.owner === 'output' ? RACK_OUTPUT : deviceOf(d.owner);
    const before = d.owner === 'output' ? (outputAt < 0 ? Infinity : outputAt) : owner;
    out.push(owner, at.length ? at[0] : devices.filter((x) => x < before).length, at.length);
  }
  return out;
}
export const FLAG_RANGE = 2;
export const FLAG_INPUTS = 4; // legacy: disabled fixed links (format 17); the encoder no longer sets it
export const FLAG_INPUT_MAP = 8;
export const FLAG_NOTES = 16;
export const FLAG_DEVICES = 32;
/** the device extras section (format 34): with the device pages, always */
export const FLAG_EXTRAS = 256;
/** format 51 to 63 (D-1002): every cable takes 3 bytes, u8 from module, u8 to module, u8 its ports (from output << 4 | to
 * input); set when every port index of the patch's cables is under 16 (cables3), else they take 4 bytes as before.
 * Format 64 (D-1025): the cables are grouped by the module they go into (cablesGrouped), else they take 4 bytes */
export const FLAG_CABLES3 = 4096;
/** is every port index of the patch's cables (`p`: the device form) under 16 (one nibble each) */
const narrowPorts = (p: Patch): boolean => p.cables.every((c) => {
  const from = p.modules.find((m) => m.id === c.from.module)!, to = p.modules.find((m) => m.id === c.to.module)!;
  return DEFS[from.type].outputs.findIndex((o) => o.name === c.from.port) < 16 && DEFS[to.type].inputs.findIndex((i) => i.name === c.to.port) < 16;
});
/** can the patch's cables (`p`: the device form) take 3 bytes in format `v` */
export const cables3 = (p: Patch, v: number): boolean => v >= COUNTED && v < SLIM && narrowPorts(p);
/** does a binary of format `v` group the patch's cables by the module they go into (`p`: the device form; format SLIM, flag
 * FLAG_CABLES3): when every port index is under 16, no module takes more than 15 cables (its count is 4 bits) and the
 * grouped cables are smaller than 4 bytes a cable */
export function cablesGrouped(p: Patch, v: number): boolean {
  if (v < SLIM || Math.ceil(p.modules.length / 2) + 2 * p.cables.length >= 4 * p.cables.length || !narrowPorts(p)) return false;
  const into = new Map<number, number>();
  for (const c of p.cables) into.set(c.to.module, (into.get(c.to.module) ?? 0) + 1);
  return Math.max(...into.values()) <= 15;
}
const cablePorts = (p: Patch): (c: Patch['cables'][number]) => [number, number] => {
  const type = new Map(p.modules.map((m) => [m.id, DEFS[m.type]]));
  return (c) => [type.get(c.from.module)!.outputs.findIndex((o) => o.name === c.from.port), type.get(c.to.module)!.inputs.findIndex((i) => i.name === c.to.port)];
};
/** a packed binary's cables (PACKED; `p`: the device form): a 4-bit count per module of the cables into it, the counts past 14
 * as 15 and then, in module order, each in a byte (two in format 83); then per module those cables in the patch's order: u8 from module, u8 from
 * output << 4 | to input, a port past 14 as 15 with a byte after it (the output's first) */
function packCables(p: Patch, v: number): number[] {
  const index = new Map(p.modules.map((m, i) => [m.id, i])), ports = cablePorts(p);
  const into: number[][][] = p.modules.map(() => []);
  for (const c of p.cables) {
    const [fp, tp] = ports(c);
    const from = index.get(c.from.module)!;
    if (v >= FORMAT_NMOD9 && (fp < 0 || fp > 18 || tp < 0 || tp > 10))
      throw new Error('Invalid format 84 cable port');
    // Format 84: input codes 11..14 imply a high source. Its spare bit selects inputs 4..7;
    // code 15 takes an explicit input 8..10, after any escaped output.
    const high = v >= FORMAT_NMOD9 && from >= 256;
    const src = high ? (from - 256) | (tp >= 4 && tp < 8 ? 128 : 0) : from;
    const input = high ? (tp >= 8 ? 15 : 11 + (tp & 3)) : Math.min(tp, 15);
    into[index.get(c.to.module)!].push([src, Math.min(fp, 15) << 4 | input, ...(fp > 14 ? [fp] : []), ...(input === 15 ? [tp] : [])]);
  }
  const counts: number[] = new Array(Math.ceil(p.modules.length / 2)).fill(0);
  into.forEach((l, i) => { counts[i >> 1] |= Math.min(l.length, 15) << 4 * (i & 1); });
  return [...counts, ...into.filter((l) => l.length > 14).flatMap((l) => v >= FORMAT_CABLE16 ? [l.length & 255, l.length >>> 8] : [l.length]), ...into.flat(2)];
}
/** bytes of the patch's cables in a binary of format `v` (`p`: the device form) */
export const cableBytes = (p: Patch, v: number, packed = false): number =>
  packed ? packCables(p, v).length : cablesGrouped(p, v) ? Math.ceil(p.modules.length / 2) + 2 * p.cables.length : (cables3(p, v) ? 3 : 4) * p.cables.length;
/** bit 7 of the device extras' member count (format 51, D-1003): the members are one unbroken run, u8 first follows and
 * the count is the low 7 bits (127 at most; Main is never a member) */
export const MEMBER_RUN = 0x80;
/** a member count byte of 0x80 (a run of none, never written before; engine.h ENG_MEMBER_WIDE, keep in step): format 67's
 * 128..254 members, u8 n and u8 form (0 the n indices follow, 1 one run from u8 first) follow (#1286) */
export const MEMBER_WIDE = 0x80;
export const MEMBER_U16 = 2;
export const FLAG_BUTTONS = 64;
export const FLAG_NAMES = 128;
/** the most Toggle targets a patch can list, all buttons together (engine.h ENG_BTN_TARGETS) */
export const BUTTON_TARGETS_MAX = 128;

/** the button kinds section (flag bit 6), or [] when every button is a Gate (see the top of this file) */
export function buttonRecord(source: Patch, p: Patch): number[] {
  const panel = mainOf(source)?.panel;
  if (!PANEL_BUTTONS.some((b) => kindOf(panel, b) !== 'gate')) return [];
  const index = new Map(p.modules.map((m, i) => [m.id, i]));
  // An effect's helpers run whatever its switch (D-1100): no Toggle bypasses one (fx-drawer.ts chainHelpers).
  const helpers = chainHelpers(source);
  const out = PANEL_BUTTONS.map((b) => KIND_CODE[kindOf(panel, b)]);
  let total = 0;
  for (const b of PANEL_BUTTONS) {
    if (kindOf(panel, b) === 'page') {
      const at = (panel?.pages?.[b] ?? []).map((x) => binaryPage(source, x.device, x.page)).filter((x): x is [number, number] => !!x);
      out.push(at.length, ...at.flat());
      continue;
    }
    if (kindOf(panel, b) !== 'bypass') continue;
    const ids = toggleTargets(source, b).filter((id) => index.has(id) && !helpers.has(id));
    total += ids.length;
    if (total > BUTTON_TARGETS_MAX) throw new Error(`the buttons toggle more than ${BUTTON_TARGETS_MAX} modules`);
    out.push(ids.length, ...ids.map((id) => index.get(id)!));
  }
  return out;
}
/** the most devices, and pages per device, the binary lists (the rest are left out) */
export const MAX_DEVICES = 32, MAX_PAGES = 32;
/** the Steps modules of a (device form) patch that hold notes, by module index */
const noteTracks = (p: Patch): number[] => p.modules.flatMap((m, i) => (m.type === 'steps' && m.notes?.length ? [i] : []));
/** bytes of a track's entry in the notes section: module index, count (countBytes), the notes */
export const trackRecSize = (n: number): number => 1 + countBytes(n).length + 4 * n;
/** the flag (u16 at offset 6) of the patterns and songs section, format 48 */
export const FLAG_PATTERNS = 1024;

/** the patterns and songs section's bytes (see the top of this file), [] when the patch has no pattern past the first on
 * any track, pattern 1 selected, no song playing and no song entries: such a patch is written as before (`dev`: the
 * device form, its module indices) */
export function patternRecord(source: Patch, dev: Patch): number[] {
  const seq = source.modules.find((m) => m.type === 'fm1')?.seq;
  const tracks = dev.modules.flatMap((m, i) => (m.type === 'steps' && (m.patterns?.length || swing8Mask(m) !== 0n) ? [i] : []));
  const songs = seq?.songs ?? [];
  if (!tracks.length && !seq?.pattern && !seq?.song && !songs.some((s) => s.length)) return [];
  const out = [seq?.pattern ?? 0, seq?.song ?? 0, tracks.length];
  for (const i of tracks) {
    const pats = dev.modules[i].patterns ?? [], m8 = swing8Mask(dev.modules[i], pats);
    out.push(i, pats.length | (m8 ? PAT_8THS : 0));
    for (let k = 0n; m8 && k < 64n; k += 8n) out.push(Number((m8 >> k) & 0xffn));
    for (const x of pats) {
      if (!x) {
        out.push(0xff);
        continue;
      }
      const { short, words } = patternWords(x.notes);
      out.push(...countBytes(words.length), (x.len ?? 0) | (short ? 0x80 : 0), rtByte(x.rate ?? 15, x.swing === undefined ? 15 : swingLevel(x.swing)));
      for (const w of words) {
        out.push(w & 0xff, (w >>> 8) & 0xff);
        if (!short) out.push((w >>> 16) & 0xff, w >>> 24);
      }
    }
  }
  out.push(songs.length);
  for (const s of songs) {
    out.push(s.length);
    for (const e of s) out.push(e.pat | Math.log2(e.times ?? 1) << 6, e.shift & 0xff);
  }
  return out;
}
/** bit 7 of a macro range's pin byte (format 49, #526): the pin's value −1..1 spans the range (patch.ts Range), not 0..1.
 * Firmware before format 49 skips such an entry (its pin reads past 1), so a patch with one is written in format 49 (uses19). */
export const RANGE_BIPOLAR = 0x80;
/** the macro ranges of a patch as the binary lists them (module index, pin, parameter index, ends 0..255, bipolar) */
export function rangeList(p: Patch): { mod: number; pin: number; par: number; lo: number; hi: number; bi: boolean }[] {
  const out: { mod: number; pin: number; par: number; lo: number; hi: number; bi: boolean }[] = [];
  p.modules.forEach((m, mod) => {
    const def = DEFS[m.type];
    (['p1', 'p2'] as const).forEach((s, pin) => {
      for (const [name, r] of Object.entries(m.range?.[s] ?? {})) {
        const par = def.params.findIndex((q) => q.name === name);
        if (par >= 0 && m.map?.[s].includes(name)) out.push({ mod, pin, par, lo: Math.round(r[0] * 255), hi: Math.round(r[1] * 255), bi: isBipolar(r) });
      }
    });
  });
  return out;
}

/** the source byte of pitch bend in the MIDI mapping section (engine.h ENG_MAP_BEND: CC 127 is never learned) */
export const MAP_BEND = 127;
/** the source byte of note 0 in the MIDI mapping section: note n is MAP_NOTE + n (engine.h ENG_MAP_NOTE) */
export const MAP_NOTE = 128;
/** a learned source as the mapping section's byte */
export const mapSourceByte = (src: LearnSource): number => (src === 'bend' ? MAP_BEND : typeof src === 'number' ? src : MAP_NOTE + sourceNote(src)!);
/** a mapping section's source byte as a learned source (a CC byte as it is: fixMidiLearn checks it) */
export const mapSource = (byte: number): LearnSource => (byte === MAP_BEND ? 'bend' : byte >= MAP_NOTE ? noteSource(byte - MAP_NOTE) : byte);
/** the most mappings a patch holds (engine.h ENG_MAPS_MAX; midi-learn.ts MIDI_LEARN_MAX) */
export const MAPS_MAX = 16;
/** the MIDI mapping section (format 65, #1067; engine.h eng_maps), the last of the binary: u8 count, then per learned
 * source that moves a row the FM-1 shows (a device page row; not a poly group's setting, not a row set only at load) u8
 * the source (mapSourceByte: CC number, MAP_BEND, or MAP_NOTE + note), u8 the row's module index, u8 its parameter byte,
 * u8 its low end, u8 its high end (0..255 of the row's range). [] without one. `dev`: the device form, `devs` its device
 * pages (deviceSection) */
export function mapRecord(source: Patch, dev: Patch, devs: Device[]): number[] {
  const list = source.midiLearn ?? [];
  if (!list.length) return [];
  const index = new Map(dev.modules.map((m, i) => [m.id, i]));
  const shown = new Set(devs.flatMap((d) => d.pages.flatMap((pg) => pg.rows.map((r) => `${r.module}/${r.param}`))));
  const out: number[] = [];
  for (const b of list) {
    const i = index.get(b.module);
    if (i === undefined || !shown.has(`${b.module}/${b.param}`) || out.length >= 5 * MAPS_MAX) continue;
    const type = dev.modules[i].type, par = rowParam(type, b.param);
    if (par < 0 || par & POLY_ROW || DEFS[type].params[par].fixed) continue;
    out.push(mapSourceByte(b.src), i, par, Math.round((b.lo ?? 0) * 255), Math.round((b.hi ?? 1) * 255));
  }
  return out.length ? [out.length / 5, ...out] : [];
}

export const toQ16 = (v: number): number => Math.max(-0x80000000, Math.min(0x7fffffff, Math.round(v * Q)));

/** the additional input routes the binary lists (flag bit 3): module index, input index, parameter mask */
function routesOf(p: Patch): { mod: number; input: number; mask: number; bytes: 2 | 4 }[] {
  return p.modules.flatMap((m, mod) => DEFS[m.type].inputs.flatMap((port, input) => {
    if (port.name === 'p1' || port.name === 'p2') return [];
    const mask = DEFS[m.type].params.reduce((mask, pd, i) => (mask | (pd.input !== port.name && m.inputMap?.[port.name]?.includes(pd.name) ? 1 << i : 0)) >>> 0, 0);
    return mask ? [{ mod, input, mask, bytes: maskBytes(m.type) }] : [];
  }));
}

/** a Voice allocator's settings on a page: in the device form the allocator is the Part of its group (poly.ts deviceView),
 * and a row names the group setting with bit 7 set (0x80 + the index here; engine.h ENG_POLY_*, appended fields keep their indices) */
export const POLY_ROW_PARAMS = ['voices', 'assign', 'legato', 'priority', 'unison', 'steal', 'stack'];
export const POLY_ROW = 0x80;
/** bit 6 of a page row's parameter byte (format 35): the row's extras follow its label (engine.h ENG_ROW_MORE); a type
 * has fewer than 64 parameters, so the bit is free */
export const ROW_MORE = 0x40;
/** the parameter byte of a row on a module of `type` in the device form, -1 when it has none */
export const rowParam = (type: string, param: string): number =>
  type === 'part' ? (POLY_ROW_PARAMS.includes(param) ? POLY_ROW | POLY_ROW_PARAMS.indexOf(param) : -1) : DEFS[type].params.findIndex((q) => q.name === param);

/** a name as the FM-1's font draws it: printable ASCII (an arrow becomes >), NAME_MAX characters. A longer name that ends
 * in a number loses the space before it, so the number stays ("Verona Drum 1" is "Verona Drum1", D-862) */
export const deviceText = (s: string): string => {
  const t = s.replace(/→/g, '>').replace(/←/g, '<').replace(/[–—−]/g, '-').replace(/[^\x20-\x7e]/g, '').trim();
  return (t.length > NAME_MAX ? t.replace(/ +(\d+)$/, '$1') : t).slice(0, NAME_MAX).trim();
};

/** each device's pages as the binary would list them without MAX_PAGES: rows on modules the device form dropped are left
 * out, and so are pages left empty; `own` its own pages, `voice` the DX7 voice pages after them */
function sectionPages(source: Patch, dev: Patch): { d: Device; own: Page[]; voice: Page[] }[] {
  const byId = new Map(dev.modules.map((m) => [m.id, m]));
  // (a DX7's voice rows too: the FM-1 makes a DX7's pages itself, pages.ts DX7_SECTIONS, so its page indices count them;
  // the voice pages after an assembly device's (Page.voice) only when the binary lists a page of its own, as
  // pages_ui.c pages_dx7_cards adds them)
  const kept = (r: { module: number; param: string }): boolean => { const m = byId.get(r.module); return !!m && (rowParam(m.type, r.param) >= 0 || (m.type === 'dx7' && isVoiceRow(r.param))); };
  return devicesOf(source, DEFS).slice(0, MAX_DEVICES).map((d) => {
    const pages = d.pages.map((pg) => ({ ...pg, rows: pg.rows.filter(kept) })).filter((pg) => pg.rows.length);
    return { d, own: pages.filter((pg) => !pg.voice), voice: pages.filter((pg) => pg.voice) };
  });
}

/** the device pages as the binary lists them: sectionPages, a device's first MAX_PAGES pages of its own, and devices left
 * empty left out */
export function deviceSection(source: Patch, dev: Patch): Device[] {
  return sectionPages(source, dev).map(({ d, own, voice }) => {
    const first = own.slice(0, MAX_PAGES);
    return { ...d, pages: first.length ? [...first, ...voice] : [] };
  }).filter((d) => d.pages.length);
}

/** the cards with more pages than the FM-1 keeps (#1762): the binary lists a device's first MAX_PAGES pages of its own, so
 * the rest are on the editor's card only. `pages`: how many the binary would list without the limit. `devices`: the
 * editor's devices (pages.ts devicesOf), never fewer pages than the binary's, so the device form is made only when one
 * of them passes the limit */
export function pagesLeftOut(source: Patch, devices: Device[] = devicesOf(source, DEFS)): { key: string; name: string; pages: number }[] {
  if (!devices.slice(0, MAX_DEVICES).some((d) => d.pages.filter((pg) => !pg.voice).length > MAX_PAGES)) return [];
  return sectionPages(source, deviceView(source, true).patch).filter((x) => x.own.length > MAX_PAGES).map(({ d, own }) => ({ key: d.key, name: d.name, pages: own.length }));
}

/** a device page of the editor (pages.ts devicesOf) as the binary lists it, [device, page]; null when the binary has
 * none for it (every row on modules the device form drops) */
export function binaryPage(source: Patch, key: string, page: number): [number, number] | null {
  const pg = devicesOf(source, DEFS).find((d) => d.key === key)?.pages[page];
  const devs = deviceSection(source, deviceView(source, true).patch);
  const d = devs.findIndex((x) => x.key === key);
  const i = d < 0 || !pg ? -1 : devs[d].pages.findIndex((x) => x.name === pg.name && x.part === pg.part);
  return i < 0 ? null : [d, i];
}

/** the reverse of binaryPage: the editor's device key and page for the binary's [device, page] */
export function editorPage(source: Patch, device: number, page: number): { device: string; page: number } | null {
  const d = deviceSection(source, deviceView(source, true).patch)[device];
  const pg = d?.pages[page];
  const i = pg ? devicesOf(source, DEFS).find((x) => x.key === d.key)?.pages.findIndex((x) => x.name === pg.name && x.part === pg.part) ?? -1 : -1;
  return i < 0 ? null : { device: d.key, page: i };
}

/** bytes of a patch's device pages section (0 without one) */
export const deviceBytes = (source: Patch): number => {
  const l = layout(source);
  return devicesSize(l.devs, l.p, l.v, source, l.names);
};

const devicesSize = (devs: Device[], p: Patch, v: number, source?: Patch, names?: string[], table = false): number => {
  const form = v >= LABEL_RULES ? (table ? 3 : 2) : v >= COUNTED ? 1 : 0;
  const key = sizesMemo && source ? `${form}\u0000${(names ?? ['\u0001']).join('\u0000')}` : undefined;   // (while layout runs)
  const known = key === undefined ? undefined : sizesMemo!.get(key);
  if (known !== undefined) return known;
  const n = deviceRecord(devs, p, v, { source, table }).length + (source ? extrasRecord(devs, source, p, names, v).length : 0);
  if (key !== undefined) sizesMemo!.set(key, n);
  return n;
};

/**
 * The preset names the device extras write, one per device, and the room the FM-1 budget keeps for them (#452). An engine
 * device (an engine assembly: it can load presets, the factory's or the user's) has NAME_MAX bytes counted for its name
 * whether it has one or not (`reserve`: what its name leaves of them), so loading or storing a preset never takes a patch
 * over the FM-1's bytes. Another device's name is written only while it fits in what the patch leaves (in device order),
 * else left out, as the FM-1 skips a name that does not fit (proto.c m1_preset_name). `tail`: the bytes after the
 * device section that sizeOf does not count (the button kinds). `table`: the binary has the text table (layout's TABLE
 * form, deviceRecord).
 */
export function presetNames(source: Patch, p: Patch, dg: DeviceGroup[], devs: Device[], tail: number, v = formatOf(source), keep = fm1Rows(source, p, devs), table = false, packed = false): { names: string[]; reserve: number } {
  const asm = devs.map((d) => (d.asm === undefined ? undefined : assemblyById(source, d.asm)));
  const kept = asm.map((a) => !!a && instIsEngine(source, a));
  const full = asm.map((a) => deviceText(a?.preset ?? ''));
  const names = full.map((n, i) => (kept[i] ? n : ''));
  const reserve = names.reduce((k, n, i) => k + (kept[i] ? NAME_MAX - n.length : 0), 0);
  if (full.every((n, i) => kept[i] || !n)) return { names, reserve };
  const used = sizeOf(p, dg, devs, v, keep, source, names, table, packed) + tail + reserve;
  let room = (used <= PATCH_HALF ? PATCH_HALF : DEVICE.bytes) - used;
  full.forEach((n, i) => {
    if (kept[i] || !n || n.length > room) return;
    names[i] = n;
    room -= n.length;
  });
  return { names, reserve };
}

/** the top a poly row carries in the binary (format 51, #649 follow-up): a VOICES row's (PageRow.top, 1 .. MAX_PARTS - 1),
 * 0 none (the FM-1 offers MAX_PARTS) */
export const polyTop = (par: number, r: PageRow): number =>
  par === POLY_ROW && r.top !== undefined && Number.isInteger(r.top) && r.top >= 1 && r.top < MAX_PARTS ? r.top : 0;

/** device d's modules as the device extras list them (`index`: the device form's module indices): an assembly's members
 *  the device form kept, a plain module itself */
const deviceMembers = (source: Patch, d: Device, index: Map<number, number>): number[] => {
  const a = d.asm === undefined ? undefined : assemblyById(source, d.asm);
  return (a ? deviceModules(source, a) : [d.module!]).map((id) => index.get(id)).filter((i): i is number => i !== undefined);
};

/** the device pages section's bytes in format `v` (see the top of this file; format 51 writes a page name equal to its
 * device's and a row label equal to its parameter's name empty, D-1003). Format 77 (LABEL_RULES, D-1707) adds the label rules:
 * P a page after the first of its device whose name is the page before's is written empty (empty on the first page or on
 * a group's first page is still the device's name); T a device or page name that is its module's type name is TEXT_TYPE
 * (a named module's own module, an assembly's first member: `source` gives the members; a page's first row's module); C
 * position names that are a parameter's first choices are NAMES_BUILT | n, u8 type, u8 parameter. With `table` (rule D)
 * every text used more than once, where it saves bytes, goes once into the text table after the device count (DEV_TABLE;
 * the most saving first, at most TABLE_MAX) and each use is TEXT_REF | its index */
export function deviceRecord(devs: Device[], p: Patch, v = COUNTED - 1, o: { source?: Patch; table?: boolean } = {}): number[] {
  if (!devs.length) return [];
  const index = new Map(p.modules.map((m, i) => [m.id, i]));
  // (a string is a text, as written: deviceText; a number a byte. The table is chosen once every text is known)
  const out: (number | string)[] = [];
  const short = v >= COUNTED, rules = v >= LABEL_RULES;
  const typeAt = (i: number | undefined): string | undefined => (i === undefined ? undefined : p.modules[i]?.type);
  const named = (s: string, type: string | undefined): number | string => (rules ? typeByte(s, type) : s);
  // (the modules of the FX drawers' effects, which a drawer rebuild on the FM-1 can cut; without `source` every module)
  const drawn = new Set(o.source ? assembliesOf(o.source).filter((a) => a.drawer).flatMap((dr) => effectsOf(o.source!, dr).flatMap((e) => allModules(o.source!, e))) : p.modules.map((m) => m.id));
  for (const d of devs) {
    const own = d.module !== undefined ? moduleDeviceName(p, d) : '';
    if (own) { out.push(NAMED_MODULE, index.get(d.module!)!, named(own, typeAt(index.get(d.module!)))); continue; }
    if (d.module !== undefined) { out.push(0, index.get(d.module)!); continue; }
    const name = deviceText(d.name);
    out.push(1, named(name, typeAt(o.source ? deviceMembers(o.source, d, index)[0] : undefined)));
    const pages = d.pages.filter((pg) => !pg.voice);   // (a DX7's voice pages: the FM-1 adds them itself, #1338)
    out.push(pages.length);
    let prev: string | undefined;
    for (const pg of pages) {
      const pn = deviceText(pg.name);
      const later = rules && pg.part > 0 && prev !== undefined;   // (rule P: empty here is the page before's name)
      // (rule T on a page: its first row's module; one the FX drawer rebuild can cut, a drawer effect's, only when every
      // row is on a module of its type, so cutting some of them keeps the name, drawer.c drw_page_fix)
      const head = pg.rows.length ? pg.rows[0].module : undefined;
      const steady = head !== undefined && (!drawn.has(head) || pg.rows.every((r) => typeAt(index.get(r.module)) === typeAt(index.get(head))));
      out.push(later && pn === prev ? '' : !later && short && pn === name ? '' : named(pn, steady ? typeAt(index.get(head!)) : undefined));
      prev = pn;
      out.push(pg.part, pg.parts, pg.display !== undefined && index.has(pg.display) ? index.get(pg.display)! + 1 : 0, pg.rows.length);
      for (const r of pg.rows) {
        const m = p.modules[index.get(r.module)!];
        const par = rowParam(m.type, r.param);
        // the further parameters it sets: plain ones of modules the device form kept (a poly setting has none)
        const also = par & POLY_ROW ? [] : (r.also ?? []).flatMap((t) => {
          const i = index.get(t.module);
          const q = i === undefined ? -1 : rowParam(p.modules[i].type, t.param);
          return q < 0 || q & POLY_ROW ? [] : [[i!, q]];
        });
        const names = par & POLY_ROW ? [] : (r.names ?? []).slice(0, ROW_NAMES_MAX).map((n) => deviceText(n.toUpperCase()));
        // a VOICES row with a top (format 51, PageRow.top): ROW_MORE on a poly row, then u8 the top
        const top = polyTop(par, r);
        const more = also.length > 0 || names.length > 0 || top > 0;
        out.push(index.get(r.module)!, par | (more ? ROW_MORE : 0));
        out.push(short && !(par & POLY_ROW) && deviceText(r.label).toUpperCase() === r.param.toUpperCase() ? '' : deviceText(r.label));
        if (top) { out.push(top); continue; }
        if (!more) continue;
        out.push(also.length, ...also.flat());
        const built = rules ? builtinNames(names, [TYPE_ORDER.indexOf(m.type), par]) : undefined;
        if (built) out.push(NAMES_BUILT | names.length, ...built);
        else out.push(names.length, ...names);
      }
    }
  }
  // rule D: a text used c times saves c * its length, and costs its length + 1 in the table
  const uses = new Map<string, number>();
  for (const x of out) if (typeof x === 'string' && x) uses.set(x, (uses.get(x) ?? 0) + 1);
  const gains = o.table && rules ? [...uses].map(([s, c]) => ({ s, gain: c * s.length - s.length - 1 })).filter((e) => e.gain > 0) : [];
  const table = gains.sort((a, b) => b.gain - a.gain).slice(0, TABLE_MAX).map((e) => e.s);
  const ref = new Map(table.map((s, i) => [s, i]));
  const chars = (s: string): number[] => [s.length, ...Array.from(s, (c) => c.charCodeAt(0))];
  const bytes = [devs.length | (table.length ? DEV_TABLE : 0), ...(table.length ? [table.length, ...table.flatMap(chars)] : [])];
  for (const x of out) {
    if (typeof x === 'number') bytes.push(x);
    else if (ref.has(x)) bytes.push(TEXT_REF | ref.get(x)!);
    else bytes.push(...chars(x));
  }
  return bytes;
}

/** the device extras' track byte of an engine that no keys cable reaches and no track drives (#215, D-905): the FM-1 says
 * NO KEYS REACH THIS DEVICE on SEL there, not NOTHING HERE TAKES KEYS. Firmware before 1.9 finds no device with this
 * index, so it reads it as no track (ENG_NO_TRACK), the same as 0xFF: the byte needs no newer format */
export const KEYS_UNREACHED = 0xfe;
/** the bit of the track byte that marks an engine no keys cable reaches that a Steps track drives through other cables,
 * such as pitch and gate (#633, D-295): 0x80 | the track's device index. Firmware before 1.10 finds no device with this
 * index, so it reads it as no track: the device plays the same and its environment row is not listed under the track */
export const KEYS_UNREACHED_TRACK = 0x80;
/** an engine device (engines.ts instIsEngine) whose keys input no keys cable reaches (arm.ts engineUnreached). The device
 * form leaves its Voicing out, so without this mark the FM-1 cannot tell it from a device with no keys input. The editor
 * does not arm it either (arm.ts noKeysReach, D-818) */
export function keysUnreached(source: Patch, d: Device): boolean {
  const a = d.asm === undefined ? undefined : assemblyById(source, d.asm);
  return !!a && engineUnreached(source, a);
}

/** the device extras section's bytes in format `v` (see the top of this file); `dev` is the device form (its module indices) */
export function extrasRecord(devs: Device[], source: Patch, dev: Patch = deviceView(source, true).patch, names?: string[], v = COUNTED - 1): number[] {
  if (!devs.length) return [];
  const index = new Map(dev.modules.map((m, i) => [m.id, i]));
  const out = [devs.length];
  devs.forEach((d, di) => {
    // (the track's device: the track itself, or the card it is inside, which then names itself: the kits, #1202 K2)
    const t = d.track === undefined ? -1 : devs.findIndex((x) => x.module === d.track || (x.asm !== undefined && deviceModules(source, assemblyById(source, x.asm)!).includes(d.track!)));
    const a = d.asm === undefined ? undefined : assemblyById(source, d.asm);
    const sr = a ? cardRows(source, a) : undefined;
    const h = sr ? parseInt(sr.structure, 16) >>> 0 : 0;
    const name = names ? names[di] : deviceText(a?.preset ?? '');
    const marked = keysUnreached(source, d);
    out.push(t >= 0 ? (marked ? KEYS_UNREACHED_TRACK | t : t) : marked ? KEYS_UNREACHED : 0xff, h & 0xff, (h >>> 8) & 0xff, (h >>> 16) & 0xff, h >>> 24, name.length, ...Array.from(name, (c) => c.charCodeAt(0)));
    const rows = sr ? sr.rows : [];
    out.push(rows.length);
    for (const r of rows) {
      const i = index.get(r.module);
      const par = i === undefined ? -1 : rowParam(dev.modules[i].type, r.param);
      out.push(par < 0 ? 0xff : i!, par < 0 ? 0xff : par);
    }
    const members = deviceMembers(source, d, index);
    const high = v >= FORMAT_NMOD9 && members.some(i => i >= MAX_MODULES);
    const run = v >= COUNTED && (members.length > 2 || high) && members[0] < MAX_MODULES && members.every((x, i) => x === members[0] + i);
    if (high && !run) {
      out.push(MEMBER_WIDE, members.length, MEMBER_U16);
      for (const i of members) out.push(i & 255, i >>> 8);
    } else if (members.length > 0x7f) out.push(MEMBER_WIDE, members.length, run ? 1 : 0, ...(run ? [members[0]] : members));   // (only past 128 modules: FORMAT_1_27)
    else if (run) out.push(MEMBER_RUN | members.length, members[0]);
    else out.push(members.length, ...members);
  });
  return out;
}

/** bytes of the binary patch (what the FM-1 must hold, M1_PATCH_MAX) */
export const encodedSize = (source: Patch): number => layout(source).size;

/**
 * How a patch is written (`view`: its device form): its format `v`, the lowest of these that fits the FM-1's bytes with
 * the room kept (#667, D-1025, D-1707): the lowest that holds it (baseFormat), then COUNTED (counted records), then SLIM
 * (also the shorter panel labels, cables and row names), then LABEL_RULES (format 77's label rules P, T and C), then that form
 * with the text table (`table`, rule D), then that packed (PACKED, #1450); when none fits, the smallest. Also
 * the preset names the device extras carry and the room kept for them (presetNames), the binary's `size` and the device
 * pages and button kinds it holds. `need`: the bytes the budget counts, the smallest of the forms with the room kept, so
 * the room the newer forms free shows in every patch while a patch that fits an older format is still written in it.
 * `force`: the layout of this format whatever the size (COUNTED, SLIM, LABEL_RULES, which is the TABLE form, or PACKED: tests and golden
 * kits; 0 none). `store`: the
 * pattern store it is written for (linkPlan): `p` leaves out the linked patterns the store holds as they are, and
 * `links` is the links section; with `spill` pattern 1 goes to the store too (`one`) when the patch cannot hold it (#1292),
 * and a link of pattern 1 makes the binary format 67.
 */
export function layout(source: Patch, view: ReturnType<typeof deviceView> = deviceView(source, true), force = 0, store: LinkStore = 'assume') {
  if (rowsMemo) return layoutOf(source, view, force, store);
  rowsMemo = new Map();
  sizesMemo = new Map();
  try {
    return layoutOf(source, view, force, store);
  } finally {
    rowsMemo = sizesMemo = null;
  }
}
function layoutOf(source: Patch, view: ReturnType<typeof deviceView>, force: number, store: LinkStore) {
  const w = layoutWith(source, view, force, store, false);
  if (store !== 'spill' || w.need <= PATCH_HALF || !patternOneHasContent(view.patch)) return w;
  const linked = layoutWith(source, view, force, store, true);
  return linked.need <= PATCH_HALF || w.need > DEVICE.bytes ? linked : w;
}
function layoutWith(source: Patch, view: ReturnType<typeof deviceView>, force: number, store: LinkStore, one: boolean) {
  // Check the complete pattern set before spilling anything. An unrepresentable lock must
  // not enter payload hashing while the editor is counting a patch it will refuse to send.
  const wide = view.patch.modules.length > MAX_MODULES;
  const highLocks = wide && lockPlan(source, view.patch).some(t => t.rows.some(row => row.some(([i]) => i >= MAX_MODULES)));
  const plan = linkPlan(source, view.patch, highLocks ? 'none' : store, one);
  const links = linkRecord(plan.entries);
  const { groups } = view, p = plan.refs.length ? withoutPatterns(view.patch, plan.refs) : view.patch;
  const devs = deviceSection(source, p);
  const kinds = buttonRecord(source, p);
  const edits = fm1Edits(source, p, devs), keep = rowsOf(edits);
  const at = (v: number, table = false, packed = false) => {
    const room = morphRoom(p, v, edits, keep) + (packed ? packedRoom(p, edits) : 0);
    const named = presetNames(source, p, groups, devs, kinds.length + links.length + room, v, keep, table, packed);
    const size = sizeOf(p, groups, devs, v, keep, source, named.names, table, packed) + kinds.length + links.length;
    return { v, table, packed, names: named.names, reserve: named.reserve + room, size, bytes: size + named.reserve + room };
  };
  const base = at(Math.max(links.length ? FORMAT_LINKS : 0, plan.entries.some(([q]) => q === 0) ? FORMAT_1_27 : 0, baseFormat(source, p, groups)), wide && devs.length > 0, wide);
  const counted = base.v < COUNTED ? at(COUNTED) : base;
  const slim = base.v < SLIM ? at(SLIM) : base;
  const labels = base.v < LABEL_RULES ? at(LABEL_RULES) : base;
  const table = devs.length && !wide ? at(labels.v, true) : labels;
  const packed = wide ? base : at(Math.max(PACKED, base.v), devs.length > 0, true);
  const forms = [base, counted, slim, labels, table, packed];
  const need = Math.min(...forms.map((f) => f.bytes));
  const w = force >= PACKED ? packed : force >= LABEL_RULES ? table : force >= SLIM ? slim : force ? counted
    : forms.find((f) => f.bytes <= PATCH_HALF) ?? forms.find((f) => f.bytes === need)!;
  return { p, groups, devs, kinds, keep, links, ...w, need, highLocks, base: { v: base.v, bytes: base.bytes }, counted: counted.bytes, slim: slim.bytes, labels: labels.bytes, tabled: table.bytes, packedBytes: packed.bytes, one: plan.refs.includes(0) };
}
/** a patch sent to an FM-1 that spills pattern 1 (LinkStore 'spill', #1292) puts its pattern 1 into the store: the patch
 *  cannot hold it */
export const patternOneSpills = (source: Patch): boolean => layout(source, undefined, 0, 'spill').one;

function sizeOf(p: Patch, dg: DeviceGroup[], devs: Device[], v: number, keep: Map<number, number>, source?: Patch, names?: string[], table = false, packed = false): number {
  const routes = routesOf(p);
  const ranges = rangeList(p).length;
  const morph = hasMorph(p);
  let size = 8 + groupBytes(dg, p.modules.length, packed) + panelBytes(p, v);
  for (const m of p.modules) size += moduleRecordSize(m, v, morph, keep.get(m.id), packed);
  size += cableBytes(p, v, packed) + sideRecord(p, dg, v, packed).length;
  if (morph) size += morphBytes(p, v, keep);
  size += tablesRecord(p, v).length;
  if (routes.length) size += 1 + routes.reduce((n, r) => n + 2 + r.bytes, 0);
  const tracks = noteTracks(p);
  if (tracks.length) size += 1 + tracks.reduce((n, i) => n + trackRecSize(wordCount(p.modules[i].notes)), 0);
  size += patternRecord(source ?? p, p).length;
  size += lockRecord(source ?? p, p).length;
  const origins = patternOrigins(p).length;
  if (origins) size += 2 + 6 * origins;
  if (source) size += rackRecord(source, p, devs, dg).length + mapRecord(source, p, devs).length;
  if (ranges) size += 1 + 5 * ranges;
  size += drumNamesBytes(p, v);
  return size + devicesSize(devs, p, v, source, names, table);
}

/** the module indices of the Drum maps (their row names go into the binary, flag bit 7) */
export const drumMaps = (p: Patch): number[] => p.modules.flatMap((m, i) => (m.type === 'drummap' ? [i] : []));

/** the binary patch; refused when it is over the FM-1 budget, unless `anyway` (tools that count the engine's work on patches the
 * estimate has not seen yet: scripts/cpu-costs.ts). `force`: in the layout of this format whatever its size (COUNTED or
 * SLIM: tests, golden kits; layout). `store`: the pattern store of the FM-1 it goes to (LinkStore; the budget assumes it
 * holds every link's pattern, so a store that does not can make the binary bigger than the budget said: refused too;
 * `every` and `spill` count as they write, with stand-in ids: a binary's length, never one to send) */
export function encodePatch(given: Patch, anyway = false, force = 0, allocation: BufferAllocation = 0, store: LinkStore = 'assume'): Uint8Array {
  // the last line of defence: no value of the patch outside its range reaches the FM-1 (the helpers the device form adds
  // keep theirs: a Scale's gain or a Select's value past the range there is how the FM-1 plays the patch)
  const source = withinRange(given, DEFS);
  const routingError = keyRouteError(source);
  if (routingError) throw new Error(routingError);
  const budget = deviceBudget(source, allocation, store === 'every' || store === 'spill' ? store : 'assume');
  if (!budget.fits && !anyway) throw new Error(`over the FM-1 budget: ${budget.over.map((i) => (i.key === 'browser' ? i.label : `${i.label} ${i.used} of ${i.max}`)).join(', ')}`);
  if (budget.metadataError) throw new Error(budget.metadataError);
  const view = deviceView(source, true);
  const { p, groups, devs, kinds, keep, names, size, need, links, v: ver, table, packed } = layout(source, view, force, store);
  if (!anyway && need > DEVICE.bytes) throw new Error(`over the FM-1 budget: ${LABELS.bytes} ${need} of ${DEVICE.bytes} (its linked patterns go whole: the FM-1's pattern store has not got them)`);
  const index = new Map(p.modules.map((m, i) => [m.id, i]));
  const morph = hasMorph(p);
  const ranges = rangeList(p);
  const routes = routesOf(p);
  const valued = noteTracks(p);
  const pats = patternRecord(source, p);
  const locks = lockRecord(source, p);
  const origins = originRecord(p);
  const rack = rackRecord(source, p, devs, groups);
  if (ver >= FORMAT_NMOD9) {
    if (p.modules.length > NMOD9_MAX || p.cables.length > MAX_CABLES || size > MAX_PATCH_BYTES || budget.instances > MAX_COPIES)
      throw new Error('Format 84 patch exceeds the host limits');
  }
  // an effect's helpers are never written bypassed: its switch leaves them running (D-1100, fx-drawer.ts chainHelpers)
  const helpers = chainHelpers(source);
  const grouped = packed || cablesGrouped(p, ver), short = cables3(p, ver);
  const out = new Uint8Array(size);
  const dv = new DataView(out.buffer);
  out[0] = 0xa1;
  out[1] = ver;
  out[2] = p.modules.length - (ver >= FORMAT_NMOD9 ? 255 : 0);
  out[3] = groups.length | (packed ? PACKED_BIT : 0);
  dv.setUint16(4, p.cables.length, true);
  const waves = tablesRecord(p, ver);
  dv.setUint16(6, (short || grouped ? FLAG_CABLES3 : 0) | (morph ? FLAG_MORPH | FLAG_MORPH_MODULES : 0) | (ranges.length ? FLAG_RANGE : 0) | (routes.length ? FLAG_INPUT_MAP : 0) | (valued.length ? FLAG_NOTES : 0) | (devs.length ? FLAG_DEVICES | FLAG_EXTRAS : 0) | (kinds.length ? FLAG_BUTTONS : 0) | (drumMaps(p).length ? FLAG_NAMES : 0) | (pats.length ? FLAG_PATTERNS : 0) | (locks.length ? FLAG_LOCKS : 0) | (links.length ? FLAG_LINKS : 0) | (origins.length ? FLAG_PATTERN_ORIGINS : 0) | (rack.length ? FLAG_RACK : 0) | (waves.length ? FLAG_WAVETABLES : 0), true);
  let at = 8;
  for (const { cfg, src } of groups) {
    out.set([cfg.parts | (Math.min(MAX_PARTS, cfg.unisonParts ?? 0) << 4), cfg.assign, cfg.legato | (cfg.unison ? 0x80 : 0) | (cfg.unisonShare ? 0x40 : 0), cfg.priority | (cfg.steal === false ? 0x80 : 0)], at);
    const n = packed ? flawParts(cfg) : MAX_PARTS, flaws = at + (packed ? 9 : 4), after = packed ? at + 4 : at + 4 + 5 * MAX_PARTS;
    for (let v = 0; v < n; v++) {
      const f = flawOf(cfg, v);
      out.set([f.detune & 0xff, f.drift, f.bright & 0xff, f.env & 0xff, f.level], flaws + 5 * v);
    }
    out.set([src === undefined ? 0 : index.get(src)! + 1, cfg.channel ?? 0, cfg.low ?? 0, cfg.high ?? 127], after);
    if (packed) out[at + 8] = n;
    at += packed ? 9 + 5 * n : GROUP_REC;
  }
  if (groups.length) {
    p.modules.forEach((m, i) => {
      const g = groups.findIndex((x) => x.modules.has(m.id)) + 1;
      if (packed) out[at + (i >> 1)] |= g << 4 * (i & 1);
      else out[at + i] = g;
    });
    at += packed ? Math.ceil(p.modules.length / 2) : p.modules.length;
  }
  {   // the panel: what the patch makes of the FM-1's buttons, the labels of its knobs and buttons
    const panel = p.modules.find((m) => m.type === 'fm1')?.panel;
    const mask = (on: (b: string) => boolean): number => PANEL_BUTTONS.reduce((k, b, i) => (on(b) ? k | (1 << i) : k), 0);
    // a switching Toggle is on while its targets are bypassed; a button that does nothing never switches
    const lit = (b: string): boolean => switches(panel, b) && (kindOf(panel, b) === 'bypass' ? toggleEngaged(source, b) : !!panel?.on?.includes(b));
    dv.setUint16(at, mask((b) => switches(panel, b)), true);
    dv.setUint16(at + 2, mask(lit), true);
    const labels = panelLabels(p);
    if (ver >= SLIM) {   // (the byte of the labels it holds, then each as a text)
      out[at + 4] = labels.reduce((k, s, i) => (s ? k | (1 << i) : k), 0);
      let q = at + 5;
      for (const s of labels) if (s) {
        out[q++] = s.length;
        for (let j = 0; j < s.length; j++) out[q++] = s.charCodeAt(j);
      }
    } else labels.forEach((s, i) => { for (let j = 0; j < s.length; j++) out[at + 4 + i * PANEL_LABEL_MAX + j] = s.charCodeAt(j); });
    at += panelBytes(p, ver);
  }
  for (const m of p.modules) {
    const def = DEFS[m.type];
    out[at++] = TYPE_ORDER.indexOf(m.type) | (m.bypass && !helpers.has(m.id) ? BYPASS_BIT : 0);
    const ps = storedParams(m, ver, morph, keep.get(m.id));
    const pres = def.paramInputs && ver >= COUNTED ? presenceOf(m) : 0;
    if (ver >= COUNTED) out[at++] = ps.length | (def.paramInputs && !pres ? REC_TEMPLATE : 0) | (stereoIn(m, groups) ? REC_STEREO : 0);
    if (packed) {
      const vals = packParams(m, ps);
      out.set(vals, at);
      at += vals.length;
    } else for (const pd of ps) {
      dv.setInt32(at, toQ16(m.params[pd.name] ?? pd.default), true);
      at += 4;
    }
    if (def.paramInputs) {
      const mask = (x: number): void => {
        if (maskBytes(m.type) === 4) dv.setUint32(at, x, true);
        else dv.setUint16(at, x, true);
        at += maskBytes(m.type);
      };
      const att = m.att ?? [1, 1];
      if (ver < COUNTED) {   // (both attenuverters, the masks of p1 and p2 and four empty knob columns)
        for (const a of att) {
          dv.setInt32(at, toQ16(a), true);
          at += 4;
        }
        for (let k = 0; k < OLD_MASKS; k++) mask(k < SOURCES.length ? maskOf(m, SOURCES[k]) : 0);
      } else if (pres) {     // (the presence byte, then the items off the template)
        out[at++] = pres;
        for (const [bit, a] of [[PRES_ATT1, att[0]], [PRES_ATT2, att[1]]]) if (pres & bit) {
          dv.setInt32(at, toQ16(a), true);
          at += 4;
        }
        if (pres & PRES_P1) mask(maskOf(m, 'p1'));
        if (pres & PRES_P2) mask(maskOf(m, 'p2'));
        if (pres & PRES_SEED) out[at++] = m.seedIndex!;
        if (pres & PRES_KEY) out[at++] = m.trackKey!;
      }
    }
    if (m.type === 'steps') {
      const name = trackName(m.name);
      for (let j = 0; j < name.length; j++) out[at + j] = name.charCodeAt(j);
      const cut = 100 - (m.trackLevel ?? 100);
      for (let j = 0; j < 7; j++) out[at + j] |= ((cut >> j) & 1) << 7;
    }
    if (m.type === 'drummap') {
      const from = keysInto(source, source.modules.find((x) => x.id === m.id) ?? m);
      const key = !from ? 0 : from.type === 'fm1' ? 1 : index.has(from.id) ? 2 + index.get(from.id)! : 0;
      if (key > 255) throw new Error('Format 84 cannot address a high Drum Map key source');
      out[at] = key;
    }
    if (m.type === 'dx7') out.set(voiceBytes(m.voice), at);   // (its voice, the DX7's packed 128 bytes)
    if (m.type === 'speak') out.set(speakBytes(m.phrase).bytes, at);   // (its phoneme string, speak.ts)
    at += def.data ?? 0;
  }
  const ports = cablePorts(p);
  if (packed) {
    const cables = packCables(p, ver);
    out.set(cables, at);
    at += cables.length;
  } else if (grouped) {   // (format 64: a 4-bit count per module, then per module the cables into it, in the patch's order)
    for (const c of p.cables) out[at + (index.get(c.to.module)! >> 1)] += index.get(c.to.module)! & 1 ? 16 : 1;
    at += Math.ceil(p.modules.length / 2);
    for (const m of p.modules)
      for (const c of p.cables) if (c.to.module === m.id) {
        const [fp, tp] = ports(c);
        out.set([index.get(c.from.module)!, fp << 4 | tp], (at += 2) - 2);
      }
  } else for (const c of p.cables) {
    const [fp, tp] = ports(c);
    if (short) out.set([index.get(c.from.module)!, index.get(c.to.module)!, fp << 4 | tp], (at += 3) - 3);
    else out.set([index.get(c.from.module)!, fp, index.get(c.to.module)!, tp], (at += 4) - 4);
  }
  {   // format 67's side section (#1141)
    const sides = sideRecord(p, groups, ver, packed);
    out.set(sides, at);
    at += sides.length;
  }
  const bValue = (m: ModuleInst, pd: ParamDef): void => {
    dv.setInt32(at, toQ16(m.paramsB?.[pd.name] ?? m.params[pd.name] ?? pd.default), true);
    at += 4;
  };
  const moduleMask = (): void => {
    p.modules.forEach((m, i) => { if (m.paramsB) out[at + (i >> 3)] |= 1 << (i & 7); });
    at += Math.ceil(p.modules.length / 8);
  };
  if (morph && ver < COUNTED) {   // (every value of every record, then the module mask)
    for (const m of p.modules) for (const pd of storedParams(m, ver, morph, keep.get(m.id))) bValue(m, pd);
    moduleMask();
  } else if (morph) {             // (format 51: the module mask, then per module with a B side its bitmap and the B values off A)
    moduleMask();
    for (const m of p.modules) {
      if (!m.paramsB) continue;
      const ps = storedParams(m, ver, morph, keep.get(m.id));
      const diff = morphDiff(m, ps);
      for (const j of diff) out[at + (j >> 3)] |= 1 << (j & 7);
      at += Math.ceil(ps.length / 8);
      for (const j of diff) bValue(m, ps[j]);
    }
  }
  out.set(waves, at);   // (format 73's wavetables, #1473: where the disabled-input masks were; from format 76 the custom scales after them, #1710)
  at += waves.length;
  if (routes.length) {
    out[at++] = routes.length;
    for (const r of routes) {
      out[at++] = r.mod; out[at++] = r.input;
      if (r.bytes === 4) dv.setUint32(at, r.mask, true);
      else dv.setUint16(at, r.mask, true);
      at += r.bytes;
    }
  }
  if (valued.length) {
    out[at++] = valued.length;
    for (const i of valued) {
      const words = noteWords(p.modules[i].notes), count = countBytes(words.length);
      out[at] = i;
      out.set(count, at + 1);
      words.forEach((w, j) => dv.setUint32(at + 1 + count.length + 4 * j, w, true));
      at += trackRecSize(words.length);
    }
  }
  if (pats.length) {
    out.set(pats, at);
    at += pats.length;
  }
  if (locks.length) {
    out.set(locks, at);
    at += locks.length;
  }
  if (links.length) {
    out.set(links, at);
    at += links.length;
  }
  if (devs.length) {
    const rec = [...deviceRecord(devs, p, ver, { source, table }), ...extrasRecord(devs, source, p, names, ver)];
    out.set(rec, at);
    at += rec.length;
  }
  if (kinds.length) {
    out.set(kinds, at);
    at += kinds.length;
  }
  const maps = drumMaps(p);
  if (maps.length) {
    out[at++] = maps.length;
    for (const i of maps) {
      const m = p.modules[i];
      out[at++] = i;
      if (ver >= SLIM) {   // (the rows it names, then each of their names as a text; the others' are the default)
        const named = Array.from({ length: DRUM_ROWS }, (_, r) => drumNamed(m, r));
        out[at++] = named.reduce((k, x, r) => (x ? k | (1 << r) : k), 0);
        for (let r = 0; r < DRUM_ROWS; r++) if (named[r]) {
          const name = drumRowText(m, r);
          out[at++] = name.length;
          for (let c = 0; c < name.length; c++) out[at++] = name.charCodeAt(c);
        }
        continue;
      }
      for (let r = 0; r < DRUM_ROWS; r++, at += TRACK_NAME_MAX) {
        const name = drumRowText(m, r);
        for (let c = 0; c < name.length && c < TRACK_NAME_MAX; c++) out[at + c] = name.charCodeAt(c) & 0x7f;
      }
    }
  }
  out.set(origins, at);
  at += origins.length;
  out.set(rack, at);
  at += rack.length;
  if (ranges.length) {
    out[at++] = ranges.length;
    for (const r of ranges) out.set([r.mod, r.pin | (r.bi ? RANGE_BIPOLAR : 0), r.par, r.lo, r.hi], (at += 5) - 5);
  }
  out.set(mapRecord(source, p, devs), at);   // (the MIDI mappings, last: format 65, #1067)
  return out;
}

/** a line of the FM-1's line areas in bytes, rounded to whole words (engine.c LINE_BYTES) */
const lineBytes = (n: number): number => (n + 3) & ~3;
/** the lines of the fixed-size line modules, bytes (engine.c): a string or comb line per copy (STR_LEN), the granular's 1 s
 * and its grain records (grain_line_t), the reverb's eight lines, allpasses and pre-delay (RV_LEN) and its ring of the last
 * block's inputs (RV_MEM, D-1103: 128 int32), the chorus's (CH_LEN), the Limiter's lookahead (LIMIT_AHEAD int32), a DX7
 * copy's voice state (dx7.h dx7_t, 1,328 bytes), a Speak copy's phrase and state (engine.c speak_t). A Stereo utility's
 * lines follow its saved delays: stutilBytes */
export const LINES = {
  string: lineBytes(2 * 1104), grain: lineBytes(2 * 44118 + 8 * 24), reverb: lineBytes(2 * 8074 + 4 * 128), chorus: lineBytes(2 * 927),
  limit: lineBytes(4 * LIMIT_AHEAD), dx7: lineBytes(1328), speak: lineBytes(SPEAK_LINE),
} as const;
/** a Delay's line, bytes, from its length (modules.ts delayLine; engine.c dly_samples) */
export const delayBytes = (ms: number): number => lineBytes(2 * delayLine(ms));
/** bytes of one fixed-port module copy, one signal buffer (ENG_BUF_BYTES: 128 samples of 4 bytes) and
 * one parameter value in the FM-1's memory */
export const INST_BYTES = 264, BUF_BYTES = 512, PAR_BYTES = 4;
/** Compact inst_t excludes the port arrays. The spare has no ports. */
const COMPACT_INST_BYTES = 152, PORT_BYTES = 4;
export let compactPorts = false;
/** the FM-1 shortens or parks effect lines when a patch does not fit as saved (elastic.ts) */
export let elasticMemory = true;
/** bytes of one module in the FM-1's memory (engine.c node_t, ENG_NODE_BYTES): its settings and connections, taken from the
 * arena per module since #721 (the fixed table of 64 they had before is part of the arena now) */
export const NODE_BYTES = 92;
/** bytes the FM-1's two fixed tables of 128 module indices held (engine.c ENG_TABLE_BYTES_128, keep in step): the order the
 * modules run in and the Output modules, taken from the arena per patch since 1.27 (tablesBytes) */
export const TABLE_BYTES_128 = 2 * 128;
/**
 * The FM-1's memory a patch takes (#649, engine.c eng_arena, ENG_ARENA): one arena divided when the patch loads, as big
 * as the fixed pools it replaced (128 copies, 255 buffers, 1536 values, and the line area of a 700 ms delay line, 8 string
 * lines and a granular line, D-375, and the spare copy: every patch that fitted before fits), and since #721 the table of
 * 64 modules (NODE_BYTES each) it took over: a patch's modules come from it, and since 1.27 the order and Output tables
 * (TABLE_BYTES_128). Modules, their tables, module copies (and the spare copy the
 * FM-1 keeps), signal buffers and parameter values take their bytes first. The lines go into what is left.
 * Firmware through format 82 has a second line area in low RAM, now occupied by patch buffers and the cable index.
 */
const LEGACY_ARENA = delayBytes(DELAY_LENGTH_DEFAULT) + 8 * LINES.string + LINES.grain + 255 * BUF_BYTES + 129 * INST_BYTES + 1536 * PAR_BYTES + 64 * NODE_BYTES
  + TABLE_BYTES_128;
const WIDE_ARENA = LEGACY_ARENA + 1916; // engine.c WIDE_GAIN
const NOTE_ARENA = WIDE_ARENA + 1104; // engine.c: the former fixed pairs, less the slot indexes
const VOICE_ARENA = NOTE_ARENA + 3520; // formerly fixed groups; Main and each active group now take 600 bytes
export let ARENA = VOICE_ARENA;
const LEGACY_LOW = lineBytes(2 * 8074) + LINES.chorus + 8192;
export let LINE_LOW = 0;
/** the FM-1's limits (firmware/src/engine.c: ENG_MAX_MODULES, ENG_MAX_CABLES, POLY_MAX_GROUPS, POLY_MAX_PARTS, ENG_MAX_ARPS, ENG_MAX_HARMS,
 * ENG_MAX_TRACKS, ENG_MAX_NOTES; proto.c M1_PATCH_MAX). `memory`: the arena and the low line area, bytes (memoryBudget):
 * the module copies, signal buffers, parameter values and lines share it. `instances` and `buffers` are sanity caps
 * (ENG_MAX_INST, ENG_NBUF): the memory is the real limit.
 */
export const DEVICE = {
  modules: MAX_MODULES, cables: MAX_CABLES, poly: MAX_POLY, parts: MAX_PARTS, voices: MAX_POLY_VOICES, instances: COPIES_1_47, buffers: 1023,
  sums: 512, sources: 640, // engine.c MAX_SUM, MAX_SRC
  memory: ARENA + LINE_LOW, arps: 16, harms: 16, tracks: 16, notes: 1536, locks: PATCH_LOCKS_MAX, bytes: MAX_PATCH_BYTES,
};
/** Without explicit capabilities, charge fixed port arrays and keep the byte-addressed module limit. Elastic memory came
 * after the voice pool, so a caller that rules the pool out rules it out too. */
export function setPatchCapacity(wide: boolean, packed = true, compact = false, pooled = wide, voicePool = pooled, maxModules = MAX_MODULES, elastic = voicePool): void {
  compactPorts = wide && compact;
  elasticMemory = wide && elastic;
  DEVICE.modules = wide && packed && Number.isInteger(maxModules) && maxModules > MAX_MODULES ? Math.min(maxModules, NMOD9_MAX) : MAX_MODULES;
  DEVICE.instances = DEVICE.modules > MAX_MODULES ? MAX_COPIES : packed ? COPIES_1_47 : COPIES_1_45;
  DEVICE.arps = DEVICE.harms = wide && pooled ? DEVICE.tracks : 2;
  DEVICE.poly = wide && voicePool ? MAX_POLY : LEGACY_POLY;
  ARENA = !wide ? LEGACY_ARENA : voicePool ? VOICE_ARENA : pooled ? NOTE_ARENA : WIDE_ARENA;
  LINE_LOW = wide ? 0 : LEGACY_LOW;
  DEVICE.memory = ARENA + LINE_LOW;
  DEVICE.cables = wide ? MAX_CABLES : LEGACY_CABLES;
  DEVICE.sums = wide ? 512 : 160;
  DEVICE.sources = wide ? 640 : 320;
  DEVICE.bytes = wide ? MAX_PATCH_BYTES : PATCH_HALF;
}
/** Count or encode for another FM-1 or the offline bank. Never hold that budget across a MIDI wait. */
export function withPatchCapacity<T>(wide: boolean, read: () => T, packed = true, compact = false, pooled = wide, voicePool = pooled, maxModules = MAX_MODULES, elastic = voicePool): T {
  const wasWide = DEVICE.bytes === MAX_PATCH_BYTES, wasPacked = DEVICE.instances > COPIES_1_45, wasCompact = compactPorts;
  const wasPooled = DEVICE.arps > 2, wasVoicePool = DEVICE.poly === MAX_POLY, wasModules = DEVICE.modules, wasElastic = elasticMemory;
  if (wide === wasWide && packed === wasPacked && (wide && compact) === wasCompact && pooled === wasPooled && voicePool === wasVoicePool && maxModules === wasModules && (wide && elastic) === wasElastic) return read();
  setPatchCapacity(wide, packed, compact, pooled, voicePool, maxModules, elastic);
  try { return read(); } finally { setPatchCapacity(wasWide, wasPacked, wasCompact, wasPooled, wasVoicePool, wasModules, wasElastic); }
}

export type BudgetKey = keyof typeof DEVICE;
/** one line of the budget: what the patch uses of one FM-1 limit (`cpu`: the estimated load in percent of 100; `browser`: a
 * browser-only ability the patch uses, `label` says which, used 1 of 0) */
export interface BudgetItem { key: BudgetKey | 'cpu' | 'browser'; label: string; used: number; max: number }

/** kilobytes, one decimal under 10 KB, else whole */
export const kb = (bytes: number): string => (bytes < 10240 ? (bytes / 1024).toFixed(1) : String(Math.round(bytes / 1024)));
/** a budget line over its limit in words: "CPU 130 %", "Memory 400 of 362 KB", "130 modules of 128" */
export const overText = (i: BudgetItem): string => (i.key === 'cpu' ? `CPU ${i.used} %` : i.key === 'browser' ? i.label
  : i.key === 'memory' ? `Memory ${kb(i.used)} of ${kb(i.max)} KB${i.used <= i.max ? ' (the lines do not fit what is left)' : ''}` : `${i.used} ${i.label} of ${i.max}`);

/** the types whose modules take lines from the FM-1's memory */
export const LINE_TYPES = ['delay', 'string', 'comb', 'grain', 'reverb', 'chorus', 'limit', 'dx7', 'stutil', 'speak'];
/** the line of each fixed-size line type, bytes (the comb uses a string line) */
const FIXED_LINE: Record<string, number> = { string: LINES.string, comb: LINES.string, grain: LINES.grain, reverb: LINES.reverb, chorus: LINES.chorus, limit: LINES.limit, dx7: LINES.dx7, speak: LINES.speak };
/** a Stereo utility's two delay lines, bytes, for its saved delays (modules.ts stuLineLen; engine.c stu_len): 0 when both
 *  are 0, so it then takes no line */
export const stutilBytes = (params: Record<string, number>): number => lineBytes(8 * stuLineLen(params.dl ?? 0, params.dr ?? 0, DEVICE_SR));

/**
 * Where the FM-1 puts lines of these sizes (bytes), as engine.c line_place does when a patch loads: the largest first (of
 * equal ones the first), each into the area with the least room that holds it (`low` when both have the same). The area of
 * each line (0 low, 1 what the arena has left: `pool` bytes), or null when one does not fit.
 */
export function linePlace(sizes: number[], pool: number = ARENA): (0 | 1)[] | null {
  if (!LINE_LOW) return sizes.reduce((sum, n) => sum + n, 0) <= pool ? Array(sizes.length).fill(1) : null;
  const free = [LINE_LOW, pool];
  const out: (0 | 1)[] = new Array(sizes.length);
  const order = sizes.map((b, i) => i).sort((x, y) => sizes[y] - sizes[x] || x - y);
  for (const i of order) {
    const b = sizes[i];
    const ok0 = b <= free[0], ok1 = b <= free[1];
    if (!ok0 && !ok1) return null;
    const r: 0 | 1 = ok0 && (!ok1 || free[0] <= free[1]) ? 0 : 1;
    free[r] -= b;
    out[i] = r;
  }
  return out;
}

/** the control that frees a module's lines, and the bytes it frees at most. `lower` the row `param` (and `also`, when both
 * hold the same line), `bypass` the effect (its lines go to a patch that needs them), use fewer `voices`, or `remove` it */
export interface LineAdjust { module: number; param: string | null; also?: string; action: 'lower' | 'bypass' | 'voices' | 'remove'; frees: number }
/** one line-type module's share of the memory: its lines (one per copy: a string or comb in a poly assembly has one per
 * part), bytes; `savedBytes` what its saved settings ask for, more than `bytes` when the FM-1 shortens it, or parks it (no
 * lines: it cannot switch on until there is room). A Delay: its saved and its real longest time in the line (length, ms),
 * and whether the user reserved it */
export interface LineUse { id: number; type: string; copies: number; bytes: number; savedBytes: number; parked: boolean; adjust: LineAdjust;
  mode?: 'auto' | 'manual'; savedMs?: number; effectiveMs?: number }
/** what a patch's device form takes of the FM-1's arena besides its lines (engine.c eng_load): its module copies (one per
 * part of its poly group, and the spare copy), signal buffers (one per connected output port and copy, and one per input
 * copy with two or more sources, or fed by a scaled cable: a module outside a poly assembly reading a per-part output has
 * one source per part), parameter values (per module its type's, twice that with a morph B side, and per copy their
 * effective values) and the scaled cables' bytes (#1475, `scaled`: engine.c E.scab, 12 a cable, and E.sclw, 4 a word of
 * each scaled sum, feeds.ts scaledWords) */
export interface PoolUse { instances: number; buffers: number; params: number; physicalBuffers?: number; scaled: number; sums: number; sources: number }
/** the memory a patch takes on the FM-1 (#649): each line-type module's lines, the module copies, signal buffers and
 * parameter values; `used` the total bytes of the arena and the low line area, `max` theirs, and whether the lines fit
 * what the others leave (`fits`, linePlace) */
export interface LineBudget { modules: LineUse[]; pool: PoolUse; used: number; max: number; fits: boolean; lines: number; copiesBytes: number; buffersBytes: number; paramsBytes: number;
  /** the modules (#721): how many, their bytes (NODE_BYTES each) */
  nodes: number; nodesBytes: number; keyBytes: number; groupBytes: number;
  /** the order and Output tables (engine.c eng_load, E.order and E.outputs): one index per module and per Output,
   * one byte each through 254 modules, two above that, rounded up together to a multiple of 4 */
  tablesBytes: number;
  /** the patch's own wavetables (#1473, engine.c wt_load): their bytes, rounded up to a multiple of 4; 0 without */
  wavesBytes: number;
  /** the patch's custom scales (#1710, engine.c sc_load): a word per offset, count, period and note; 0 without */
  scalesBytes: number;
  /** the scaled cables' tables (PoolUse.scaled) */
  scaledBytes: number;
  /** the built-in wavetables the FM-1 builds after the lines when the patch has a Wavetable (engine.c wt_build, D-190):
   *  WT_TABLE_BYTES when they fit what the lines leave of the arena, else 0 */
  wtTablesBytes: number;
  /** the patch has a Wavetable and leaves too little of the arena for its tables: the FM-1 plays the sine for every
   *  frame (D-1475) */
  wtSine: boolean;
  /** how far the FM-1 goes to fit the lines: 0 as saved (or it does not fit), 1 shorter Delays, 2 parked modules too */
  reclaimed: 0 | 1 | 2;
  /** the count let the FM-1 do so */
  elastic: boolean;
  /** what the arena leaves after everything else and the lines, bytes (0 when the lines do not fit) */
  arenaLeft: number }
/** the copies of each module of a device form: the parts of its poly group, two in stereo mode (#1141), else one */
function copiesOf(p: Patch, groups: DeviceGroup[]): (id: number) => number {
  const copies = new Map<number, number>();
  groups.forEach((g) => g.modules.forEach((id) => copies.set(id, g.cfg.parts)));
  for (const m of p.modules) if (stereoIn(m, groups)) copies.set(m.id, 2);
  return (id) => copies.get(id) ?? 1;
}
/** PoolUse of a device form (`groups`: its poly groups), counted as eng_load takes them: a buffer per copy of each output
 *  something reads (feeds.ts outputRead), and per copy of each input a copy sums (two or more sources, or a scaled cable:
 *  feeds.ts summedInto) */
export function poolUse(p: Patch, groups: DeviceGroup[], allocation: BufferAllocation = 0): PoolUse {
  const x = feedModel(p, groups);
  let instances = 0, buffers = 0, words = 0;
  let sums = 0, sources = 0, temporary = 0;
  const nscab = x.cables.filter((c) => c.scaled).length;
  p.modules.forEach((m, i) => {
    instances += x.copies[i];
    for (const port of DEFS[m.type].outputs) if (outputRead(x, i, port.name)) buffers += x.copies[i];
    // The two stereo copies can sum different inputs; poly parts have the same source counts.
    const sides = stereoAt(x, i) ? 2 : 1, copies = x.copies[i] / sides;
    let summed = 0;
    for (let v = 0; v < sides; v++) {
      DEFS[m.type].inputs.forEach((port, j) => {
        const fs = feeds(x, i, port.name, v);
        if (!fs.length) return;
        const scaled = nscab && fs.some((f) => x.cables[f.cable].scaled);
        // eng_load appends then discards a lone direct source, so the final one needs a free entry.
        temporary = fs.length === 1 && !scaled ? 1 : 0;
        if (temporary) return;
        sums += copies;
        sources += copies * fs.length;
        if (scaled) words += copies * (1 + fs.length);
        if (!(summed & (1 << j))) buffers += x.copies[i];
        summed |= 1 << j;
      });
    }
  });
  let params = 0; // engine.c par_take: a node's values (and morph B side), each instance's effective values
  const morph = hasMorph(p);
  p.modules.forEach((m, i) => { params += DEFS[m.type].params.length * ((morph ? 2 : 1) + x.copies[i]); });
  return { instances, buffers, params, sums, sources: sources + temporary, scaled: 12 * nscab + 4 * words,
    ...(allocation === 1 ? { physicalBuffers: signalBuffers(p, groups).physical } : {}) };
}
/** the memory of a patch's device form (what eng_load takes, a copy per part as it counts them). `elastic` false: with
 * every line as saved */
export function lineBudget(source: Patch, allocation: BufferAllocation = 0, elastic = elasticMemory): LineBudget {
  const { patch: p, groups } = deviceView(source, true);
  return linesOf(source, p, groups, poolUse(p, groups, allocation), elastic);
}
/** the modules whose lines the FM-1 shortens or parks to make the patch fit; none when it does not fit */
export const lineChanges = (b: LineBudget): LineUse[] => b.modules.filter((u) => u.bytes !== u.savedBytes);
/** what frees memory, the most first */
export const lineAdjustments = (b: LineBudget): LineAdjust[] => b.modules.map((u) => u.adjust).filter((a) => a.frees > 0).sort((a, b) => b.frees - a.frees);
/** The names a player sees on the module, FX card and instrument, from the inside out. */
export function lineLocation(p: Patch, id: number): string[] {
  const m = p.modules.find(x => x.id === id);
  if (!m) return [];
  const names = [moduleTitle(m, DEFS[m.type].label)];
  let card = assemblyOf(p, id);
  while (card) {
    if (card.drawer) {
      const owner = ownerOf(p, card);
      names.push(owner === 'output' ? 'Output' : owner.label);
      break;
    }
    const parent = parentOf(p, card.id);
    if ((card.chain || !parent) && card.label !== names[0]) names.push(card.label);
    card = parent;
  }
  return names;
}
export function lineAction(type: string, a: LineAdjust): string {
  return a.action === 'lower' ? `lower ${[a.param!, ...(a.also ? [a.also] : [])].map((n) => longName(type, n).toUpperCase()).join(' and ')}`
    : a.action === 'bypass' ? 'turn it off or remove it' : a.action === 'voices' ? 'use fewer VOICES' : 'remove it';
}
/** a control that frees memory in words: "Shush Delay: lower LENGTH" */
export function adjustText(p: Patch, a: LineAdjust): string {
  const m = p.modules.find((x) => x.id === a.module);
  if (!m) return '';
  const title = moduleTitle(m, DEFS[m.type].label), card = assemblyOf(p, m.id)?.name;
  const act = lineAction(m.type, a);
  return `${card && !title.includes(card) ? `${card} ` : ''}${title}: ${act}`;
}
/** the memory a two-core schedule takes (#802, engine.c eng_load): its buffers (the lanes' own) and the lines, beside the
 * copies and values of allocation rule 1 (`one`: the one-core memory under it; `step`: how far the
 * FM-1 goes for the lines, LineBudget.reclaimed). The last retry must leave room for the full wave tables; earlier plans build
 * them in what remains. Input: deviceView(source, true) */
function scheduledLines(source: Patch, p: Patch, groups: DeviceGroup[], s: Schedule, one: LineBudget, step: number): LineBudget {
  const lines = linesOf(source, p, groups, { ...one.pool, physicalBuffers: signalBuffers(p, groups, false, s).physical }, one.elastic, step as 0 | 1 | 2, !!s.depth);
  return lines;
}
/** the physical signal buffers engine.c allocates (rule 1): its two-core schedule's while they fit, else the one-core
 * allocation's */
export function deviceBuffers(source: Patch): number {
  const { patch: p, groups } = deviceView(source, true);
  const { rig, table } = planCosts(CPU), one = linesOf(source, p, groups, poolUse(p, groups, 1));
  const s = fittingSchedule((mode) => schedule(p, groups, rig, table, chainHelpers(source), rackTargets(source), mode), (q, step) => scheduledLines(source, p, groups, q, one, step).fits, () => one.elastic ? 2 : 0);
  return signalBuffers(p, groups, false, s.on ? s : undefined).physical;
}
export const KEY_ROUTING_BYTES = 8040;
/** eng_load preflights every switch position, including currently bypassed cards. Snapshots travel with
 * a Steps event, so only Harmonizers on the same track need separate columns in the three queues. */
function noteBytes(p: Patch): number {
  const chained = p.modules.some(m => m.type === 'steps') && chainedHarmonizer(p);
  if (DEVICE.arps === 2) return chained ? KEY_ROUTING_BYTES : 0;
  let bytes = 0;
  for (const m of p.modules) bytes += m.type === 'arp' ? 100 : m.type === 'harm' ? 272 : 0;
  if (!chained) return bytes;
  const types = new Map(p.modules.map(m => [m.id, m.type]));
  const counts = new Map<number, number>();
  let branches = 0;
  for (const { from, to } of p.cables) {
    if (from.port !== 'keys' || to.port !== 'keys' || types.get(from.module) !== 'steps' || types.get(to.module) !== 'harm') continue;
    const n = (counts.get(from.module) ?? 0) + 1;
    counts.set(from.module, n);
    branches = Math.max(branches, n);
  }
  return bytes + 5992 + 1024 * branches;
}
/** the control that frees module `m`'s lines (`one` bytes each, `copies` of them) */
function adjustOf(m: ModuleInst, one: number, copies: number, poly: boolean): LineAdjust {
  const all = { module: m.id, param: null, frees: one * copies };
  if (m.type === 'delay') return { ...all, param: 'length', action: 'lower', frees: (one - delayBytes(0)) * copies };
  if (m.type === 'stutil') {
    const { dl = 0, dr = 0 } = m.params, param = dr > dl ? 'dr' : 'dl', other = param === 'dl' ? 'dr' : 'dl';
    const rest = stutilBytes({ [other]: m.params[other] ?? 0 });
    return rest === one ? { ...all, param, also: other, action: 'lower' } : { ...all, param, action: 'lower', frees: (one - rest) * copies };
  }
  if (elasticMemory && m.type !== 'string' && PARKABLE[m.type] && !m.bypass) return { ...all, action: 'bypass' };
  return poly && copies > 1 ? { ...all, action: 'voices', frees: one } : { ...all, action: 'remove' };
}
/** the memory of the device form `p`: with its lines as saved while they fit (then, with a Wavetable whose tables do not,
 * with shorter Delays if that makes room for them), else with `elastic` shorter Delays, else parked modules too, both
 * leaving room for the tables. `only`: that step alone, for a schedule; `tables`: it must leave them room as saved */
function linesOf(source: Patch, p: Patch, groups: DeviceGroup[], pool: PoolUse, elastic = elasticMemory, only?: 0 | 1 | 2, tables = false): LineBudget {
  const ninst = copiesOf(p, groups);
  const modules: LineUse[] = [];
  const sizes: number[] = [];
  let copiesBytes = (pool.instances + 1) * (compactPorts ? COMPACT_INST_BYTES : INST_BYTES);
  for (const m of p.modules) {
    const line = LINE_TYPES.includes(m.type);
    if (!compactPorts && !line) continue;
    const n = ninst(m.id);
    if (compactPorts) {
      const def = DEFS[m.type];
      copiesBytes += n * (def.inputs.length + def.outputs.length) * PORT_BYTES;
    }
    if (!line) continue;
    const one = m.type === 'delay' ? delayBytes(m.params.length ?? DELAY_LENGTH_DEFAULT) : m.type === 'stutil' ? stutilBytes(m.params) : FIXED_LINE[m.type];
    if (!one) continue;   // (a Stereo utility without delays: no line)
    for (let k = 0; k < n; k++) sizes.push(one);
    modules.push({ id: m.id, type: m.type, copies: n, bytes: one * n, savedBytes: one * n, parked: false,
      adjust: adjustOf(m, one, n, groups.some((g) => g.modules.has(m.id))),
      ...(m.type === 'delay' ? { mode: lengthReserved(m.params.length) ? 'manual' as const : 'auto' as const, savedMs: lengthMs(m.params.length), effectiveMs: lengthMs(m.params.length) } : {}) });
  }
  let lines = sizes.reduce((a, b) => a + b, 0);
  const buffersBytes = (pool.physicalBuffers ?? pool.buffers) * BUF_BYTES, paramsBytes = pool.params * PAR_BYTES;
  const nodes = p.modules.length, nodesBytes = nodes * NODE_BYTES;
  const tablesBytes = lineBytes((nodes + p.modules.filter((m) => m.type === 'output').length) * (nodes >= 255 ? 2 : 1));
  const keyBytes = noteBytes(p);
  const groupBytes = DEVICE.poly === MAX_POLY ? 600 * (1 + groups.length) : 0;
  const wavesBytes = p.wavetables?.length ? (wavetableBytes(p.wavetables).length + 3) & ~3 : 0;
  const scalesBytes = scaleArenaBytes(p.scales);
  const scaledBytes = pool.scaled;   // (#1475: engine.c E.scab and E.sclw)
  const taken = copiesBytes + buffersBytes + paramsBytes + nodesBytes + tablesBytes + keyBytes + groupBytes + wavesBytes + scalesBytes + scaledBytes;
  const wavetables = p.modules.some((m) => m.type === 'wavetable'), room = ARENA - taken;
  const tight = room - (wavetables ? WT_TABLE_BYTES : 0);
  let reclaimed: 0 | 1 | 2 = 0;
  const refused = only === 0 && tables && lines > tight;
  if (elastic && !refused && lines > tight && sizes.length <= MAX_LINES) {
    const saved = lines <= room;
    const steps: (1 | 2)[] = only ? [only] : saved ? [1] : only === 0 ? [] : [1, 2];
    const step = steps.find((k) => fitLines(source, p, groups, modules, tight, k === 2));
    if (step) {
      lines = modules.reduce((n, u) => n + u.bytes, 0);
      if (!saved) reclaimed = step;
      for (const u of modules) {
        if (u.parked) u.adjust = { module: u.id, param: null, action: 'remove', frees: 0 };
        else if (u.type === 'delay') u.adjust.frees = u.bytes - delayBytes(0) * u.copies;
      }
    }
  }
  let arenaLeft = room - lines;
  if (LINE_LOW && taken <= ARENA) {
    const placed = linePlace(sizes, ARENA - taken);
    arenaLeft = placed ? ARENA - taken - sizes.reduce((n, b, i) => n + (placed[i] ? b : 0), 0) : -1;
  }
  const fits = arenaLeft >= 0 && sizes.length <= MAX_LINES && !refused && (!only || lines <= tight);
  if (!fits) arenaLeft = 0;
  const wavetable = fits && wavetables;
  const wtTablesBytes = wavetable && arenaLeft >= WT_TABLE_BYTES ? WT_TABLE_BYTES : 0;
  return { modules, pool, used: taken + lines + wtTablesBytes, max: DEVICE.memory, fits, lines, copiesBytes, buffersBytes, paramsBytes, nodes, nodesBytes, keyBytes, groupBytes, tablesBytes, wavesBytes, scalesBytes, scaledBytes,
    wtTablesBytes, wtSine: wavetable && !wtTablesBytes, reclaimed, elastic, arenaLeft };
}
/** the most lines a patch can have (engine.c ENG_MAX_LINES) */
export const MAX_LINES = 128;
/**
 * The longest length (ms, a whole step of the row) Delay `id` can take with every other line of the patch where it is, at
 * least `floor`, all of them as saved (nothing shortened or parked); 0 when even the shortest does not fit. The editor's
 * length row stops there (lengthRoom).
 */
export function delayRoom(source: Patch, id: number, allocation: BufferAllocation = 0): number {
  const pd = DEFS.delay.params.find((q) => q.name === 'length')!;
  const m = source.modules.find((x) => x.id === id);
  if (!m || m.type !== 'delay') return 0;
  const was = m.params.length;
  const fits = (ms: number): boolean => {
    m.params.length = ms;
    try { return lineBudget(source, allocation, false).fits; } finally { if (was === undefined) delete m.params.length; else m.params.length = was; }
  };
  const step = pd.step ?? 10;
  if (!fits(pd.min)) return 0;
  let lo = pd.min, hi = pd.max;
  if (fits(hi)) return hi;
  while (hi - lo > step) {
    const mid = lo + Math.floor((hi - lo) / 2 / step) * step;
    if (fits(mid)) lo = mid; else hi = mid;
  }
  return lo;
}
/**
 * What to say when a patch does not fit the FM-1's memory (or a length stops at what is left): the memory used, and what
 * takes the most of it besides `except` (a module id: the one being changed), so the user knows what to shorten or remove.
 * "Memory full: 350 of 362 KB used. Shorten the other Delay or remove the Granular (86 KB)." When the module copies take
 * more than any line, fewer voices come first.
 */
export function linesAdvice(source: Patch, except?: number, allocation: BufferAllocation = 0): string {
  const b = lineBudget(source, allocation);
  const others = b.modules.filter((u) => u.id !== except).sort((x, y) => y.bytes - x.bytes);
  const name = (u: LineUse): string => `the ${DEFS[u.type].label}${u.copies > 1 ? ` (×${u.copies})` : ''}`;
  const delays = others.filter((u) => u.type === 'delay');
  const big = others.find((u) => u.type !== 'delay');
  const voices = b.copiesBytes > Math.max(0, ...others.map((u) => u.bytes)) ? `use fewer voices (the module copies take ${kb(b.copiesBytes)} KB)` : '';
  const tips = [voices, delays.length ? `shorten ${delays.length > 1 ? 'another Delay' : 'the other Delay'}` : '', big ? `remove ${name(big)} (${kb(big.bytes)} KB)` : ''].filter(Boolean);
  return `Memory full: ${kb(b.used)} of ${kb(b.max)} KB used.${tips.length ? ` ${tips.join(' or ').replace(/^./, (c) => c.toUpperCase())}.` : ''}`;
}

/**
 * The browser-only abilities a patch uses, one reason each ("Delay over 700 ms on the morph B side: browser only"); none:
 * the FM-1 can play everything in it. A parameter past the FM-1's range into its browser-only stretch
 * (ParamDef.browserMax), on either morph side. The Delay's time is the one such parameter: past 700 ms on its A side
 * the FM-1 plays it too (up to the Delay's length, which the FM-1's memory holds: lineBudget), so only a B side past it
 * is the browser's (the FM-1 keeps a B side past the range in 16 bits). A patch with any is over the FM-1 budget
 * (deviceBudget), so it is never sent.
 */
export function browserOnly(p: Patch): string[] {
  const out = new Set<string>();
  for (const m of p.modules) {
    const def = DEFS[m.type];
    if (!def) continue;
    for (const pd of def.params) {
      if (pd.browserMax === undefined) continue;
      const past = (v: number | undefined): boolean => v !== undefined && v > pd.max;
      const aOk = m.type === 'delay' && pd.name === 'time';
      const over = `${def.label} over ${pd.max}${pd.unit ? ` ${pd.unit}` : ''}`;
      if (!aOk && past(m.params[pd.name])) out.add(`${over}: browser only`);
      if (past(m.paramsB?.[pd.name])) out.add(`${over}${aOk ? ' on the morph B side' : ''}: browser only`);
    }
  }
  return [...out];
}

/** the limits that are sanity caps (#649): the memory is the real limit, so they show only when exceeded */
export const SANITY_CAPS: ReadonlySet<string> = new Set<BudgetKey>(['instances', 'buffers', 'sums', 'sources']);
const LABELS: Record<BudgetKey, string> = {
  modules: 'modules', cables: 'cables', poly: 'poly groups', parts: 'voices per group', voices: 'voices across groups', instances: 'module copies', buffers: 'signal buffers',
  sums: 'summed inputs', sources: 'sum sources',
  memory: 'memory', arps: 'arpeggiators', harms: 'harmonizers', tracks: 'step tracks', notes: 'step notes', locks: 'P-locks', bytes: 'patch bytes',
};

/**
 * What a patch costs on the FM-1, counted the way eng_load allocates: one instance per copy of a module (a module in a
 * poly assembly has one per part); one signal buffer per connected output port and copy, plus one per input copy with
 * two or more sources (a module outside a poly assembly reading a per-part output has one source per part); per module its
 * type's parameters (twice that when the patch has a morph B side) and per copy their effective values; all of them and
 * the lines of the line-type modules share the FM-1's memory (`memory`, `lines`: lineBudget, over when they do not fit;
 * #649: instances and buffers are only sanity caps). `items` lists every limit, `over`
 * those the patch exceeds, `memory` the fullest one as a fraction (single lines count only when exceeded) and `fullest` that
 * line; `cpu` the estimated processor load (cpu.ts); `use` the larger of the two. `fits` is false when the firmware would
 * refuse the patch or, by the estimate, could not render it in time, or when the patch uses a browser-only ability
 * (browserOnly: a `browser` line in `over`).
 * The editor and the browser engine have none of these limits.
 */
export interface Budget {
  buffers: number;
  instances: number;
  /** the parameter values eng_load takes (host_test checks them against the binary's) */
  params: number;
  fits: boolean;
  items: BudgetItem[];
  over: BudgetItem[];
  memory: number;
  fullest: BudgetItem | undefined;
  cpu: CpuEstimate;
  use: number;
  /** the memory: what takes it (lineBudget) */
  lines: LineBudget;
  /** the memory while the patch plays on both cores: what the wavetables really get (`lines` when it plays on one) */
  playbackLines: LineBudget;
  /** A hard wire-format refusal, even for tools that ignore estimated costs. */
  metadataError?: string;
}

/** Only cable endpoints and device membership gained wide indices. Check the compiled
 * positions, not the editor ids, before the MIDI link writes even the first pattern. */
function wideMetadataError(source: Patch, { p, groups, devs, highLocks }: { p: Patch; groups: DeviceGroup[]; devs: Device[]; highLocks: boolean }): string | undefined {
  const high = (i: number): boolean => i >= MAX_MODULES;
  const index = new Map(p.modules.map((m, i) => [m.id, i]));
  const highId = (id: number): boolean => high(index.get(id)!);
  const routes = routesOf(p), ranges = rangeList(p);
  if (routes.length > 255 || ranges.length > 255) return 'Format 84 metadata holds at most 255 input routes and 255 macro ranges';
  const highRef = 'Format 84 metadata can only control the first 254 modules';
  if (p.modules.some((m, i) => high(i) && !highModuleAllowed(m)) || highLocks ||
      groups.some(g => g.src !== undefined && highId(g.src)) ||
      routes.some(r => high(r.mod)) || ranges.some(r => high(r.mod)) ||
      source.midiLearn?.some(b => highId(b.module)) ||
      PANEL_BUTTONS.some(b => toggleTargets(source, b).some(highId)) ||
      rackPlan(source, { patch: p, groups })?.effects.some(e => e.targets.some(highId))) return highRef;
  for (const d of devs) {
    if (d.module !== undefined && highId(d.module)) return highRef;
    if (d.asm !== undefined) {
      const rows = cardRows(source, assemblyById(source, d.asm)!).rows;
      if (rows.length > 255 || deviceMembers(source, d, index).length > 255)
        return 'Format 84 metadata holds at most 255 rows and 255 members per card';
      if (rows.some(r => highId(r.module))) return highRef;
    }
    for (const pg of d.pages) {
      if (pg.display !== undefined && highId(pg.display)) return highRef;
      for (const r of pg.rows) {
        if (r.also && r.also.length > 255) return 'Format 84 metadata holds at most 255 additional targets per row';
        if (highId(r.module) || r.also?.some(t => highId(t.module))) return highRef;
      }
    }
  }
}

/** the pattern store the budget counts with: `every` for an FM-1 that stores every pattern 2..64 (#1202, #1199: only
 *  pattern 1, the songs and the links count against its bytes), `spill` for one of those that reads format 67 (#1292:
 *  pattern 1 too goes to the store when the patch cannot hold it, so only the songs and the links must fit), else
 *  `assume` (each linked pattern counts as the reference its link makes, every other one inside the patch) */
export type BudgetStore = 'assume' | 'every' | 'spill';

/** what the patch takes of the FM-1's limits, counted with `store` (BudgetStore) */
export function deviceBudget(source: Patch, allocation: BufferAllocation = 0, store: BudgetStore = 'assume'): Budget {
  const view = deviceView(source, true);
  const { patch: p, groups } = view;
  const ninst = copiesOf(p, groups);
  const pool = poolUse(p, groups, allocation);
  const { instances, buffers, params } = pool;
  const count = (...types: string[]): number => p.modules.filter((m) => types.includes(m.type)).reduce((n, m) => n + ninst(m.id), 0);
  const lines = linesOf(source, p, groups, pool);
  let parts = 1, voices = 0;
  for (const g of groups) {
    parts = Math.max(parts, g.cfg.parts);
    voices += g.cfg.parts;
  }
  const projected = layout(source, view, 0, store);
  const metadataError = p.modules.some(m => m.seedIndex !== undefined && !validInstanceSeed(m))
    ? 'The FM-1 can only store seed metadata from the first 254 module positions'
    : p.modules.length > MAX_MODULES ? wideMetadataError(source, projected) : undefined;
  const used: Record<BudgetKey, number> = {
    modules: p.modules.length, cables: p.cables.length, poly: groups.length, parts, voices,
    sums: pool.sums, sources: pool.sources,
    instances, buffers, memory: lines.used, arps: count('arp'), harms: count('harm'), tracks: count('steps'), notes: p.modules.reduce((n, m) => n + (m.type === 'steps' ? wordCount(m.notes) + (m.patterns ?? []).reduce((k, x) => k + wordCount(x?.notes), 0) : 0), 0),
    locks: p.modules.reduce((n, m) => n + (m.type === 'steps' ? (m.locks?.length ?? 0) + (m.patterns ?? []).reduce((k, x) => k + (x?.locks?.length ?? 0), 0) : 0), 0), bytes: projected.need,
  };
  const items = (Object.keys(DEVICE) as BudgetKey[]).map((key) => ({ key, label: LABELS[key], used: used[key], max: DEVICE[key] }));
  const over: BudgetItem[] = items.filter((i) => (i.key === 'memory' ? !lines.fits : i.used > i.max));
  // Older devices' two-slot limits and the sanity caps count only when exceeded.
  const counted = items.filter((i) => (i.max > 2 && !SANITY_CAPS.has(i.key)) || i.used > i.max);
  const fullest = counted.reduce<BudgetItem | undefined>((a, i) => (!a || i.used / i.max > a.used / a.max ? i : a), undefined);
  const memory = fullest ? fullest.used / fullest.max : 0;
  let playbackLines = lines, one = allocation === 1 ? lines : undefined;
  const cpu = cpuEstimate(source, CPU, 2, (s, step) => {
    one ??= linesOf(source, p, groups, poolUse(p, groups, 1));
    const scheduled = scheduledLines(source, p, groups, s, one, step);
    if (scheduled.fits) playbackLines = scheduled;
    return scheduled.fits;
  }, () => elasticMemory ? 2 : 0);
  if (cpu.use > 1 && !cpuSettings.warnOnly) over.push({ key: 'cpu', label: 'CPU (estimate)', used: Math.round(cpu.use * 100), max: 100 });
  for (const label of browserOnly(source)) over.push({ key: 'browser', label, used: 1, max: 0 });
  if (metadataError) over.push({ key: 'browser', label: metadataError, used: 1, max: 0 });
  return { buffers, instances, params, fits: !over.length, items, over, memory, fullest, cpu, use: Math.max(memory, cpu.use), lines, playbackLines, metadataError };
}

