# Button pictures of the device in use

Status: draft, waiting for the owner's approval. No code before that. Order: after saving, LAN play and widescreen.

## What and why

The game shows PlayStation buttons in hints, the tutorial and the controller screen. On a Switch the player must translate
"✕" into "B". The game should show the buttons of the device: Switch buttons on the console and touch or controller
hints on the phone.

## Where the PlayStation buttons are

Found on 2026-12-30 with `python3 tools/contact_sheet_ps2_art.py` in the picture archives of `ALL_DATA.BIN`. The numbers
from 56000 on do not exist in the PC game; Konami added them.

| Picture | Frames | Size (px) | Content |
|---|---:|---|---|
| 56264 | 4 | 20×21 | circle, square, triangle, cross on a light disc |
| 56277, frames 0–3 | 4 | 20×21 | the same four on a dark disc |
| 56277, frame 5 | 1 | about 42×42 | highlighted "L2" button of the match panel |
| 56263 | 13 | up to 52×53 | parts of the controller drawing: pad, four symbols, START, SELECT, shoulders, sticks |
| 56275 | 11 | from 26×26 | the same parts with a yellow glow |
| 56262 | 12 | 256×168 | the controller, turning to show the shoulder buttons |
| 56283 | 2 | 256×168 | the controller, front and top |
| 56268 | 1 | 640×448 | background of the controls screen, with controller and mouse |
| 56011, 56259 | 1 each | 72×26 | "Y, mouse button" and "triangle, mouse button" |

That is 50 pictures. Ten are symbols (56264, the first four of 56277, 56011, 56259), one is the highlighted L2, and 39
belong to the controller drawings.

**Texts.** A symbol inside a sentence is a three-byte code (`11 NN 11`, NN = 03 to 06), not a picture in the sentence. The
English program has 127 of them: 83 with 03, 41 with 04 (the cross), 2 with 05, 1 with 06. Other texts name the buttons in
words: L1, R1, START (11 each), L2 (4), R2 (3), L3, R3, SELECT (2 each), and "DUALSHOCK" once. The other four languages
were not counted.

**Not found yet:** the "L2" of the match panel without highlight, and where the text code gets its symbol. The font is a
likely place. Pictures of kind 2 and the data between the archives are not decoded.

## Proposed behavior

1. Switch: each symbol shows the button that already does the same thing, so no control changes.

   | Game | circle | cross | triangle | square | L1 | R1 | L2 | R2 | START | SELECT | L3 | R3 |
   |---|---|---|---|---|---|---|---|---|---|---|---|---|
   | Switch | A | B | X | Y | L | R | ZL | ZR | + | − | left stick | right stick |

2. Phone: with a Bluetooth controller, the same letters as the Switch. With touch, a hint such as "✕ button to select this
   villager" shows a finger symbol. Touch control itself is a separate subject and is not proven yet.
3. PC: a mouse or key symbol, or the original pictures. To be decided.
4. The original pictures stay available with a setting.

New pictures are drawn for this project (made with Codex, as the owner asked), with the sizes above and the game's
palette. They live beside the game data; `ALL_DATA.BIN` is never changed.

## Acceptance criteria

- On the Switch no PlayStation symbol is visible in a match hint, the tutorial or the controls screen.
- Each picture names the button that performs the action when pressed.
- With the setting for the original pictures, the screen is identical to today's.
- A missing or damaged new picture shows the original one and writes one line to the log.

## Out of scope

Changing which button does what, on-screen touch buttons, translating texts.

## Questions for the owner

1. Replace the controller drawings (39 pictures) with a Switch controller, or only the symbols (10 pictures) first?
   Proposal: symbols first.
2. What should the PC show? Proposal: the original pictures.
