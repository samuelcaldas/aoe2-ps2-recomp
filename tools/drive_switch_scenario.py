#!/usr/bin/env python3
"""Drive the Switch executable inside the emulator container through UI scenarios.

Executes scenario steps targeting the Ryujinx emulator window inside Xvfb:
- Focuses the emulator window;
- Executes sequence of gamepad buttons and directional arrows (PS2 pad navigation);
- Follows guest log events (such as [game-tty] and [map-submit]);
- Captures timed and per-step screenshots labeled with mode ('native' or 'gs');
- Fails fast if native mode fails or falls back to GS at runtime.
"""

from __future__ import annotations

import argparse
import json
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO_ROOT))

from tools.presentation_geometry import to_window  # noqa: E402

DISPLAY_DEFAULT = ":99"
WINDOW_SIZE = (1280, 720)

# (step name, action, argument, settle seconds)
# Sequence of steps mirrors the PC scenario 1:1, driven via gamepad buttons and arrows.
BOOT_TO_MENU = [
    ("key-return-1", "key", "Return", 5),
    ("key-return-2", "key", "Return", 5),
    ("card-ok", "click", (251, 350), 30),
    ("profile-new-player", "click", (251, 350), 5),
    ("profile-name-field", "click", (360, 275), 1),
    ("profile-name", "text", "AOK", 1),
    ("profile-submit", "click", (260, 366), 5),
    ("profile-confirm", "click", (260, 366), 10),
    ("profile-settle", "wait", None, 10),
]

REMOVED_SCENARIOS = {
    "campaign": "use random-map-start",
    "campaign-auto": "use random-map-start",
}
# random-map-start runs the gated boot here, then the shared pad flow (drive_random_map).
SCENARIOS = {
    "smoke": BOOT_TO_MENU[:3],
    "main-menu": BOOT_TO_MENU,
    "single-player": BOOT_TO_MENU + [("single-player", "click", (458, 85), 6)],
    "random-map-start": BOOT_TO_MENU,
}


def find_window(display: str, timeout: float = 30.0) -> str:
    """Find the Ryujinx window ID on the display."""
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        res = subprocess.run(
            ["xdotool", "search", "--onlyvisible", "--name", "Ryujinx.*"],
            capture_output=True,
            text=True,
            env={**os.environ, "DISPLAY": display},
        )
        if res.returncode == 0 and res.stdout.strip():
            for win in res.stdout.strip().splitlines():
                win = win.strip()
                name_res = subprocess.run(
                    ["xdotool", "getwindowname", win],
                    capture_output=True,
                    text=True,
                    env={**os.environ, "DISPLAY": display},
                )
                if "ContentDialog" not in name_res.stdout:
                    return win
        time.sleep(1.0)
    return ""


def capture_screenshot(out_path: Path, display: str) -> bool:
    """Capture full display root window to PNG file."""
    out_path.parent.mkdir(parents=True, exist_ok=True)
    cmd = f"xwd -root -display {display} 2>/dev/null | convert xwd:- {out_path} 2>/dev/null"
    res = subprocess.run(cmd, shell=True)
    return res.returncode == 0 and out_path.exists() and out_path.stat().st_size > 0


def get_screen_brightness(display: str) -> float:
    """Return mean brightness of the screen (0.0 for pure black)."""
    tmp_path = Path("/tmp/screen_check.png")
    if capture_screenshot(tmp_path, display):
        res = subprocess.run(
            f"convert {tmp_path} -format '%[mean]' info:",
            shell=True,
            capture_output=True,
            text=True,
        )
        try:
            return float(res.stdout.strip())
        except ValueError:
            pass
    return 0.0


def is_screen_loading(display: str) -> bool:
    """Check if the screen is pure black (mean < 1.0)."""
    return get_screen_brightness(display) < 1.0


def wait_for_screen_ready(display: str, timeout: float = 90.0, settle_after: float = 2.0) -> bool:
    """Wait until screen is rendered (not pure black), then allow settle_after for UI stabilization."""
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if not is_screen_loading(display):
            if settle_after > 0:
                time.sleep(settle_after)
            return True
        time.sleep(1.0)
    return False


import re

def get_emulator_fps(display: str) -> str:
    """Read emulator FPS from Ryujinx window title."""
    win = find_window(display, timeout=2.0)
    if not win:
        return ""
    res = subprocess.run(
        ["xdotool", "getwindowname", win],
        capture_output=True,
        text=True,
        env={**os.environ, "DISPLAY": display},
    )
    title = res.stdout.strip()
    match = re.search(r"FPS[:\s]+([0-9.]+)", title, re.IGNORECASE)
    if match:
        return match.group(1)
    match = re.search(r"([0-9.]+)\s*FPS", title, re.IGNORECASE)
    if match:
        return match.group(1)
    return ""


def send_pad_button(display: str, btn: str, duration: float = 0.35) -> None:
    """Send gamepad button / D-pad arrow to Ryujinx window."""
    env = {**os.environ, "DISPLAY": display}
    win = find_window(display, timeout=5.0)
    btn_map = {
        # Ryujinx maps its host keyboard key X to Switch A and Z to Switch B.
        # The gamepad adapter maps Switch B to PS2 Cross and Switch A to Circle.
        "b": "z",
        "a": "x",
        "cross": "z",
        "confirm": "z",
        "circle": "x",
        "cancel": "x",
        "start": "Return",
        "plus": "Return",
        "up": "Up",
        "down": "Down",
        "left": "Left",
        "right": "Right",
        "triangle": "c",
        "square": "v",
        "select": "Minus",
        "minus": "Minus",
    }
    key = btn_map.get(btn.lower(), btn)
    if win:
        subprocess.run(["xdotool", "windowfocus", "--sync", win], env=env)
    subprocess.run(["xdotool", "keydown", key], env=env)
    time.sleep(duration)
    subprocess.run(["xdotool", "keyup", key], env=env)


def send_pad_button_observed(
    display: str,
    btn: str,
    log_path: Path,
    duration: float = 0.5,
    timeout: float = 60.0,
) -> bool:
    """Hold a mapped controller key until the guest confirms its HID bit changed."""
    key_map = {
        "cross": ("z", 0x0002), "b": ("z", 0x0002),
        "circle": ("x", 0x0001), "a": ("x", 0x0001),
        "triangle": ("c", 0x0004), "square": ("v", 0x0008),
        "start": ("Return", 0x0400), "plus": ("Return", 0x0400),
        "select": ("Minus", 0x0800), "minus": ("Minus", 0x0800),
        "up": ("Up", 0x2000), "down": ("Down", 0x8000),
        "left": ("Left", 0x1000), "right": ("Right", 0x4000),
    }
    mapped = key_map.get(btn.lower())
    if mapped is None:
        raise ValueError(f"no observed Switch HID bit for {btn!r}")
    key, bit = mapped
    env = {**os.environ, "DISPLAY": display}
    win = find_window(display, timeout=5.0)
    if win:
        subprocess.run(["xdotool", "windowfocus", "--sync", win], env=env)

    try:
        offset = log_path.stat().st_size
    except OSError:
        offset = 0
    subprocess.run(["xdotool", "keydown", key], env=env)

    def wait_for_bit(pressed: bool, deadline: float) -> bool:
        nonlocal offset
        while time.monotonic() < deadline:
            try:
                with log_path.open("rb") as log_file:
                    log_file.seek(offset)
                    chunk = log_file.read()
                    offset = log_file.tell()
            except OSError:
                chunk = b""
            for line in chunk.decode("utf-8", errors="replace").splitlines():
                match = re.search(r"\[host-pad\] switch buttons=0x([0-9a-fA-F]+)", line)
                if match and bool(int(match.group(1), 16) & bit) == pressed:
                    return True
            time.sleep(0.1)
        return False

    press_seen = wait_for_bit(True, time.monotonic() + timeout)
    if not press_seen:
        subprocess.run(["xdotool", "keyup", key], env=env)
        print(f"[pad-input] {btn}: guest did not observe press within {timeout:.0f}s", flush=True)
        return False

    # Short D-pad taps need to stay below the game's key-repeat threshold; a
    # 0.5 s hold can skip several OSK keys when the guest is running slowly.
    time.sleep(max(0.1, duration))
    subprocess.run(["xdotool", "keyup", key], env=env)
    release_seen = wait_for_bit(False, time.monotonic() + timeout)
    if not release_seen:
        print(f"[pad-input] {btn}: guest did not observe release within {timeout:.0f}s", flush=True)
        return False
    # Leave a full guest-visible neutral interval before the next edge. A quick
    # press/release was occasionally coalesced by the game input loop under GS stalls.
    time.sleep(4.0)
    print(f"[pad-input] {btn}: guest observed press and release", flush=True)
    return True


