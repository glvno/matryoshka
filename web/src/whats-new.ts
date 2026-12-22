// SPDX-License-Identifier: GPL-3.0-only
// What changed since the last visit: the About card links to this version's release notes, and someone who used an
// earlier version sees a card once with the main changes of the new one (a minor or major version: a patch release
// shows nothing). A first visit shows nothing; the tutorial's welcome is for them.
import { version } from '../package.json';
import { layers } from './escape';

const REPO = 'https://github.com/glvno/matryoshka';
const SEEN = 'matryoshka.seen-version';
/** keys that only someone who used the app before has */
const USED = ['matryoshka.patch', 'matryoshka.patches', 'modular-1.patch', 'modular-1.patches'];

/** the main changes, by "major.minor"; a version without an entry shows no card */
export const HIGHLIGHTS: Record<string, string[]> = {
  '1.45': [
    'Choose your FM-1 controls in the installer. Keep “Use legacy controls layout” ticked for the controls you know, or untick it for MODERN.',
    'In MODERN, tap SEQ to open STEPS. Hold HOME to adjust an armed instrument without leaving the grid. SELECT picks the instrument and ALGO turns its pages.',
    'Record a knob sweep in the editor or on the FM-1. When you stop turning, the value holds. To send a patch with a sweep, install firmware 1.45.',
    'Update the factory sounds when prompted. They include the controls sheet for your layout.',
  ],
  '1.44': [
    'Before a patch change on the FM-1 would drop unsaved changes it asks SAVE CHANGES?, and a dot before the patch\'s name shows them.',
    'Swing can move eighth notes (SWING NOTE 8THS), and in step record on the piano roll SEL + a key adds or deletes one note of a chord.',
    'Install the factory sounds again when the editor offers them: the 808 and 909 Kits and the controls sheet changed.',
  ],
  '1.43': [
    'The FM-1\'s sequencer: each pattern can keep its own swing, song entries repeat 1 to 8 times, and patterns switch on every track together. SEQ held + FX twice latches the fill.',
    'REC counts in before the pattern and records at once while running. SEQ held + GLO undoes the last take; SEQ held + LFO erases notes while recording.',
    'Bluetooth broadcast sync: set LINK > BT SYNC > SYNC to LEAD on one FM-1 and FOLLOW on the others, and they play to its beat with nothing to pair.',
  ],
  '1.42': [
    'The FM-1\'s settings menu (GLO) is five areas of pages: TIME, MIDI, SOUND, LINK and SYSTEM. GLO opens on TIME > TEMPO; SELECT steps the areas and ALGO an area\'s pages, as on the device pages.',
    'Every setting keeps its value but most have moved: CLOCK IN is on TIME > SYNC IN, MIDI CHANNEL on MIDI > NOTES, TUNING on SOUND > TUNING, BLUETOOTH and FM-1 LINK on LINK > CONNECTIONS.',
    'Install the factory sounds again when the editor offers them: the controls sheet and the GUIDE describe the new menu.',
  ],
  '1.41': [
    'FM-1 LINK: two FM-1s on 1.41 play together over Bluetooth, notes and clock both ways. Turn on BLUETOOTH on both, then GLO > LINK > CONNECTIONS > FM-1 LINK on one.',
    'MIDI clock in now drives the FM-1\'s own clock, so steps stay even and on time over USB, Bluetooth and the TRS jack.',
    'GLO > SOUND > TUNING > TUNING has ADAPT: every chord tuned pure as you play it. CLICK beside it is a metronome on every beat.',
    'A new Steps track is one bar of the time signature long, and the Quantizer\'s key can move through its new root input.',
  ],
  '1.40': [
    'Palette scenes: Save scene… in the patch\'s ⋯ menu changes the presets of some devices at the next bar line while the pattern plays on. On the FM-1, HOME and the scene\'s black key recall it.',
    'Hold HOME and the palette shows as a keyboard along the right edge of the FM-1\'s screen, each key named by its preset or scene.',
    'GLO > SOUND > TUNING > TUNING plays every patch in just intonation on any key. In the editor, FM-1 & MIDI > Tuning sends it to every FM-1 at once.',
    'Install the factory sounds again when the editor offers them: version 33 brings Cassia 1\'s line 2 envelopes back to the FM-1.',
  ],
  '1.39': [
    'The Quantizer has the rest of the common scales and four scales of your own per patch, in cents at any period: open Edit scale… on its card, or import a Scala .scl file.',
    'Send mode for an instrument\'s FX drawer: right-click the drawer\'s tab and give each voice its own send, such as a snare alone into the Gated reverb.',
    'GLO > TIME > RECORD > ROW PREVIEW: turn it OFF to pick drum rows on the SEQ page without hearing them. The master EQ and the other settings now carry across firmware updates.',
    'Install the factory sounds again when the editor offers them: they carry the GUIDE\'s words for ROW PREVIEW.',
  ],
  '1.38': [
    'Bluetooth MIDI: turn on GLO > LINK > CONNECTIONS > BLUETOOTH, then connect a Mac (Audio MIDI Setup) or an iPad app to the FM-1 without a cable. Notes, controls and clock go both ways.',
    'New factory sounds, version 32: install them when the editor offers. Until then the FM-1 plays its three built-in patches alone and says FACTORY SOUNDS MISSING.',
    'Verona Drum 1 and Canvas now come with the factory sounds, which makes room in the firmware for Bluetooth MIDI.',
  ],
  '1.37': [
    'FM-1 Big Screen and FM-1 Live show the FM-1\'s screen and lights on your computer over USB, and their on-screen panel can play it.',
    'A screen reader can speak the FM-1\'s screen: open fm1-reader\'s page with the FM-1 plugged in over USB.',
    'The FM-1 says 1 CORE: POWER OFF TO RESET when it drops to one processor core. Switch it off and on to get both back.',
    'New factory sounds, version 31: install them when the editor offers. Until then Monolith D, Silver Box, Expander S and Shush 101 are not counted as factory patches.',
    'Duck is now called Compressor. Every shared link is short now: the site keeps every patch you share.',
  ],
  '1.36': [
    'Sampler, by Jaden Arceneaux: a new module that plays one of up to 8 samples stored on the FM-1, from its start, round its loop while you hold the key, and from its release point when you let go. Make samples in Library › Samples and send them to the FM-1.',
    'A sample can be stored at half rate: twice the seconds in the same space, at a lower quality.',
    'Under Live, picking a preset with another FX drawer sends only the preset: the FM-1 loads it and rebuilds the drawer itself.',
    'Firmware 1.36 sends its preset list at once, even with a full store, and FACTORY RESET now erases your presets too.',
    'The controls sheet and the GUIDE now come with the factory sounds: after the update, install them again when the editor offers it.',
  ],
  '1.35': [
    'On the FM-1, turning PRESET to an FX drawer preset with other effects now swaps the drawer to those effects. While the sequencer plays, the swap fades out and back in on the bar line.',
    'A drawer preset keeps every setting of its effects, and a swap never drops one: an effect that stays keeps its settings, one that comes in takes the preset\'s.',
    'The FM-1 keeps the definitions of your own effects that a preset needs, also after a restart. The Library\'s effects come with the factory sounds.',
    'Factory sounds version 30 carry the boot logo too. An FM-1 without them shows MATRYOSHKA in letters while it starts.',
  ],
  '1.34': [
    'Speak: a new module that says what you type, with the klatt voice on the Voices shelf. A patch with a Speak needs firmware 1.34 on the FM-1; every other patch still syncs with 1.33.',
    'Presets glide into place instead of clicking, on the FM-1 and in the editor (under Live too), and a preset on the FM-1 can hold up to 351 values with its pattern.',
    'SAVE on the FM-1 keeps your changes as presets, and the FM-1 names a sound by its presets: VELOUR BASS* while you have changed it.',
    'A palette entry keeps its patch\'s tempo (HOME + a black key held). Mute and solo a drum kit\'s rows: SEQ held + a black key mutes, + a white key solos.',
    'Factory sounds version 29 for firmware 1.34: Cassia 1 gets Duck and drawer Drives a dc row, both off. Patches load faster.',
  ],
  '1.33': [
    'Update your FM-1 to firmware 1.33 before you sync it with this editor: install it from Install firmware. Until then the editor says "update it to sync".',
    'Sidechain across two FM-1s: ARP on a drum kit switches SC OUT on, and Duck in an instrument\'s FX drawer ducks it on every kick (factory sounds version 28).',
    'Dilla mode: record with QUANTIZE OFF, then FEEL, a late snare row and HUMAN. Flams in Steps, and the 909 Kit refitted around them.',
    'On the FM-1\'s SEQ page: K1–K4 set length, rate, swing and gate; SEQ + a white key solos; hold PLAY and tap GLO for the tempo; SEQ + ALGO shifts the pattern. Turn knobs while REC records to lock steps live. Tie a note round the loop onto its own step and it drones, on the piano roll too.',
    'Every cable can have its own gain and offset, a Wavetable can play your own frames, and saving under a name in use replaces it, with Undo.',
  ],
  '1.32': [
    'Meridian 8 has the Landscape NOON\'s patch points: cable an LFO into odd cv or a Steps track\'s trig into a gate (factory sounds version 27).',
    'Every jack sits on its card\'s edge, however many: inputs on the left, outputs on the right and along the bottom. Zoomed out to the sliders level, cards show only their wired jacks.',
    'MPE is OFF, AUTO or ON (GLO > MIDI > NOTES > MPE EXP on the FM-1): AUTO turns it on when your controller announces MPE. Poly aftertouch now plays each key\'s voice.',
    'Fixed on the FM-1: the crackle while a Drive\'s SYM is up. MASTER now holds steady at rest and changes smoothly when you turn it.',
    'Cable a Voicing into a plain patch and the editor makes the voices for you, with Undo.',
  ],
  '1.31': [
    'Update your FM-1 to firmware 1.31 before you sync it with this editor: install it from Install firmware. Until then the editor says "update it to sync".',
    'Oracle V, Cassia 1, Silver Box and Algo Four now follow how hard you play (factory sounds version 26); Velocity to level makes every patch follow it, off as made.',
    'Zoom far out: cards keep their controls, then show their names, then each assembly as a block. Zooming and playing big patches is faster.',
    'New: the Stereo utility module, Widen in Consolidate, and MPE (experimental, off by default).',
  ],
  '1.30': [
    'Update your FM-1 to firmware 1.30 before you sync it with this editor: install it from Install firmware. Until then the editor says "update it to sync".',
    'New: the DX7 module. Import a DX7 SysEx bank onto its card, or try our own voices and the DX7 Piano example; on the FM-1, K1 on its operator page picks the operator.',
    'Black keys 1 to 11 play drum sounds: Verona Drum 1\'s hi-hats are on keys 9 and 10.',
    'Tidy lays a patch out along its signal, and Consolidate turns extra palette patches into presets.',
  ],
  '1.29': [
    'Update your FM-1 to firmware 1.29 before you sync it with this editor: install it from Install firmware. Until then the editor says "update it to sync".',
    'Any sound can be the carrier in an FM patch: cable a modulator into the Freq shifter\'s new pm input, with shift at 0 Hz. Try the new Library voice wavetable fm.',
    'An effect\'s page on the FM-1 says NAME OFF in its header while the effect is off.',
  ],
  '1.28': [
    'Update your FM-1 to firmware 1.28 before you sync it with this editor: install it from Install firmware. Until then the editor says "update it to sync".',
    'Inversion keys on the Harmonizer: turn on its inversion keys row (INVKEYS on the FM-1) and the three highest keys, F, F♯ and G, choose the 1st, 2nd and 3rd inversion of the chord.',
    'SEL on the FM-1 switches an effect on the canvas on and off, as it does for an effect in an FX drawer.',
  ],
  '1.27': [
    'Update your FM-1 to firmware 1.27 before you sync it with this editor: install it from Install firmware. Until then the editor says "update it to sync".',
    'Stereo modules: the ST button on a Filter, VCA, Mixer, Drive, Compressor and other in-line modules plays left and right with one set of knobs. The Delay, Reverb and Chorus take a right input r.',
    'A patch can have up to 254 modules on the FM-1, and a pattern up to 256 notes. Pattern 1 goes to the pattern store when the patch runs out of room.',
    'The 909 Kit has an FX drawer with Drive and Reverb, off: the FX button opens them.',
    'P-lock paging: hold a step on the drum grid and turn ALGO to see the device\'s real pages; let go to return to the grid.',
  ],
  '1.26': [
    'The palette: up to 8 sounds to switch between on the FM-1. Hold HOME and hold a black key for a second to save the sound playing there; hold HOME and tap it to switch, on the next bar line while playing, with a short fade. The editor shows the 8 chips at the bottom of Sound design; drag patches onto them.',
    'Patterns 2 to 64 live in the FM-1\'s pattern store, so a patch no longer fills up with patterns. SEQ + SEL on the SEQ page lists the stored patterns to load one. The bank has 48 slots.',
    'Double a pattern: hold SEQ and press OCT+ on the FM-1, or press ×2 on a Steps card.',
    'The 808 Kit and the 909 Kit are one card and one device, with their sequencer inside. A row a cable sets now says SET BY on the FM-1.',
    'Install firmware 1.26 from Install firmware: it checks your bank first, installs the screen font right after the firmware, and warns before you go back to older firmware, with a backup of your bank.',
  ],
  '1.3': [
    'A big UI overhaul on the FM-1: paging is 6x faster, knobs answer 29x faster, and the header always shows your patch, device and page. Install the new firmware from Get started → Install firmware.',
    'Sandbox mode: a patch too big for the FM-1 plays here with no limits, and your FM-1 becomes its controller.',
    'XL patches: browser-only versions of the factory patches modeled on synths too big for the FM-1, faithful to the original architecture. In Open, each sits right under its FM-1 version.',
    'Community patches have their own section in LIBRARY.',
    'MIDI clock out (FM-1 & MIDI) keeps several FM-1s in time.',
  ],
  '1.2': [
    'One switch at the top: PATCH | EMU | LIBRARY. EMU is the FM-1 view, renamed; installing firmware is under Get started → Install firmware.',
    'LIBRARY manages what is stored: your patches, assemblies and presets, in this browser and on the FM-1, side by side. Open a patch with Open in the PATCH panel.',
    'Sequencing on the FM-1: drums on the black keys, an 8 × 16 drum grid and a piano roll on the SEQ page (SEL + a key picks the pitch); hold SEQ and press REC twice to clear a track.',
    'Every melodic factory patch has an arpeggiator (ARP) and an empty PATTERN track to fill; a new factory patch, <7PH (909 drums and an acid bass), and the first community patch, Lire + Elvira.',
    'New FM-1 firmware: quick SELECT and ALGO cards, a battery mark, and no key press lost while the screen draws. Install it from Get started; FACTORY RESET brings the new factory patches.',
  ],
};

