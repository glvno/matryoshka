# Make a controls file for the FM-1

Start with the layout on your FM-1: **LEGACY** or **MODERN**. You can exchange two buttons everywhere, exchange two knobs everywhere, or change a shortcut on one page. The same controls apply to every patch. The piano keys stay where they are.

For example, to make **ALGO** choose the device and **SELECT** choose its page in MODERN, save this as `device-knobs.json`:

```json
{
  "version": 1,
  "base": "modern",
  "shortcuts": ["device-select-algo"]
}
```

Try it on a device page with no buttons held. On the settings menu, the same knobs still do their usual jobs. For LEGACY, change `modern` to `legacy`.

## Try it before you send it

1. Open **Patch actions › FM-1 & MIDI settings › Controls › Custom controls (.json)**. Choose **Save example** for a file you can edit. If you already have custom controls on the FM-1, choose **Read FM-1** and **Save as .json** to keep a copy first.
2. Disconnect the editor from the FM-1. Choose the matching layout for **Emu**, the FM-1 in the browser. Choose **Open file…** and check the list of changes. Opening a file sends nothing.
3. Choose **Preview in Emu**. Try both controls you exchanged, including what happens when you hold and release a button. The editor’s controls strip and help use the original names. Reopen **FM-1 & MIDI settings › Controls** and choose **End preview** to go back.
4. Connect the FM-1. It must run firmware that supports controls files and matches the file’s base. If the editor cannot read the controls, stop. A controls file does not switch the firmware from LEGACY to MODERN or vice versa.
5. Stop playback, release the controls and open your file again. Choose **Send to FM-1…**. Check the device name and changes before confirming. Wait for the editor to read back and verify the saved controls. If the connection drops, use **Read FM-1** before trying again.

**To undo all swaps**, connect the FM-1 and choose **Restore stock…**. You can do this from the editor even if you cannot find a button on the panel. To put back your own earlier controls, open the copy you saved and send it instead.

## Ask a language model to write the file

Copy the instructions below into a large language model (LLM). Add your base layout and the changes you want. Include your current file if you want to keep earlier swaps. Each file replaces the entire set of swaps.

```text
Create one Matryoshka FM-1 controls file. If I did not specify LEGACY or
MODERN, ask which one I use. If a change cannot be expressed below, say
which change is unsupported instead of inventing a field or silently
changing other controls. Otherwise return just one JSON object, without
comments or Markdown. JSON means JavaScript Object Notation.

Required fields: "version": 1 and "base": "legacy" or "modern".
Optional fields: "buttons", "knobs" and "shortcuts". No other fields.
Omitted arrays mean no swaps. Preserve unrelated swaps in any file I give
you. Ask before replacing a swap that conflicts with my request.

"buttons" and "knobs" are arrays of pairs of different names. A pair
exchanges two complete roles, including holds. For example, "buttons":
[["FX","LFO"]] makes the physical FX button act as LFO and vice versa.
Use each name at most once. Never pair a button with a knob.
Buttons: OCT-, OCT+, FX, SEL, ENV, LFO, EDIT, GLO, HOME, SAVE, ARP, SEQ,
PLAY, REC. Knobs: SELECT, ALGO, K1, K2, K3, K4, PRESET. SEL is a button;
SELECT is a knob. Names are case-sensitive.

"shortcuts" is an array of unique strings. Apply these AFTER the whole
role swaps. Each of the following exchanges the SELECT and ALGO roles on
just one page, with no button held and no help or dialog open:
  device-select-algo  device pages
  menu-select-algo    settings menu
  seq-select-algo     sequencer
  song-select-algo    song
A global SELECT/ALGO swap plus a page swap restores the original roles on
that page. Two other shortcuts exchange only the named actions:
  undo-redo           MODERN only: EDIT + OCT- and EDIT + OCT+
  double-halve        LEGACY only: SEQ + OCT- and SEQ + OCT+ on SEQ
No new gestures, timing changes, key remaps, macros or actions are valid.
Check the base, names, pair lengths and duplicates before answering.
```

For example, ask: “I use LEGACY. Exchange FX and LFO everywhere, exchange K1 and K4 everywhere, and reverse the two pattern length shortcuts.” The result should mean the same as:

```json
{
  "version": 1,
  "base": "legacy",
  "buttons": [["FX", "LFO"]],
  "knobs": [["K1", "K4"]],
  "shortcuts": ["double-halve"]
}
```