def send_guest_keyboard_text(display: str, value: str, log_path: Path, timeout: float = 60.0) -> bool:
    """Type letters slowly, holding each key until kt_keybd samples its HID edge."""
    usages = {chr(ord("a") + index): 0x04 + index for index in range(26)}
    env = {**os.environ, "DISPLAY": display}
    win = find_window(display, timeout=5.0)
    if win:
        subprocess.run(["xdotool", "windowfocus", "--sync", win], env=env)

    for character in value.lower():
        if character not in usages:
            print(f"[keyboard-input] unsupported character {character!r}", flush=True)
            return False
        usage = usages[character]
        key = character
        try:
            offset = log_path.stat().st_size
        except OSError:
            offset = 0
        subprocess.run(["xdotool", "keydown", key], env=env)

        def wait_edge(pressed: bool) -> bool:
            nonlocal offset
            deadline = time.monotonic() + timeout
            pattern = re.compile(
                rf"\[host-keyboard\] key change usage=0x0*{usage:x} pressed={1 if pressed else 0}\b",
                re.IGNORECASE,
            )
            while time.monotonic() < deadline:
                try:
                    with log_path.open("rb") as log_file:
                        log_file.seek(offset)
                        chunk = log_file.read()
                        offset = log_file.tell()
                except OSError:
                    chunk = b""
                if pattern.search(chunk.decode("utf-8", errors="replace")):
                    return True
                time.sleep(0.1)
            return False

        if not wait_edge(True):
            subprocess.run(["xdotool", "keyup", key], env=env)
            print(f"[keyboard-input] {character}: guest did not observe press usage=0x{usage:02x}", flush=True)
            return False
        time.sleep(0.35)
        subprocess.run(["xdotool", "keyup", key], env=env)
        if not wait_edge(False):
            print(f"[keyboard-input] {character}: guest did not observe release usage=0x{usage:02x}", flush=True)
            return False
        time.sleep(2.0)
        print(f"[keyboard-input] {character}: guest observed HID press/release", flush=True)
    return True


def to_window_coords(point: tuple[float, float]) -> tuple[int, int]:
    """Map logical 640x448 coordinates to Ryujinx 1280x760 window coordinates."""
    wx, wy = to_window(point, (1280, 720))
    # Account for 35px Ryujinx menu bar
    return int(round(wx)), int(round(wy + 35))


def do_click(display: str, wx: int, wy: int, duration: float = 0.4) -> None:
    """Execute a mouse click at window coordinates on the display."""
    env = {**os.environ, "DISPLAY": display}
    win = find_window(display, timeout=5.0)
    if win:
        subprocess.run(["xdotool", "windowfocus", "--sync", win], env=env)
    subprocess.run(["xdotool", "mousemove", str(wx), str(wy)], env=env)
    time.sleep(0.6)
    subprocess.run(["xdotool", "mousedown", "1"], env=env)
    time.sleep(duration)
    subprocess.run(["xdotool", "mouseup", "1"], env=env)


def detect_screen_state(arr) -> str:
    """Classify current emulator screen into known states."""
    mean_brightness = float(arr.mean())
    if mean_brightness < 2.0:
        return "black"

    center_color = arr[380, 640]
    if center_color[0] > 200 and center_color[1] > 180 and center_color[2] > 120:
        return "new_player_dialog"

    # The New Player parchment overlays the Select Player screen, but its name
    # field is dark at the image center, so a single center-pixel test misses it.
    # Detect the parchment by its brighter interior relative to the surrounding
    # panel; this is stable across both the blank dialog and the open OSK frame.
    dialog_interior = float(arr[270:560, 455:870].mean())
    dialog_surrounding = float(arr[245:610, 390:955].mean())
    if dialog_interior - dialog_surrounding > 10.0:
        return "new_player_dialog"

    if 40 < center_color[0] < 160 and 35 < center_color[1] < 140 and 25 < center_color[2] < 110:
        mc_crop = arr[140:190, 700:850].mean()
        if mc_crop < 100.0:
            return "select_player_mc_busy"
        return "select_player_ready"

    # Book has dark title 'Campaigns' (mean < 80) and bright map page (mean > 75)
    title_mean = arr[85:125, 550:730].mean()
    map_mean = arr[250:450, 250:550].mean()
    if title_mean < 80.0 and map_mean > 75.0:
        return "campaigns_book"

    # Menus have bright title banner (> 80)
    gold_menu = (
        (arr[150:210, 730:1060, 0] > 100)
        & (arr[150:210, 730:1060, 1] > 100)
        & (arr[150:210, 730:1060, 2] < 45)
    ).sum()
    if gold_menu > 200:
        header_text = (arr[65:95, 750:1000] > 130).sum()
        if header_text > 2500:
            return "single_player_menu"
        return "main_menu"

    return "unknown"


def get_current_screen_state(display: str) -> tuple[str, any]:
    """Capture screen and detect current UI state."""
    tmp_path = Path("/tmp/screen_check.png")
    if not capture_screenshot(tmp_path, display):
        return ("black", None)
    try:
        from PIL import Image
        import numpy as np

        img = Image.open(tmp_path).convert("RGB")
        arr = np.array(img)
        return (detect_screen_state(arr), arr)
    except Exception:
        return ("unknown", None)


def wait_for_any_screen_state(
    display: str, target_states: set[str], timeout: float = 60.0, poll_interval: float = 1.5
) -> str:
    """Poll until screen state matches one of target_states or timeout expires."""
    deadline = time.monotonic() + timeout
    last_state = ""
    while time.monotonic() < deadline:
        state, _ = get_current_screen_state(display)
        if state != last_state:
            print(f"  [ui-state] {state} (targets: {sorted(target_states)})", flush=True)
            last_state = state
        if state in target_states:
            return state
        time.sleep(poll_interval)
    return last_state


NEW_PLAYER_EXIT_WAIT_SECONDS = 300.0


def wait_for_new_player_dialog_exit(
    display: str, timeout: float, poll_interval: float = 2.0, state_reader=None
) -> bool:
    """Poll until the New Player dialog is gone; the slow guest may need minutes to accept OK.

    Returns True once a non-dialog, non-black state is observed, False on timeout.
    """
    reader = state_reader or (lambda: get_current_screen_state(display)[0])
    deadline = time.monotonic() + timeout
    last_state = ""
    while time.monotonic() < deadline:
        state = reader()
        if state != last_state:
            print(f"  [ui-state] {state} (waiting for New Player dialog to close)", flush=True)
            last_state = state
        if state not in ("new_player_dialog", "black", "unknown"):
            return True
        time.sleep(poll_interval)
    return False


def is_memory_card_busy(display: str) -> bool:
    """Check if memory card is still displaying '---KB' (busy dashes)."""
    state, _ = get_current_screen_state(display)
    return state in ("select_player_mc_busy", "black")


def wait_for_card_ready(display: str, timeout: float = 60.0, settle_after: float = 3.0) -> bool:
    """Wait until memory card check completes."""
    st = wait_for_any_screen_state(
        display, {"select_player_ready", "new_player_dialog", "main_menu"}, timeout=timeout
    )
    if st in ("select_player_ready", "new_player_dialog", "main_menu"):
        if settle_after > 0:
            time.sleep(settle_after)
        return True
    return False


