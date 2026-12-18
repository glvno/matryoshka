# SPDX-License-Identifier: GPL-3.0-only
"""The naive-owner goals (D-134): what the owner is told, and the FM-1 it starts on. A goal starts at power-on (the
quick start card showing) or on a prepared FM-1: a prefix of actions replayed from power-on before the owner's first one
(the owner never sees them, only the screen they leave). grade.py checks each goal; run.py starts a session with one.
Each goal is written for one controls layout (#552): its prefix, and selftest.py's routes, are that layout's gestures.
The simulator starts in MODERN; a goal written for LEGACY (every goal before the MODERN study, 2026-12-18) runs on
LEGACY's controls (fm1_sim's FM1_SIM_LAYOUT=legacy, use_layout) with LEGACY's printed sheet (manual-legacy.md).
  tools/fm1_sim/goals.py [GOAL]   lists the goals, or prints one goal's text and prefix"""
import json, os, sys

WHITE = [1, 3, 5, 7, 8, 10, 12, 13, 15, 17, 19, 20, 22, 24, 25, 27]   # the keys of white key 1..16 (a drum grid's steps)
BLACK = [2, 4, 6, 9, 11, 14, 16, 18, 21, 23, 26]                     # the keys of black key 1..11 (a drum grid's rows)


def tap(k):
    return ["keydown %d" % k, "keyup %d" % k]


def row(r):                     # a drum grid's row r (1..11): its black key
    return tap(BLACK[r - 1])


def steps(ss):                  # the selected row's hits on steps ss (1..16) switched: their white keys
    return [a for s in ss for a in tap(WHITE[s - 1])]


def seqheld(acts):
    return ["down SEQ"] + acts + ["up SEQ"]


def held_step(s, acts):         # white key s held while acts
    return ["keydown %d" % WHITE[s - 1]] + acts + ["keyup %d" % WHITE[s - 1]]


def chord(keys, hold):          # keys pressed together, held hold ms
    ks = ",".join(map(str, keys))
    return ["keysdown " + ks, "wait %d" % hold, "keysup " + ks]


def step_entry(seq):            # step record: a key per step, None a rest
    return [a for k in seq for a in (["press LFO"] if k is None else tap(k))]


# ---- the prepared FM-1s
KIT909 = ["press HOME", "down HOME", "turn PRESET 17", "up HOME", "press SEQ"]   # the 909 KIT's drum grid, empty
HOUSE1 = KIT909 + row(1) + steps([1, 5, 9, 13]) + row(3) + steps([5, 13]) + row(4) + steps([3, 7, 11, 15])
HOUSE = HOUSE1 + ["press PLAY"]                   # a one-bar house beat (KICK, CLAP, CL HAT), playing
GROOVES = (HOUSE1 + seqheld(["press SAVE"]) + row(5) + steps([3, 7, 11, 15]) + row(2) + steps([8, 14, 16])   # P2 busier
           + ["turn PRESET -1"] + seqheld(["press SAVE"])                                                      # P3 ...
           + row(1) + steps([1, 5, 9, 13]) + row(4) + steps([3, 7, 11, 15]) + row(7) + steps([4, 8, 12, 16])    # ... a break
           + ["turn PRESET -2"])                  # P1 the main beat, P2 busier, P3 the break; stopped, P1 selected
SONG_PLAYING = (GROOVES + ["press SEL", "turn K1 1", "turn K1 2",                  # entry 1: P3 (the intro)
                           "turn SELECT 1", "turn K1 1", "turn K3 2",            # entry 2: P1 x4 (the verse)
                           "turn SELECT 1", "turn K1 1", "turn K1 1",            # entry 3: P2 (the chorus)
                           "turn SELECT 1", "turn K1 1",                         # entry 4: P1 (the outro)
                           "turn SELECT -3", "turn K4 1", "press PLAY"])          # the song on, from the intro
ODD = (KIT909 + row(1) + steps([1, 4, 7, 10]) + row(3) + steps([7]) + row(4) + steps([3, 6, 9, 12])
       + ["turn K1 -4", "press PLAY"])            # a 12-step (three-beat) groove, playing
GOOD_RIFF = [8, None, 8, None, 11, None, 13, None, 15, None, 13, None, 11, None, 8, None]   # C C Eb F G F Eb C
RIFF = ["press HOME", "press SEQ", "press REC"] + step_entry(GOOD_RIFF) + ["press REC"]       # MONOLITH D, stopped
WRONG = ["press HOME", "press SEQ", "press REC"] + step_entry(GOOD_RIFF[:8] + [16] + GOOD_RIFF[9:]) + ["press REC", "press PLAY"]
MESS = (RIFF + ["press PLAY", "wait 300", "press REC", "wait 170"] + chord([20], 90) + ["wait 140"] + chord([24], 60)
        + ["wait 400"] + chord([21, 25], 150) + ["wait 260"] + chord([27], 80) + ["wait 120"] + chord([19], 100)
        + ["press REC"])                          # the riff and a messy live overdub on it, playing
