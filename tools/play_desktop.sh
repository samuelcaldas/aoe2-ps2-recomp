#!/usr/bin/env bash
# Runs the PC game on a private virtual display and drives it one command at a time.
#
# Usage: tools/play_desktop.sh start [release|debug] | click X Y | move X Y | key NAME | shot NAME | log [N] | stop
#   Coordinates are window pixels (640x448). Keys are xdotool names.
# Env: game settings (PS2X_GS_BACKEND, AOE2_LOG_FPS, PS2X_GS_RECORD, ...) are passed to the game by `start`.
#      AOE2_PLAY_DATA overrides the game data folder, e.g. to use another memory card.
#      AOE2_PLAY_BINARY overrides the executable; AOE2_PLAY_SESSION separates concurrent sessions.
# Output: build/desktop-validation/play-<session>/{game.log,*.png}
# Example: PS2X_GS_BACKEND=gles AOE2_LOG_FPS=1 tools/play_desktop.sh start && tools/play_desktop.sh shot boot
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
session=$root/build/desktop-validation/play-${AOE2_PLAY_SESSION:-default}

fail() { echo "play_desktop: $*" >&2; exit 1; }

is_running() { [[ -f $session/$1.pid ]] && kill -0 "$(<"$session/$1.pid")" 2>/dev/null; }

stop_one() {
    is_running "$1" || return 0
    kill "$(<"$session/$1.pid")" 2>/dev/null || true
    for _ in {1..20}; do is_running "$1" || return 0; sleep 0.25; done
    kill -9 "$(<"$session/$1.pid")" 2>/dev/null || true
}

start() {
    local binary=${AOE2_PLAY_BINARY:-$root/build/docker-desktop-${1:-release}/aoe2_game}
    [[ -x $binary ]] || fail "game executable not found: $binary"
    is_running game && fail "a game is already running; stop it first"
    mkdir -p "$session"
    rm -f "$session/display"
    Xvfb -displayfd 3 -screen 0 640x448x24 -nolisten tcp 3>"$session/display" >/dev/null 2>&1 &
    echo $! >"$session/display-server.pid"
    for _ in {1..40}; do [[ -s $session/display ]] && break; sleep 0.25; done
    [[ -s $session/display ]] || fail "Xvfb did not start"
    cd "${AOE2_PLAY_DATA:-$root/game/SLES-50282}"
    DISPLAY=:$(<"$session/display") AOE2_WINDOW_WIDTH=640 AOE2_WINDOW_HEIGHT=448 \
        setsid "$binary" "$PWD/AOK.ELF" "$PWD/aoe2.iso" >"$session/game.log" 2>&1 3>&- </dev/null &
    echo $! >"$session/game.pid"
    echo "started; log: $session/game.log"
}

drive() {
    is_running game || fail "no game is running"
    DISPLAY=:$(<"$session/display")
    export DISPLAY
    case $1 in
        click) xdotool mousemove "$2" "$3" sleep 0.3 mousedown 1 sleep 0.15 mouseup 1 ;;
        move) xdotool mousemove "$2" "$3" ;;
        key) xdotool keydown "$2" sleep 0.15 keyup "$2" ;;
        shot) xwd -root -silent | convert xwd:- "$session/$2.png"; echo "$session/$2.png" ;;
    esac
}

case ${1:-} in
    start) start "${2:-release}" ;;
    click | move) [[ $# -eq 3 ]] || fail "$1 needs X Y"; drive "$@" ;;
    key | shot) [[ $# -eq 2 ]] || fail "$1 needs a name"; drive "$@" ;;
    log) tail -n "${2:-20}" "$session/game.log" ;;
    stop) stop_one game; stop_one display-server ;;
    *) sed -n '2,10p' "$0"; exit 2 ;;
esac