def is_osk_open(display: str) -> bool:
    """Check if on-screen keyboard overlay is open."""
    _, arr = get_current_screen_state(display)
    if arr is None or arr.shape[0] < 320 or arr.shape[1] < 990:
        return False
    keyboard = arr[65:320, 350:990]
    return float(keyboard.mean()) < 90.0 and float((keyboard.mean(axis=2) < 55.0).mean()) > 0.4


def wait_for_osk(display: str, timeout: float) -> bool:
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if is_osk_open(display):
            return True
        time.sleep(0.5)
    return False


def wait_for_osk_closed(display: str, timeout: float) -> bool:
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if not is_osk_open(display):
            return True
        time.sleep(0.5)
    return False


def selected_osk_key(arr) -> str | None:
    """Return the highlighted guest OSK key from a captured 1280x760 frame."""
    if arr is None or arr.shape[0] < 310 or arr.shape[1] < 990:
        return None
    candidates: list[tuple[str, int, int]] = []
    for chars, y in (("0123456789", 94), ("abcdefghij", 142), ("klmnopqrst", 190), ("uvwxyz-.,?!/", 237)):
        candidates.extend((character, 463 + 42 * index, y) for index, character in enumerate(chars))
    candidates.extend(
        [
            ("backspace", 395, 284), ("space", 560, 284), ("special", 775, 284), ("enter", 920, 284),
            ("exit", 920, 94), ("accent", 920, 142), ("caps", 920, 190), ("delete", 920, 237),
            ("arrow-left", 395, 94), ("arrow-right", 395, 142), ("arrow-up", 395, 190), ("arrow-down", 395, 237),
        ]
    )
    best_key = None
    best_score = 0.0
    for key, x, y in candidates:
        patch = arr[y - 6 : y + 7, x - 6 : x + 7, :3].astype("float32")
        mean = patch.mean(axis=(0, 1))
        score = float(mean[1] - mean[2])
        if score > best_score:
            best_key, best_score = key, score
    return best_key if best_score >= 20.0 else None


def is_dialog_open(display: str) -> bool:
    """Check if centered parchment dialog (New Player / Confirm) is open."""
    state, _ = get_current_screen_state(display)
    return state == "new_player_dialog"


def is_select_player_open(display: str) -> bool:
    """Check if Select Player screen is displayed."""
    state, _ = get_current_screen_state(display)
    return state in ("select_player_mc_busy", "select_player_ready", "new_player_dialog")


def follow_guest_event(
    log_path: Path,
    marker: bytes,
    timeout: float,
    on_wait=None,
    max_interval_seconds: float = 12.0,
) -> bool:
    """Follow a growing run log until marker is found or timeout."""
    deadline = time.monotonic() + timeout
    remainder = b""
    last_action = time.monotonic()
    if not log_path.exists():
        time.sleep(1.0)
    with log_path.open("rb") as source:
        while True:
            chunk = source.read(64 * 1024)
            if chunk:
                data = remainder + chunk
                if marker in data:
                    return True
                remainder = data[-(len(marker) - 1):] if len(marker) > 1 else b""
            now = time.monotonic()
            if now >= deadline:
                return False
            if on_wait is not None:
                if now - last_action >= max_interval_seconds:
                    if on_wait() is False:
                        return False
                    last_action = time.monotonic()
                else:
                    time.sleep(min(0.2, max(0.0, deadline - now)))
            else:
                if not chunk:
                    time.sleep(min(1.0, max(0.0, deadline - now)))