CHORDS = [[8, 12, 15], [5, 8, 12], [13, 17, 20], [3, 7, 10]]   # C, Am, F, G
SLOPPY = (["press HOME", "press GLO", "turn ALGO 1", "turn K1 2", "press SEQ", "press PLAY", "press REC"]   # QUANTIZE OFF
          + [a for c, w in zip(CHORDS, [1770, 120, 250, 130]) for a in ["wait %d" % w] + chord(c, 200)]
          + ["press REC"])                        # the four chords recorded live, each off the beat, playing

# ---- MODERN's prepared FM-1s (its gestures: ENV held + PRESET the patches, D-1914)
KIT909_M = ["press HOME", "down ENV", "turn PRESET 17", "up ENV", "wait 1500"]   # the 909 KIT's first device page, its sequencer empty
HOUSE16_M = (KIT909_M + ["press SEQ"] + row(1) + steps([1, 5, 9, 13]) + row(3) + steps([5, 13]) + row(4) + steps(range(1, 17))
             + ["press PLAY"])                    # a one-bar house beat (KICK, CLAP, CL HAT on every 16th), straight, playing, on STEPS

PREFIXES = {"power-on": [], "909-empty": KIT909, "house": HOUSE, "grooves": GROOVES, "song": SONG_PLAYING, "odd": ODD,
            "riff": RIFF, "wrong-note": WRONG, "mess": MESS, "sloppy": SLOPPY,
            "909-device-m": KIT909_M, "house16-m": HOUSE16_M}

