# Spec: matches on a local network

Status: draft (2026-12-30), waiting for the owner's approval; no code before that. Index: [specifications](../README.md).

## Problem

The owner wants to play Age of Empires II between two devices on the same local network: Switch against Switch, and
phone against Switch. On the Switch the network part of the port is empty on purpose (`NullTransportFactory`). The
Android app has no network permission, so the system refuses its sockets. No match can start on either.

## What the game already does

- The PS2 game has a two-console mode over an i.LINK cable, reached from Multiplayer in the main menu. Its lobby for
  Konami's internet service is separate, not needed, and stays out.
- There is no server and no address to type. A console that opens Multiplayer looks for a host by broadcast and joins
  it; if it finds none, it becomes the host. The room has two places.
- The port answers the game's seven socket calls and carries its 492-byte packets over UDP
  ([socket contract](../../sot/ilink-socket-wrapper-spec.md)). The PC has a UDP backend.
- Both sides exchange orders and compute the match themselves (lockstep). The game holds texts for a match that went out
  of sync and for a dropped player. Only the connection error below has been seen in the port.

**Observed on 2026-12-30:** two copies on one PC found each other, entered one room, started a match, and each side gave
orders to its own colour. The match ran for about ten minutes without a sync message. When one copy was closed, the
other showed "A connection error has occurred. Quit current game." between 25 and 85 seconds later. This
proves the path on one machine for ten minutes, not a long match, a real network, different processors, or the Switch.

## Requirements

1. Two Switch consoles, or a phone and a Switch, on the same Wi-Fi router find each other from the
   Multiplayer menu, without typing an address.
2. The match runs with the game's own rules and screens, for two players.
3. If one console is slow for a moment, the other waits and the match goes on.
4. If one device leaves, sleeps, closes the game or loses Wi-Fi, the other gets a message and can return to the menu.
5. If the two sides compute different results, the game says so and ends the match in an orderly way.
6. Devices with different game versions or game data do not start a match together, and the screen or the log says why. The
   check compares the version and the data, not the program file, because phone and Switch have different programs.
7. Without a network, the rest of the game works as today, and Multiplayer does not freeze.
8. On the phone: the app asks only for the network permissions it needs; broadcast reaches it on Wi-Fi; the screen stays
   on during a match. If the player leaves the app, requirement 4 applies to the other side.
9. The game text about the i.LINK connector speaks of the local network instead, in every language of the disc.
10. Packets from other devices on the network cannot crash the game or change its memory outside the packet buffer.

## Acceptance criteria

- Two PC copies: a 30-minute match with orders on both sides and no sync error; the state of both sides is equal when
  compared at the same game turn, not only on screenshots.
- The same with added delay, lost, repeated and reordered packets, at levels measured on the owner's Wi-Fi.
- PC against Switch: a 30-minute match, no sync error. This is a test of different processors, not a supported way to play.
- Phone against Switch: a 30-minute match with each side as host once, no sync error. Leaving the app, turning the screen
  off and turning Wi-Fi off on the phone each give a message on the Switch, and the reverse.
- Switch against Switch: a 30-minute match, no sync error, at least 25 new guest frames per second on both consoles.
- Closing one side gives a message on the other within a time fixed in the plan, after measuring the original timeout.
- Unit tests cover the Switch socket layer, a refused socket, damaged packets, and the build check.

## Test order

1. Two copies on the PC, then the same with a bad network simulated.
2. Emulator against the console. First check whether the emulator passes broadcast to the local network; if not, skip it.
3. PC against Switch.
4. Phone against Switch.
5. Two Switch consoles. The owner has the second one. No emulator result replaces this step.

## Risks

- Arithmetic: the PC and the Switch have different processors. A difference in rounding would break the match slowly.
  Two Switches with the same build do not have this risk between them. The
  phone and the Switch are both ARM, but are built by different compilers.
- The game expects a cable, which loses almost nothing. Wi-Fi loses and delays packets; how the game recovers has to be
  measured before anything is added.
- Some routers block broadcast between Wi-Fi devices ("client isolation"). The log must make this visible.
- Android can drop broadcast packets on Wi-Fi to save power, unless the app holds a multicast lock. To be measured.

## Edge cases

Both consoles open Multiplayer at the same moment and both become hosts (seen on the PC); the host leaves the room; a
third console on the same network; a second match after the first; docked and handheld together.

## Out of scope

Internet play; more than two players; PC as a supported side; the
original PS2, PC or HD games as the other side; direct console-to-console
wireless without a router (a different system service, with its own study); saving a network match to continue later.

## Decisions of the owner (2026-12-30)

Two players are enough. The same Wi-Fi router is enough. The phone must also play. A second console is available for the
last test. The i.LINK text changes to the local network.