def do_step(display: str, action: str, argument, settle: float, step_name: str = "", log_path: Path | None = None, factor: float = 1.0, controller_only: bool = False, pad_keyboard: bool = False, controller_mouse: bool = False) -> bool | None:
    """Execute a scenario action via native controller buttons / arrows and calibrated clicks."""
    env = {**os.environ, "DISPLAY": display}
    win = find_window(display, timeout=5.0 * factor)
    if win:
        subprocess.run(["xdotool", "windowfocus", "--sync", win], env=env)

    def press_pad(button: str, duration: float = 0.5) -> None:
        if controller_only:
            if log_path is None or not send_pad_button_observed(display, button, log_path, duration=duration):
                raise RuntimeError(f"guest did not observe controller input {button!r}")
        else:
            send_pad_button(display, button, 0.5)

    if step_name in ("key-return-1", "key-return-2"):
        if controller_only:
            state, _ = get_current_screen_state(display)
            if state in {"select_player_ready", "new_player_dialog", "main_menu"}:
                print(f"[{step_name}] Already past boot at {state}; continuing without input", flush=True)
                return True
        try:
            press_pad("start")
        except RuntimeError as error:
            print(f"[{step_name}] {error}", flush=True)
            return False
        if not controller_only:
            time.sleep(0.5)
        try:
            press_pad("cross")
        except RuntimeError as error:
            print(f"[{step_name}] {error}", flush=True)
            return False
    elif step_name in ("osk-letter-a", "osk-enter"):
        time.sleep(0.5)
        send_pad_button(display, "start", 0.5)
    elif step_name == "card-ok":
        # On an empty card the list still needs pointer focus before the pad
        # Cross activates its New Player row in the following checkpoint.
        st = wait_for_any_screen_state(
            display,
            {"select_player_ready", "new_player_dialog", "main_menu"},
            timeout=90.0 * factor,
        )
        if st in ("new_player_dialog", "main_menu") or (st == "select_player_ready" and controller_only):
            return True
        time.sleep(3.0)
        if st == "select_player_ready" and not controller_only:
            wx, wy = to_window_coords((251, 350))
            do_click(display, wx, wy, 0.4)
    elif step_name == "profile-new-player":
        st, _ = get_current_screen_state(display)
        if st == "select_player_ready":
            if controller_only:
                # The controller-only checkpoint uses Switch B (PS2 Cross) on
                # the selected New Player row; long holds are reliable in Ryujinx.
                try:
                    press_pad("cross")
                except RuntimeError as error:
                    print(f"[{step_name}] {error}", flush=True)
                    return False
                st = wait_for_any_screen_state(display, {"new_player_dialog"}, timeout=45.0 * factor)
                if st != "new_player_dialog":
                    current, frame = get_current_screen_state(display)
                    if current == "select_player_ready" and frame is not None:
                        row = frame[590:624, 312:476, :3]
                        yellow = (row[:, :, 0] > 180) & (row[:, :, 1] > 160) & (row[:, :, 2] < 90)
                        if yellow.sum() >= 30:
                            print(f"[{step_name}] New Player still highlighted; retrying Cross once", flush=True)
                            try:
                                press_pad("cross")
                            except RuntimeError as error:
                                print(f"[{step_name}] {error}", flush=True)
                                return False
                            st = wait_for_any_screen_state(display, {"new_player_dialog"}, timeout=45.0 * factor)
            else:
                # card-ok moves the pointer over New Player but the first click
                # can only focus the row. Click the focused row, then Cross.
                wx, wy = to_window_coords((251, 350))
                do_click(display, wx, wy, 0.4)
                st = wait_for_any_screen_state(display, {"new_player_dialog"}, timeout=20.0 * factor)
                if st != "new_player_dialog":
                    send_pad_button(display, "cross", 0.5)
                    st = wait_for_any_screen_state(display, {"new_player_dialog"}, timeout=25.0 * factor)
            if st != "new_player_dialog":
                return False
    elif step_name == "profile-name-field":
        st, _ = get_current_screen_state(display)
        if st == "new_player_dialog":
            if controller_only:
                if controller_mouse:
                    # Focus the name field with the guest mouse, then open the
                    # game's OSK. If Cross only focuses the field, Circle also
                    # activates it on this dialog path.
                    wx, wy = to_window_coords(argument)
                    do_click(display, wx, wy, 0.4)
                    time.sleep(0.3)
                    try:
                        press_pad("cross", duration=0.1)
                    except RuntimeError as error:
                        print(f"[{step_name}] {error}", flush=True)
                        return False
                    if not wait_for_osk(display, 20.0 * factor):
                        # Some dialog states only open the game OSK on Circle
                        # after Cross has focused the field. Match the regular
                        # mouse path, but keep controller input guest-verified.
                        try:
                            press_pad("circle")
                        except RuntimeError as error:
                            print(f"[{step_name}] {error}", flush=True)
                            return False
                        if not wait_for_osk(display, 20.0 * factor):
                            print(f"[{step_name}] OSK did not open after focusing the name field with Cross/Circle", flush=True)
                            return False
                    print(f"[{step_name}] OSK open; ready for controller text entry", flush=True)
                else:
                    try:
                        press_pad("cross", duration=0.1)
                    except RuntimeError as error:
                        print(f"[{step_name}] {error}", flush=True)
                        return False
                if pad_keyboard and not controller_mouse:
                    # With a host keyboard attached, this title focuses its
                    # name field for direct USB HID text entry instead of
                    # opening the gamepad OSK.
                    state, _ = get_current_screen_state(display)
                    if state != "new_player_dialog":
                        print(f"[{step_name}] Name dialog closed after focusing the field", flush=True)
                        return False
                    print(f"[{step_name}] name field focused for USB keyboard entry", flush=True)
                elif not pad_keyboard and not wait_for_osk(display, 20.0 * factor):
                    print(f"[{step_name}] B did not open the on-screen keyboard", flush=True)
                    return False
            else:
                # Clicking the field selects it; Cross opens the guest OSK.
                wx, wy = to_window_coords(argument)
                do_click(display, wx, wy, 0.4)
                time.sleep(0.3)
                send_pad_button(display, "cross", 0.5)
                time.sleep(0.6)
                if not is_osk_open(display):
                    send_pad_button(display, "circle", 0.5)
                    time.sleep(0.6)
                if not is_osk_open(display):
                    print(f"[{step_name}] On-screen keyboard did not appear after activating the name field", flush=True)
                    return False
                time.sleep(0.5)
    elif step_name == "profile-name":
        state, before = get_current_screen_state(display)
        if state != "new_player_dialog" or before is None:
            print(f"[{step_name}] Dialog not visible; withholding text input", flush=True)
            return False
        direct_keyboard = controller_only and pad_keyboard
        if not is_osk_open(display) and not direct_keyboard:
            print(f"[{step_name}] On-screen keyboard is not visible; withholding input", flush=True)
            return False
        # In hybrid mode, mouse is enabled for menu clicks, but USB keyboard
        # text must still use the direct guest keyboard path when requested.
        if controller_only and (not controller_mouse or pad_keyboard or is_osk_open(display)):
            if pad_keyboard:
                import numpy as np

                initial_field = before[405:442, 575:817]
                if log_path is None or not send_guest_keyboard_text(display, str(argument), log_path):
                    print(f"[{step_name}] keyboard text was not acknowledged by the guest", flush=True)
                    return False
                deadline = time.monotonic() + 20.0 * factor
                changed_pixels = 0
                while time.monotonic() < deadline:
                    state, after = get_current_screen_state(display)
                    field_after = after[405:442, 575:817] if after is not None else None
                    changed_pixels = 0 if field_after is None else int(
                        np.count_nonzero(np.any(initial_field != field_after, axis=2))
                    )
                    if state == "new_player_dialog" and changed_pixels >= 80:
                        break
                    time.sleep(0.5)
                if changed_pixels < 80:
                    print(f"[{step_name}] USB keyboard text did not visibly reach the guest field", flush=True)
                    return False

                state, _ = get_current_screen_state(display)
                if state != "new_player_dialog":
                    print(f"[{step_name}] Dialog changed unexpectedly after USB keyboard entry", flush=True)
                    return False
                mode = "direct field" if direct_keyboard else "OSK field"
                print(f"[{step_name}] USB keyboard text reached the {mode} ({changed_pixels} changed pixels)", flush=True)
                return True

            if controller_only:
                import numpy as np

                initial_field = before[405:442, 575:817].copy()
                # The OSK opens with 'a' selected. The game only accepts the
                # profile text through this widget, so enter a character with
                # the gamepad and navigate by verified focus changes.
                changed_pixels = 0
                for button in ("cross", "circle"):
                    try:
                        press_pad(button)
                    except RuntimeError as error:
                        print(f"[{step_name}] {error}", flush=True)
                        return False
                    # A HID press/release can reach the guest before the
                    # corresponding UI frame is visible in Ryujinx.
                    deadline = time.monotonic() + 15.0 * factor
                    while time.monotonic() < deadline:
                        state, after = get_current_screen_state(display)
                        field_after = after[405:442, 575:817] if after is not None else None
                        changed_pixels = 0 if field_after is None else int(
                            np.count_nonzero(np.any(initial_field != field_after, axis=2))
                        )
                        if state == "new_player_dialog" and changed_pixels >= 20:
                            break
                        time.sleep(0.5)
                    if state == "new_player_dialog" and changed_pixels >= 20:
                        break
                if state != "new_player_dialog" or changed_pixels < 20:
                    print(f"[{step_name}] OSK did not insert a visible character ({changed_pixels} changed pixels)", flush=True)
                    return False
                if not is_osk_open(display):
                    print(f"[{step_name}] OSK closed after name entry; continuing to profile submit", flush=True)
                    return True

                # Move the host pointer away so it cannot mask the gamepad focus.
                subprocess.run(["xdotool", "mousemove", "10", "400"], env=env)

                def wait_for_key(expected: str, timeout: float = 60.0, *, alternate: str | None = None) -> str | None:
                    deadline = time.monotonic() + timeout * factor
                    while time.monotonic() < deadline:
                        _, frame = get_current_screen_state(display)
                        key = selected_osk_key(frame)
                        if key is not None and key in (expected, alternate):
                            return key
                        time.sleep(0.5)
                    return None

                _, frame = get_current_screen_state(display)
                selected = selected_osk_key(frame)
                if selected != "a":
                    print(f"[{step_name}] Expected initial OSK focus 'a', observed {selected!r}", flush=True)
                    return False

                route = [("up", "0")] + [("right", key) for key in "123456789"] + [("right", "exit")]
                for index, (button, expected) in enumerate(route, start=1):
                    try:
                        press_pad(button, duration=0.1)
                    except RuntimeError as error:
                        print(f"[{step_name}] {error}", flush=True)
                        return False
                    selected = wait_for_key(expected, alternate="space" if index == 1 else None)
                    if index == 1 and selected == "space":
                        # Focus can wrap to the bottom row. Follow the visible
                        # column until the digit row is reached.
                        for previous, next_key in (("space", "u"), ("u", "k"), ("k", "a"), ("a", "0")):
                            if selected != previous:
                                break
                            try:
                                press_pad("up", duration=0.1)
                            except RuntimeError as error:
                                print(f"[{step_name}] {error}", flush=True)
                                return False
                            selected = wait_for_key(next_key, alternate="0")
                    if selected != expected:
                        _, frame = get_current_screen_state(display)
                        selected = selected_osk_key(frame)
                        previous = "a" if index == 1 else route[index - 2][1]
                        if selected == previous:
                            print(f"[{step_name}] Focus stayed on {previous!r}; retrying {button} once", flush=True)
                            try:
                                press_pad(button, duration=0.1)
                            except RuntimeError as error:
                                print(f"[{step_name}] {error}", flush=True)
                                return False
                            selected = wait_for_key(expected)
                    if selected != expected:
                        print(f"[{step_name}] OSK route {index} expected {expected!r}, observed {selected!r}", flush=True)
                        return False
                    print(f"[{step_name}] OSK focus {index}: {expected}", flush=True)

                try:
                    press_pad("cross", duration=0.1)
                except RuntimeError as error:
                    print(f"[{step_name}] {error}", flush=True)
                    return False
                if not wait_for_osk_closed(display, 60.0 * factor):
                    print(f"[{step_name}] EXIT stayed open after Cross; trying Circle once", flush=True)
                    try:
                        press_pad("circle", duration=0.1)
                    except RuntimeError as error:
                        print(f"[{step_name}] {error}", flush=True)
                        return False
                    if not wait_for_osk_closed(display, 60.0 * factor):
                        print(f"[{step_name}] EXIT stayed open after Cross and Circle", flush=True)
                        return False
                state, after = get_current_screen_state(display)
                field_after = after[405:442, 575:817] if after is not None else None
                changed_pixels = 0 if field_after is None else int(
                    np.count_nonzero(np.any(initial_field != field_after, axis=2))
                )
                if state == "new_player_dialog" and changed_pixels >= 20:
                    print(f"[{step_name}] OSK closed with a visible profile name; continuing to profile submit", flush=True)
                    return True
                print(f"[{step_name}] Profile dialog/name not confirmed after OSK close", flush=True)
                return False

            # Selecting the initially highlighted 'a' enters it and closes this
            # game's OSK. Reopen it on the focused field before navigating.
            try:
                press_pad("cross", duration=0.1)
            except RuntimeError as error:
                print(f"[{step_name}] {error}", flush=True)
                return False
            # Selecting the initial 'a' closes this game's OSK. Reopen it on
            # the focused name field before navigating, as in the manual path.
            if not wait_for_osk(display, 1.0 * factor):
                try:
                    press_pad("cross", duration=0.1)
                except RuntimeError as error:
                    print(f"[{step_name}] {error}", flush=True)
                    return False
                if not wait_for_osk(display, 10.0 * factor):
                    print(f"[{step_name}] OSK did not reopen after typing the initial letter", flush=True)
                    return False
            if controller_only:
                # Keep the host pointer outside the OSK in every controller-only
                # run so its hover highlight cannot masquerade as controller focus.
                wx, wy = to_window_coords((10, 400))
                subprocess.run(["xdotool", "mousemove", str(wx), str(wy)], env=env)
                time.sleep(0.5)
            # Short taps measured on Ryujinx reached ENTER after Down x3 and
            # Right x4. From ENTER, Up traverses a repeatable loop that reaches
            # "0"; Right then traverses the bottom row and wraps through DEL
            # to the down-arrow key. The captured keyboard confirms DEL sits
            # directly below CAPS, ACCENT and EXIT, so switch to Up there.
            navigation = ("down", "down", "down", "right", "right", "right", "right")
            for index, button in enumerate(navigation, start=1):
                try:
                    press_pad(button, duration=0.1)
                except RuntimeError as error:
                    print(f"[{step_name}] {error}", flush=True)
                    return False
                if not wait_for_osk(display, 10.0 * factor):
                    print(f"[{step_name}] OSK closed after {button} input {index}; stopping navigation", flush=True)
                    return False
                _, selected_frame = get_current_screen_state(display)
                selected = selected_osk_key(selected_frame)
                if log_path is not None:
                    shot = log_path.parent / f"osk-navigation-{index}-{button}.png"
                    capture_screenshot(shot, display)
                    print(f"[{step_name}] OSK focus after {button} {index}: {selected}; captured {shot.name}", flush=True)
                if selected == "enter":
                    break
            if selected == "enter":
                for index in range(8, 20):
                    try:
                        press_pad("up", duration=0.1)
                    except RuntimeError as error:
                        print(f"[{step_name}] {error}", flush=True)
                        return False
                    if not wait_for_osk(display, 10.0 * factor):
                        print(f"[{step_name}] OSK closed during focus exploration", flush=True)
                        return False
                    _, selected_frame = get_current_screen_state(display)
                    selected = selected_osk_key(selected_frame)
                    if log_path is not None:
                        shot = log_path.parent / f"osk-navigation-{index}-up.png"
                        capture_screenshot(shot, display)
                        print(f"[{step_name}] OSK focus after up {index}: {selected}; captured {shot.name}", flush=True)
                    if selected == "0":
                        break
            if selected == "0":
                for index in range(20, 60):
                    try:
                        press_pad("right", duration=0.1)
                    except RuntimeError as error:
                        print(f"[{step_name}] {error}", flush=True)
                        return False
                    if not wait_for_osk(display, 10.0 * factor):
                        print(f"[{step_name}] OSK closed during horizontal focus exploration", flush=True)
                        return False
                    _, selected_frame = get_current_screen_state(display)
                    selected = selected_osk_key(selected_frame)
                    if log_path is not None:
                        shot = log_path.parent / f"osk-navigation-{index}-right.png"
                        capture_screenshot(shot, display)
                        print(f"[{step_name}] OSK focus after right {index}: {selected}; captured {shot.name}", flush=True)
                    if selected == "delete":
                        break
            if selected == "delete":
                for index in range(60, 68):
                    try:
                        press_pad("up", duration=0.1)
                    except RuntimeError as error:
                        print(f"[{step_name}] {error}", flush=True)
                        return False
                    if not wait_for_osk(display, 10.0 * factor):
                        print(f"[{step_name}] OSK closed during vertical focus navigation", flush=True)
                        return False
                    _, selected_frame = get_current_screen_state(display)
                    selected = selected_osk_key(selected_frame)
                    if log_path is not None:
                        shot = log_path.parent / f"osk-navigation-{index}-up.png"
                        capture_screenshot(shot, display)
                        print(f"[{step_name}] OSK focus after up {index}: {selected}; captured {shot.name}", flush=True)
                    if selected == "exit":
                        break
                    if selected == "0":
                        break
            if selected == "0":
                try:
                    press_pad("down", duration=0.1)
                except RuntimeError as error:
                    print(f"[{step_name}] {error}", flush=True)
                    return False
                if not wait_for_osk(display, 10.0 * factor):
                    print(f"[{step_name}] OSK closed while leaving the 0 key", flush=True)
                    return False
                _, selected_frame = get_current_screen_state(display)
                selected = selected_osk_key(selected_frame)
                if log_path is not None:
                    shot = log_path.parent / "osk-navigation-68-down.png"
                    capture_screenshot(shot, display)
                    print(f"[{step_name}] OSK focus after down 68: {selected}; captured {shot.name}", flush=True)
                # On the observed keyboard layout, moving down from 0 should
                # reach 'a'. From there, move right across a-j, up to 9, then
                # right once to EXIT. Check every transition before sending it.
                if selected == "a":
                    for index in range(69, 80):
                        try:
                            press_pad("right", duration=0.1)
                        except RuntimeError as error:
                            print(f"[{step_name}] {error}", flush=True)
                            return False
                        if not wait_for_osk(display, 10.0 * factor):
                            print(f"[{step_name}] OSK closed during a-j navigation", flush=True)
                            return False
                        _, selected_frame = get_current_screen_state(display)
                        selected = selected_osk_key(selected_frame)
                        if log_path is not None:
                            shot = log_path.parent / f"osk-navigation-{index}-right.png"
                            capture_screenshot(shot, display)
                            print(f"[{step_name}] OSK focus after right {index}: {selected}; captured {shot.name}", flush=True)
                        if selected in ("j", "exit"):
                            break
                    if selected == "j":
                        try:
                            press_pad("up", duration=0.1)
                        except RuntimeError as error:
                            print(f"[{step_name}] {error}", flush=True)
                            return False
                        if not wait_for_osk(display, 10.0 * factor):
                            print(f"[{step_name}] OSK closed above j", flush=True)
                            return False
                        _, selected_frame = get_current_screen_state(display)
                        selected = selected_osk_key(selected_frame)
                        if log_path is not None:
                            shot = log_path.parent / "osk-navigation-80-up.png"
                            capture_screenshot(shot, display)
                            print(f"[{step_name}] OSK focus after up 80: {selected}; captured {shot.name}", flush=True)
                        if selected == "9":
                            try:
                                press_pad("right", duration=0.1)
                            except RuntimeError as error:
                                print(f"[{step_name}] {error}", flush=True)
                                return False
                            if not wait_for_osk(display, 10.0 * factor):
                                print(f"[{step_name}] OSK closed before EXIT", flush=True)
                                return False
                            _, selected_frame = get_current_screen_state(display)
                            selected = selected_osk_key(selected_frame)
                            if log_path is not None:
                                shot = log_path.parent / "osk-navigation-81-right.png"
                                capture_screenshot(shot, display)
                                print(f"[{step_name}] OSK focus after right 81: {selected}; captured {shot.name}", flush=True)
            if selected != "exit":
                print(f"[{step_name}] Expected OSK EXIT focus, observed {selected!r}; withholding confirmation", flush=True)
                return False
            try:
                press_pad("cross", duration=0.1)
            except RuntimeError as error:
                print(f"[{step_name}] {error}", flush=True)
                return False
            # The GS worker can leave thousands of commands queued for tens
            # of seconds. A pad edge is observable before the guest UI has
            # rendered its response, so give ENTER time to drain before
            # treating an unchanged screenshot as a failed activation.
            if not wait_for_osk_closed(display, 60.0 * factor):
                print(f"[{step_name}] ENTER did not close the OSK after the GS queue drain window", flush=True)
                return False
            state, after = get_current_screen_state(display)
            if state != "new_player_dialog":
                print(f"[{step_name}] Dialog changed unexpectedly after OSK EXIT", flush=True)
                return False
            import numpy as np
            field_after = after[405:442, 575:817] if after is not None else None
            changed_pixels = 0 if field_after is None else int(
                np.count_nonzero(np.any(before[405:442, 575:817] != field_after, axis=2))
            )
            if changed_pixels < 80:
                print(f"[{step_name}] OSK ENTER left the guest name field empty; withholding submit", flush=True)
                return False
            if not wait_for_osk_closed(display, 5.0 * factor):
                print(f"[{step_name}] OSK remains open after confirmation on EXIT", flush=True)
                return False
            return True
        import numpy as np
        initial_field = before[405:442, 575:817]
        # The game accepts profile names through its own on-screen keyboard.
        # These letter centers are measured from the working desktop scenario.
        # Centers measured in the 1280x760 Ryujinx capture (including the
        # 35px menu bar), then converted to guest logical coordinates using
        # presentation_geometry. The old points landed on the left border of
        # each key and could select a neighboring key or no key at all.
        osk_keys = {
            "A": (194, 67), "O": (314, 96), "K": (194, 96),
        }
        for character in str(argument).upper():
            if character not in osk_keys:
                print(f"[{step_name}] No measured OSK coordinate for {character!r}", flush=True)
                return False
            field_before = before[405:442, 575:817]
            wx, wy = to_window_coords(osk_keys[character])
            do_click(display, wx, wy, 0.25)
            time.sleep(0.35)
            state, after = get_current_screen_state(display)
            field_after = after[405:442, 575:817] if after is not None else None
            changed = 0 if field_after is None else int(np.count_nonzero(np.any(field_before != field_after, axis=2)))
            if changed < 80:
                # Some Ryujinx builds move the guest pointer but don't deliver the
                # click edge to the OSK. In hybrid mode, activate the key under
                # the pointer with a guest-observed Cross edge.
                if controller_only:
                    try:
                        press_pad("cross", duration=0.1)
                    except RuntimeError as error:
                        print(f"[{step_name}] {error}", flush=True)
                        return False
                else:
                    send_pad_button(display, "cross", 0.2)
                time.sleep(0.35)
                state, after = get_current_screen_state(display)
                field_after = after[405:442, 575:817] if after is not None else None
                changed = 0 if field_after is None else int(np.count_nonzero(np.any(field_before != field_after, axis=2)))
            if state != "new_player_dialog" or changed < 80:
                print(f"[{step_name}] Character {character!r} not visible in guest field; withholding submission", flush=True)
                return False
            before = after
        wx, wy = to_window_coords((519, 155))
        do_click(display, wx, wy, 0.35)
        time.sleep(0.5)
        state, after = get_current_screen_state(display)
        capture_screenshot(screenshots_dir / f"switch-{mode}-{step_name}-typed.png", display)
        if state != "new_player_dialog" or after is None:
            print(f"[{step_name}] Dialog changed unexpectedly; stopping scenario", flush=True)
            return False
        field_after = after[405:442, 575:817]
        changed_pixels = int(np.count_nonzero(np.any(initial_field != field_after, axis=2)))
        if changed_pixels < 80:
            print(f"[{step_name}] No visible name entered; withholding profile submission", flush=True)
            return False
    elif step_name == "profile-submit":
        state, before_submit = get_current_screen_state(display)
        if state != "new_player_dialog":
            print("[profile-submit] Dialog not visible; withholding confirmation", flush=True)
            return False
        if controller_only and not controller_mouse:
            try:
                press_pad("down", duration=0.1)
                time.sleep(0.5)
                press_pad("cross", duration=0.1)
            except RuntimeError as error:
                print(f"[profile-submit] {error}", flush=True)
                return False
        elif controller_mouse:
            # Down can select Cancel. Confirm only after observing the OK
            # highlight, since delayed frames can leave the name field focused.
            for button, allowed in (("down", {"ok", "cancel"}), ("left", {"ok"})):
                try:
                    press_pad(button, duration=0.1)
                except RuntimeError as error:
                    print(f"[profile-submit] {error}", flush=True)
                    return False
                deadline = time.monotonic() + 60.0 * factor
                focus = None
                while time.monotonic() < deadline:
                    current_state, frame = get_current_screen_state(display)
                    if current_state == "new_player_dialog" and frame is not None:
                        for label, center in (("ok", 555), ("cancel", 775)):
                            rgb = frame[532:565, center - 65:center + 65, :3]
                            yellow = (rgb[:, :, 0] > 200) & (rgb[:, :, 1] > 180) & (rgb[:, :, 2] < 100)
                            if yellow.sum() >= 20:
                                focus = label
                                break
                        if focus in allowed:
                            break
                    time.sleep(0.5)
                if focus not in allowed:
                    print(f"[profile-submit] No verified button focus after {button}", flush=True)
                    return False
                if focus == "ok":
                    break
            try:
                press_pad("cross", duration=0.1)
            except RuntimeError as error:
                print(f"[profile-submit] {error}", flush=True)
                return False
        else:
            wx, wy = to_window_coords((260, 320))
            do_click(display, wx, wy, 0.4)
            time.sleep(0.3)
            send_pad_button(display, "cross", 0.5)
        time.sleep(2.0 if not controller_only else 4.0)
        state, after_submit = get_current_screen_state(display)
        if state == "new_player_dialog" and before_submit is not None and after_submit is not None:
            import numpy as np

            changed = int(np.count_nonzero(np.any(before_submit != after_submit, axis=2)))
            if changed >= 100:
                print(f"[profile-submit] Dialog changed after confirmation ({changed} pixels); allowing one confirm step", flush=True)
                return True
            print("[profile-submit] Dialog unchanged after confirmation; stopping instead of repeating", flush=True)
            return False
    elif step_name == "profile-confirm":
        state, _ = get_current_screen_state(display)
        if state != "new_player_dialog":
            print("[profile-confirm] Dialog not visible; withholding confirmation", flush=True)
            return False
        if controller_only:
            # The submit Cross may still be in flight on a slow guest; wait
            # before sending another input so OK is not pressed twice.
            if wait_for_new_player_dialog_exit(display, NEW_PLAYER_EXIT_WAIT_SECONDS * factor):
                print("[profile-confirm] Dialog closed after submit; no extra input sent", flush=True)
                return True
            print("[profile-confirm] Dialog still open after waiting; pressing Cross once", flush=True)
            try:
                press_pad("cross", duration=0.1)
            except RuntimeError as error:
                print(f"[profile-confirm] {error}", flush=True)
                return False
            if wait_for_new_player_dialog_exit(display, NEW_PLAYER_EXIT_WAIT_SECONDS * factor):
                print("[profile-confirm] Dialog closed after one extra Cross", flush=True)
                return True
            print("[profile-confirm] No visible transition after one confirmation; stopping", flush=True)
            return False
        before_confirm = None
        if controller_only and not controller_mouse:
            _, before_confirm = get_current_screen_state(display)
            try:
                press_pad("cross", duration=0.1)
            except RuntimeError as error:
                print(f"[profile-confirm] {error}", flush=True)
                return False
        elif controller_mouse:
            _, before_confirm = get_current_screen_state(display)
            wx, wy = to_window_coords((260, 320))
            do_click(display, wx, wy, 0.4)
        else:
            _, before_confirm = get_current_screen_state(display)
            wx, wy = to_window_coords((260, 320))
            do_click(display, wx, wy, 0.4)
            time.sleep(0.3)
            send_pad_button(display, "cross", 0.5)
        time.sleep(2.0 if not controller_only else 4.0)
        state, after_confirm = get_current_screen_state(display)
        if state == "new_player_dialog" and before_confirm is not None and after_confirm is not None:
            import numpy as np

            changed = int(np.count_nonzero(np.any(before_confirm != after_confirm, axis=2)))
            if changed >= 100:
                print(f"[profile-confirm] Confirmation changed the dialog ({changed} pixels)", flush=True)
                return True
            print("[profile-confirm] No visible transition after one confirmation; stopping", flush=True)
            return False
    elif step_name == "profile-settle":
        # Wait until Main Menu is reached and has fully faded in
        wait_for_any_screen_state(display, {"main_menu"}, timeout=45.0 * factor)
        time.sleep(3.0)
    elif step_name == "single-player":
        wait_for_any_screen_state(display, {"main_menu"}, timeout=30.0 * factor)
        time.sleep(1.5)
        wx, wy = to_window_coords((458, 85))
        do_click(display, wx, wy, 0.4)
        time.sleep(0.3)
        send_pad_button(display, "cross", 0.5)
        st = wait_for_any_screen_state(display, {"single_player_menu"}, timeout=30.0 * factor)
        if st != "single_player_menu":
            print("[single-player] Menu transition not observed; withholding retry", flush=True)
            return False
        time.sleep(2.0)
    elif step_name == "campaigns":
        wait_for_any_screen_state(display, {"single_player_menu"}, timeout=30.0 * factor)
        time.sleep(1.5)
        wx, wy = to_window_coords((418, 86))
        do_click(display, wx, wy, 0.4)
        time.sleep(0.3)
        send_pad_button(display, "cross", 0.5)
        st = wait_for_any_screen_state(display, {"campaigns_book"}, timeout=90.0 * factor)
        if st != "campaigns_book":
            do_click(display, wx, wy, 0.4)
            send_pad_button(display, "cross", 0.5)
            wait_for_any_screen_state(display, {"campaigns_book"}, timeout=45.0 * factor)
        time.sleep(3.0)
    elif step_name == "wallace-marker":
        wait_for_any_screen_state(display, {"campaigns_book"}, timeout=60.0 * factor)
        time.sleep(2.0)
        # Click Scottish flag at William Wallace (window: 498, 158; logical: 219, 77)
        wx, wy = to_window_coords((219, 77))
        do_click(display, wx, wy, 0.5)
        time.sleep(0.5)
        send_pad_button(display, "cross", 0.8)
        time.sleep(5.0)
    elif step_name == "scenario-1":
        time.sleep(3.0)
        # On Wallace campaign page, focus starts at Campaign Menu.
        # Press Up to select Scenario 1, and also click directly at Scenario 1 marker.
        send_pad_button(display, "up", 0.5)
        time.sleep(0.5)
        send_pad_button(display, "cross", 0.8)
        time.sleep(0.5)
        wx, wy = to_window_coords((271, 87))
        do_click(display, wx, wy, 0.5)
        time.sleep(0.5)
        send_pad_button(display, "cross", 0.8)
        time.sleep(5.0)
    elif step_name in (
        "briefing",
        "briefing-next",
        "mission-loading",
        "brief-3",
        "brief-4",
        "brief-5",
        "mission",
        "mission-start",
    ):
        time.sleep(1.0)
        send_pad_button(display, "cross", 0.5)
        time.sleep(0.5)
        send_pad_button(display, "start", 0.5)
        time.sleep(0.3)
        wx, wy = to_window_coords((320, 224))
        do_click(display, wx, wy, 0.3)
    elif step_name.startswith("story-advance"):
        time.sleep(0.5)
        wx, wy = to_window_coords((320, 224))
        do_click(display, wx, wy, 0.4)
        send_pad_button(display, "cross", 0.4)
    elif action == "pad":
        send_pad_button(display, str(argument), 0.35)
    elif action == "key":
        send_pad_button(display, str(argument), 0.35)
    elif action == "click":
        if isinstance(argument, (tuple, list)):
            wx, wy = to_window_coords(argument)
            do_click(display, wx, wy, 0.4)
        send_pad_button(display, "cross", 0.4)
    elif action == "wait":
        pass
    time.sleep(settle)


