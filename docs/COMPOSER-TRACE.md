# Composer trace (COMPOSERLOG=)

An opt-in record of what the message composer (texteditor.gadget) reports
while you type, for a machine where the caret and the edits do not agree
(the caret drawn on one line while typing goes into another, a click that
puts the caret where you clicked but the next characters elsewhere, Up or
Down landing in another part of the text).

It is off unless you start AmiCrab with it. It writes **numbers only**:
never the text of your message, never a key you pressed, never a character.

## Starting it

From a Shell, in the AmiCrab drawer:

    AmiCrab COMPOSERLOG=RAM:composer-trace

Use the composer as usual until the problem shows, then quit AmiCrab (or
just copy the file while it runs; every record is written at once). The
file stays in RAM: until you copy it or reboot. Starting AmiCrab again with
the same path replaces the file.

Without the argument nothing is recorded and nothing changes.

## What a record holds

Every line starts with the time in ticks (1/50 s since the start of the
day, AmigaDOS DateStamp), then the event:

| Event | Meaning |
|---|---|
| `start app=0.9.34 gadget=47.69 font=13 box=465x73` | once: AmiCrab version, the loaded texteditor.gadget version, the screen font's height, the composer's size in pixels |
| `notify x=.. y=.. first=.. entries=.. visible=..` | the gadget announced a change of its own view; fields it did not announce are `-` |
| `look x=.. y=.. first=.. entries=.. visible=..` | AmiCrab read the gadget's view (written only when it changed) |
| `resync-before …`, `resync-after …` | AmiCrab realigned the composer after lines were removed under a scrolled view, or when the gadget left its first line past the end (view before and after) |
| `fix-before …`, `fix-after …` | the gadget kept a first line past the end even after the realignment; AmiCrab moved it back (before and after) |
| `activate <x> <y>` | the click that made the composer active, in pixels inside the composer |
| `press <x> <y>`, `release <x> <y>` | the left button inside the composer while it was not the active gadget (clicks inside the active composer go to the gadget only; their effect shows in the next `notify`) |

The view fields, as texteditor.gadget names them:

- `x`: GA_TEXTEDITOR_CursorX, the cursor's column (characters) in its paragraph
- `y`: GA_TEXTEDITOR_CursorY, the cursor's paragraph (0 = the first)
- `first`: GA_TEXTEDITOR_Prop_First, the first shown line (wrapped lines)
- `entries`: GA_TEXTEDITOR_Prop_Entries, the number of lines
- `visible`: GA_TEXTEDITOR_Prop_Visible, the number of lines that fit

Column and paragraph numbers say where the cursor is, not what is written
there; the line count grows with the length of the text. If even that is
too much for a message you write, use the trace with a test text.

## Cost

One short line per change of the composer's view (about one per key while
typing), written and flushed at once. Nothing else changes in the program.