ON = "The FM-1 has just been switched on. "
GOALS = {
    # (the goals from before the sequencer work: patch, preset, layer, tempo, rowboat)
    "patch": {"start": "power-on", "level": "easy", "text": ON + "Your goal: switch to a different patch and get back to playing it."},
    "preset": {"start": "power-on", "level": "easy", "text": ON + "Your goal: load a different preset (a stored sound) for one of the patch's devices."},
    "layer": {"start": "power-on", "level": "medium", "text": ON + "Your goal: make the keys play two different sounds at once, layered."},
    "tempo": {"start": "power-on", "level": "easy", "text": ON + "Your goal: set the tempo to exactly 100 BPM."},
    "rowboat": {"start": "power-on", "level": "hard", "text": ON + "Your goal: make the FM-1's sequencer play the tune of 'Row, Row, Row Your Boat' (at least its first line) by itself."},
    # (the sequencer goals, 2026-12-12: what a musician would set out to do)
    "beat": {"start": "power-on", "level": "easy", "title": "A first beat",
             "text": ON + "Find a drum kit and make a basic rock beat: kick drum on beats 1 and 3, snare on 2 and 4, and closed hi-hats on every eighth note. Leave it playing."},
    "house": {"start": "909-empty", "level": "hard", "title": "A four-bar house groove",
              "text": "The FM-1 is on with the 909 KIT loaded, its sequencer empty. Make a four-bar house groove: a kick on every beat, a clap on 2 and 4, off-beat hi-hats with a bit of shuffle, and a fill in the last bar. Leave it playing."},
    "rolls": {"start": "house", "level": "medium", "title": "Shuffle and a hi-hat roll",
              "text": "A one-bar house beat is playing on the FM-1's 909 KIT. Give it a lazy shuffle, and make the hi-hat stutter (a quick roll of repeated hits) just before the beat comes round again. Keep the kick and the clap as they are."},
    "jam": {"start": "house", "level": "medium", "title": "Jam between two grooves",
            "text": "A one-bar house beat is playing on the FM-1's 909 KIT. Make a second, busier version of it, then switch back and forth between the two a few times while it plays. Never stop the music."},
    "fill": {"start": "house", "level": "hard", "title": "A fill, hands off",
             "text": "A one-bar house beat is playing on the FM-1's 909 KIT. At the end of a phrase, drop in a drum fill just once, then take your hands off the FM-1 and let the normal beat come back by itself."},
    "arrange": {"start": "grooves", "level": "medium", "title": "Arrange a song",
                "text": "On the FM-1's 909 KIT you have made three grooves: pattern 1 is the main beat, pattern 2 a busier one and pattern 3 a stripped-down break. Arrange them into a song: the break as an intro, the main beat twice, the busier beat, the break again, then the main beat to finish. Play the song from the top."},
    "skip": {"start": "song", "level": "hard", "title": "Skip to the chorus",
             "text": "Your song is playing on the FM-1's 909 KIT, from its intro (a break). After the intro the verse (the main beat) plays four times, then the chorus (the busier beat, pattern 2). The room wants the chorus now: make it come in next, skipping the verse, without stopping the music."},
    "fixnote": {"start": "wrong-note", "level": "hard", "title": "Fix one wrong note",
                "text": "Your bassline is playing on the FM-1's synth sound (MONOLITH D). One note is wrong: the fifth note, on beat 3, should be a G, not a G sharp. Fix that note and keep everything else exactly as it is."},
    "tighten": {"start": "sloppy", "level": "hard", "title": "Tighten a sloppy chord part",
                "text": "You played a four-chord part live on the FM-1's synth sound (MONOLITH D), and it is looping now. The chords are right, but your timing was sloppy. Tighten it up so each chord lands right on a beat, keeping the same chords in the same order."},
    "octave": {"start": "power-on", "level": "medium", "title": "A melody and an octave line",
               "text": ON + "On its synth sound, make a melody of eight notes that loops, then add a second line an octave above it, playing along with it note for note. Leave it playing."},
    "overdub": {"start": "mess", "level": "hard", "title": "Lose a bad overdub",
                "text": "Your bassline is looping on the FM-1's synth sound (MONOLITH D). You just overdubbed a melody on top of it and the take came out a mess. Get rid of what you just played, keep the bassline exactly as it was, then record a cleaner overdub of at least four notes over it."},
    "countin": {"start": "power-on", "level": "medium", "title": "Counted in from silence",
                "text": ON + "Record a short melody of at least four notes by playing it live on the keys, in time, not note by note. You want a click to count you in from silence, so your first note lands right on the downbeat."},
    "chorus": {"start": "riff", "level": "hard", "title": "A swung chorus",
               "text": "Your synth riff on the FM-1 (MONOLITH D) is the verse. Make a chorus that is the same riff with a lazy swing, keep the verse itself straight, and set them up to play verse, verse, chorus, over and over. Start it playing."},
    "keepsafe": {"start": "odd", "level": "hard", "title": "Keep a groove safe, go wild, get it back",
                 "text": "A groove is playing on the FM-1's 909 KIT. It loops every three beats and it is just right. Keep it safe somewhere, then go wild changing the beat however you like, and finally bring the original back exactly as it was, still looping every three beats."},
    "breakdown": {"start": "house", "level": "medium", "title": "A breakdown",
                  "text": "A one-bar house beat is playing on the FM-1's 909 KIT. For a breakdown, drop the kick and the hi-hats out so only the clap plays for a bar or two, then bring everything back in, without stopping or changing the beat itself."},
    # (the MODERN study, 2026-12-18: what is new in MODERN, as a new owner would try it)
    "twobeats": {"start": "909-device-m", "level": "medium", "layout": "modern", "title": "Two beats, switched",
                 "text": "The FM-1 is on with its 909 KIT drum sound loaded, and its sequencer is empty. Make a short beat on the drums (at least a kick and a snare or clap), then make a second, different beat as another pattern, keeping the first one. Then, while the music plays, switch from one beat to the other and back again. Leave it playing."},
    "hatsout": {"start": "house16-m", "level": "medium", "layout": "modern", "title": "Shuffle, and the hats out for a bit",
                "text": "A one-bar house beat is playing on the FM-1's 909 KIT: a kick on every beat, a clap on 2 and 4, and closed hi-hats on every 16th note. Give it a lazy shuffle. Then, for a breakdown, drop just the hi-hats out for a bar or two and bring them back, keeping the shuffle. Never stop the music, and keep the beat's steps as they are."},
}
LAYOUT = "legacy"               # a goal's layout when it names none (the goals from before the MODERN study)
ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))


def layout(goal):
    """The controls layout a goal is written for: modern or legacy"""
    return GOALS[goal].get("layout", LAYOUT)


def use_layout(goal):
    """This process and the simulators it starts on the goal's layout (fm1_sim reads FM1_SIM_LAYOUT; MODERN unset)"""
    os.environ["FM1_SIM_LAYOUT"] = layout(goal)


def manual_path():
    """The printed controls sheet of the layout in use (build.sh makes both)"""
    return os.path.join(ROOT, "build", "fm1_sim", "manual-legacy.md" if os.environ.get("FM1_SIM_LAYOUT") == "legacy" else "manual.md")


def prefix(goal):
    return PREFIXES[GOALS[goal]["start"]]


if __name__ == "__main__":
    if len(sys.argv) > 1:
        g = GOALS[sys.argv[1]]
        print(json.dumps({"text": g["text"], "start": g["start"], "prefix": prefix(sys.argv[1])}, indent=1))
    else:
        for k, g in GOALS.items():
            print("%-10s %-7s %-10s %s" % (k, g["level"], g["start"], g["text"]))
