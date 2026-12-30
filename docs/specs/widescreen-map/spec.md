# Spec: map on the whole screen (widescreen)

Status: approved (2026-12-30, by the owner). Plan: [plan.md](plan.md). Index: [specifications](../README.md).

## Problem

A match is shown as a 640×448 picture in the middle of a 16:9 screen, about 900 of 1280 pixels wide, with black bars.
The owner wants the map to fill the screen.

## Requirements

1. The map covers the whole screen. It shows more terrain; it is never stretched.
2. The resource bar and the command panel keep today's size and position, centred over the map, with the map visible on
   both sides.
3. Units and buildings keep today's size by default.
4. The pointer reaches every part of the screen. A click on a panel goes to the panel; a click anywhere else goes to the
   map under the pointer. The view scrolls at the real edges of the screen.
5. Menus and full-screen dialogs look as they do today, with black sides.
6. `map_view.ini` selects the mode: `wide`, or `legacy` for today's picture. `wide` becomes the default only after the
   console acceptance below.
7. If the wide view cannot be set up or the map pass is not recognised, today's picture is shown and the log says why.
8. A wider zoom (`zoom=far`, smaller units, 1280×720 map pixels) is a later delivery with its own acceptance.

## Acceptance criteria

- The central 640×448 area is identical to today's picture for the same recorded commands.
- PC: units can be selected and ordered in the centre and on both sides; panels, minimap, scrolling at the four edges,
  dialogs, leaving a match and starting another one work.
- Switch hardware: at least 25 new guest frames per second for 60 s with the town on screen and a building selected, in
  handheld and docked mode. Emulator runs do not count for speed.

## Edge cases

Switching between handheld and docked during a match; a match started after another; the map corner in view; a panel
drag that ends over the map and the reverse; a screen that is not 16:9; an invalid `map_view.ini`.

## Out of scope

HD sprites, moving the panels to the corners, terrain composed on the GPU.