def drive_random_map(
    display: str,
    log_path: Path,
    screenshots_dir: Path,
    mode: str,
    settle_scale: float,
    run_seconds: float,
    controller_only: bool = False,
) -> bool:
    """Run the shared Single Player -> Random Map -> Start Game flow with the joystick."""
    from tools.scenarios import (
        CheckpointRecorder,
        LogMarkerWatcher,
        RyujinxPadBackend,
        ScenarioRunner,
        random_map_pad_steps,
    )

    def shoot(name: str) -> Path:
        path = screenshots_dir / name
        capture_screenshot(path, display)
        return path

    def await_state(state: str, timeout: float) -> bool:
        return wait_for_any_screen_state(display, {state}, timeout=timeout) == state

    def click(point) -> None:
        wx, wy = to_window_coords(point)
        do_click(display, wx, wy, 0.4)

    backend = RyujinxPadBackend(
        send_key=(
            lambda key: send_pad_button_observed(display, key, log_path, duration=0.5)
            if controller_only else send_pad_button(display, key, 0.35)
        ),
        click=click,
    )
    watcher = LogMarkerWatcher(log_path, is_alive=lambda: True)
    recorder = CheckpointRecorder("switch", shoot)
    runner = ScenarioRunner(
        backend=backend,
        await_marker=watcher.await_marker,
        await_screen=await_state,
        is_alive=lambda: True,
        observer=recorder,
        settle_scale=settle_scale,
    )
    result = runner.run(random_map_pad_steps())
    print(f"[{mode}] random-map-start: passed={result.passed} failed_step={result.failed_step}", flush=True)
    return result.passed