/** "1.2" of "1.2.0" or "1.2.0-dev" */
export const minorOf = (v: string): string => v.split('-')[0].split('.').slice(0, 2).join('.');

const older = (a: string, b: string): boolean => {
  const [a1, a2] = minorOf(a).split('.').map(Number), [b1, b2] = minorOf(b).split('.').map(Number);
  return a1 !== b1 ? a1 < b1 : a2 < b2;
};

/** this version's release notes; a dev build has none yet, so the changelog on main */
export function notesUrl(v: string = version): string {
  return v.endsWith('-dev') ? `${REPO}/blob/main/CHANGELOG.md` : `${REPO}/releases/tag/v${v}`;
}

/** whether to show the card: someone who used the app before, last saw an older minor version (or none recorded:
 * versions before 1.2 kept no record), and this version has highlights */
export function shouldShow(seen: string | null, current: string, returning: boolean): boolean {
  if (!returning || !HIGHLIGHTS[minorOf(current)]) return false;
  return seen === null || older(seen, current);
}

/** read before the app writes anything, so a first visit is told apart from a returning one */
const RETURNING = ((): boolean => {
  try { return USED.some((k) => localStorage.getItem(k) !== null); } catch { return false; }
})();

/** shows the card if it is due, and records this version as seen either way; true if it showed */
export function whatsNew(): boolean {
  let seen: string | null = null;
  try {
    seen = localStorage.getItem(SEEN);
    localStorage.setItem(SEEN, version);
  } catch { return false; /* storage blocked: it could never be dismissed for good */ }
  if (!shouldShow(seen, version, RETURNING)) return false;
  const card = document.createElement('section');
  card.className = 'tutorial-offer spanel whats-new';
  card.setAttribute('role', 'dialog');
  card.setAttribute('aria-labelledby', 'whats-new-title');
  const items = HIGHLIGHTS[minorOf(version)].map((t) => `<li>${t.replace(/&/g, '&amp;').replace(/</g, '&lt;')}</li>`).join('');
  card.innerHTML = `<div class="shead"><span class="mtag mod">NEW</span><span class="stitle" id="whats-new-title">Matryoshka ${minorOf(version)}: what’s new</span></div>
    <div class="tutorial-body"><ul>${items}</ul>
    <div class="tour-actions"><button type="button" class="primary">Got it</button><a class="btn" href="${notesUrl()}" target="_blank" rel="noopener">All changes ↗</a></div></div>`;
  const close = (): void => card.remove();
  card.querySelector('button')!.onclick = close;
  document.body.append(card);
  layers.raise({ isOpen: () => card.isConnected, close, once: true });   // (Escape closes it: escape.ts)
  card.querySelector('button')!.focus();
  return true;
}