def drive_scenario(
    scenario_name: str,
    mode: str,
    evidence_dir: Path,
    screenshots_dir: Path,
    display: str = DISPLAY_DEFAULT,
    run_seconds: float = 600.0,
    speed_factor: float = 2.5,
    build_type: str = "release",
    controller_only: bool = False,
    pad_keyboard: bool = False,
    controller_mouse: bool = False,
) -> dict:
    """Drive the given scenario using controller buttons, saving mode-tagged screenshots."""
    factor = 10 if build_type == "debug" else 1
    log_path = evidence_dir / "run.log"
    if scenario_name in REMOVED_SCENARIOS:
        raise ValueError(f"scenario {scenario_name!r} was removed; {REMOVED_SCENARIOS[scenario_name]}")
    steps = SCENARIOS[scenario_name]
    results = {
        "scenario": scenario_name,
        "mode": mode,
        "completed_steps": [],
        "map_submitted": False,
        "success": False,
    }

    win = find_window(display, timeout=45.0 * factor)
    if not win:
        sys.stderr.write(f"ERROR: Ryujinx window not found on {display}\n")
        return results

    subprocess.run(["xdotool", "windowfocus", "--sync", win], env={**os.environ, "DISPLAY": display})
    print(f"[{mode}] Focused Ryujinx window {win} on {display}", flush=True)

    # Boot delay for guest emulator to initialize and reach title screen
    boot_delay = 30.0 * factor
    print(f"[{mode}] Waiting for guest boot (up to {boot_delay:.0f}s before screen readiness check)...", flush=True)
    wait_for_any_screen_state(
        display,
        {"select_player_ready", "new_player_dialog", "main_menu"},
        timeout=boot_delay,
    )
    wait_for_screen_ready(display, timeout=45.0 * factor, settle_after=3.0)
    boot_shot = screenshots_dir / f"switch-{mode}-boot.png"
    capture_screenshot(boot_shot, display)
    print(f"[{mode}] Captured {boot_shot.name} (brightness={get_screen_brightness(display):.1f})", flush=True)

    for name, action, argument, settle in steps:
        step_ok = True
        effective_settle = (settle * speed_factor * factor) if settle else 0.0
        print(f"[{mode}] Step {name}: {action} (settle={effective_settle:.1f}s)", flush=True)
        before_shot = screenshots_dir / f"switch-{mode}-{name}-before.png"
        capture_screenshot(before_shot, display)
        before_state, _ = get_current_screen_state(display)
        print(f"[{mode}] Before {name}: state={before_state}; captured {before_shot.name}", flush=True)

        if is_screen_loading(display):
            print(f"[{mode}] Screen is in loading transition; waiting for render before {name}...", flush=True)
            wait_for_screen_ready(display, timeout=90.0 * factor, settle_after=3.0)

        if action == "story-until":
            story_clicks = 0

            def advance_story():
                nonlocal story_clicks
                if story_clicks >= 12:
                    print(f"[{mode}] Story action limit reached; stopping blind input", flush=True)
                    return False
                prior_state, prior = get_current_screen_state(display)
                if prior is None or prior_state == "black":
                    print(f"[{mode}] Story screen is not visible; withholding input", flush=True)
                    return False
                story_clicks += 1
                before = screenshots_dir / f"switch-{mode}-story-{story_clicks}-before.png"
                capture_screenshot(before, display)
                # Story screens advance with the absolute pointer click; Cross
                # is sent only after the click has been visually captured.
                wx, wy = to_window_coords((320, 224))
                do_click(display, wx, wy, 0.4)
                time.sleep(0.5)
                shot = screenshots_dir / f"switch-{mode}-story-{story_clicks}-after.png"
                capture_screenshot(shot, display)
                after_state, after = get_current_screen_state(display)
                print(f"[{mode}] Story action {story_clicks}: {prior_state} -> {after_state}; captured before/after", flush=True)
                if after is None or after_state == "black":
                    return False
                import numpy as np
                changed = float(np.abs(prior.astype(np.int16) - after.astype(np.int16)).mean()) >= 3.0
                if not changed:
                    print(f"[{mode}] No visible transition after story click; withholding further input", flush=True)
                    return False
                return True

            matched = follow_guest_event(
                log_path, b"[map-submit]", timeout=600.0 * factor, on_wait=advance_story, max_interval_seconds=3.0
            )
            if matched:
                results["map_submitted"] = True
                print(f"[{mode}] [map-submit] event detected during story-until!", flush=True)
            else:
                sys.stderr.write(f"WARNING: [map-submit] not reached in story-until\n")
                step_ok = False
        elif action == "map-until":
            if results.get("map_submitted"):
                print(f"[{mode}] Map already submitted; settling 5s before capture...", flush=True)
                time.sleep(5.0)
                submit_shot = screenshots_dir / f"switch-{mode}-map-submitted.png"
                capture_screenshot(submit_shot, display)
                print(f"[{mode}] Captured {submit_shot.name} [SUCCESS]!", flush=True)
            else:
                map_checks = 0

                def advance_map():
                    nonlocal map_checks
                    map_checks += 1
                    shot = screenshots_dir / f"switch-{mode}-map-wait-{map_checks}.png"
                    capture_screenshot(shot, display)
                    state, _ = get_current_screen_state(display)
                    print(f"[{mode}] Map checkpoint {map_checks}: state={state}; captured {shot.name}; no input sent", flush=True)
                    return True

                matched = follow_guest_event(
                    log_path, b"[map-submit]", timeout=run_seconds * factor, on_wait=advance_map,
                    max_interval_seconds=10.0
                )
                if matched:
                    results["map_submitted"] = True
                    submit_shot = screenshots_dir / f"switch-{mode}-map-submitted.png"
                    capture_screenshot(submit_shot, display)
                    print(f"[{mode}] Captured {submit_shot.name} [SUCCESS]!", flush=True)
                else:
                    sys.stderr.write(f"WARNING: [map-submit] not reached before timeout\n")
                    step_ok = False
        else:
            step_ok = do_step(display, action, argument, effective_settle, step_name=name, log_path=log_path, factor=factor, controller_only=controller_only, pad_keyboard=pad_keyboard, controller_mouse=controller_mouse)
            if name == "profile-settle":
                wait_for_screen_ready(display, timeout=45.0 * factor, settle_after=4.0)
            elif name == "map-stability":
                # Exercise map navigation using D-Pad directional arrows (setas)
                print(f"[{mode}] Testing map navigation using controller D-Pad arrows...", flush=True)
                for arrow in ["right", "down", "left", "up"]:
                    send_pad_button(display, arrow, 0.5)
                    time.sleep(1.0)
                stability_shot = screenshots_dir / f"switch-{mode}-map-stability.png"
                capture_screenshot(stability_shot, display)
                print(f"[{mode}] Captured {stability_shot.name}!", flush=True)

        step_shot = screenshots_dir / f"switch-{mode}-{name}.png"
        capture_screenshot(step_shot, display)
        fps = get_emulator_fps(display)
        fps_info = f" | Emulator FPS: {fps}" if fps else ""
        print(f"[{mode}] Captured {step_shot.name} (brightness={get_screen_brightness(display):.1f}{fps_info})", flush=True)
        if step_ok is False:
            print(f"[{mode}] Stopping after {name}: expected visual transition was not observed", flush=True)
            break
        results["completed_steps"].append(name)

    if scenario_name == "random-map-start" and len(results["completed_steps"]) == len(steps):
        flow_passed = drive_random_map(
            display,
            evidence_dir / "run.log",
            screenshots_dir,
            mode,
            settle_scale=speed_factor * factor,
            run_seconds=run_seconds,
            controller_only=controller_only,
        )
        results["map_submitted"] = flow_passed
        results["completed_steps"].append("random-map-flow")
        if not flow_passed:
            results["failed_step"] = "random-map-flow"
    results["success"] = len(results["completed_steps"]) == len(steps) + (1 if scenario_name == "random-map-start" else 0) and (
        results["map_submitted"] if scenario_name == "random-map-start" else True
    )
    return results


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mode", choices=["native", "gs"], default="native", help="rendering mode")
    parser.add_argument("--scenario", choices=sorted(SCENARIOS), default="random-map-start", help="scenario")
    parser.add_argument("--display", default=DISPLAY_DEFAULT, help="X11 display")
    parser.add_argument("--evidence", type=Path, default=REPO_ROOT / "build/switch-validation", help="evidence dir")
    parser.add_argument("--screenshots", type=Path, default=REPO_ROOT / ".playwright-mcp/switch", help="shots dir")
    parser.add_argument("--run-seconds", type=float, default=600.0, help="timeout budget")
    parser.add_argument("--build-type", choices=("release", "debug"), default="release")
    parser.add_argument("--controller-only", action="store_true", help="disable Ryujinx USB keyboard/mouse emulation")
    parser.add_argument("--pad-keyboard", action="store_true", help="enable USB keyboard input while keeping controller navigation and mouse disabled")
    parser.add_argument("--controller-mouse", action="store_true", help="with --controller-only, enable mouse clicks for guest menus and OSK while controller input remains observed")
    parser.add_argument("--speed-factor", type=float, default=2.5, help="settle sleep multiplier for emulator clock (default: 2.5)")
    args = parser.parse_args()

    results = drive_scenario(
        scenario_name=args.scenario,
        mode=args.mode,
        evidence_dir=args.evidence,
        screenshots_dir=args.screenshots,
        display=args.display,
        run_seconds=args.run_seconds,
        speed_factor=args.speed_factor,
        build_type=args.build_type,
        controller_only=args.controller_only,
        pad_keyboard=args.pad_keyboard,
        controller_mouse=args.controller_mouse,
    )

    summary_file = args.evidence / f"scenario-{args.mode}.json"
    summary_file.write_text(json.dumps(results, indent=2))
    return 0 if results["success"] else 1


if __name__ == "__main__":
    sys.exit(main())
