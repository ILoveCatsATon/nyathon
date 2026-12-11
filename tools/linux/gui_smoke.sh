#!/bin/sh
# Smoke test of the gui module's X11 backend with a real window.
# Run from the repo root after `make`, under an X server, with xdotool installed:
#     xvfb-run -a -s "-noreset" sh tools/linux/gui_smoke.sh
# (-noreset: a plain xvfb-run server resets whenever its last client leaves and refuses connections for a
# moment; the backend keeps a connection open, but other X clients started here, like xdotool, may race it.)
# Part 1 opens tools/linux/gui_smoke.nya, clicks its text box, types "héllo" and presses Escape; the
# script must print the keys, the mouse button, the typed text and exit 0 within 10 s.
# Part 2 runs it with DISPLAY empty: the clear "can't open a window" error, a non-zero exit, within 5 s.
# Part 3 does the same with DISPLAY naming a server that isn't there (:4321).
# Prints "gui smoke: PASS" (exit 0) or "gui smoke: FAIL: ..." with the program's output (exit 1).
set -u
NYA=${NYA:-build/nyathon}
SCRIPT=tools/linux/gui_smoke.nya
tmp=$(mktemp -d) || exit 1
trap 'rm -rf "$tmp"' EXIT

fail() {
    echo "gui smoke: FAIL: $*"
    for f in "$tmp"/out*; do [ -f "$f" ] && sed 's/^/  | /' "$f"; done
    exit 1
}
expect_line() { grep -qxF -- "$1" "$tmp/out" || fail "no line '$1' in the output"; }

[ -x "$NYA" ] || fail "$NYA not found (run make first)"
[ -n "${DISPLAY:-}" ] || fail "DISPLAY is not set (run it under xvfb-run -a -s \"-noreset\")"
command -v xdotool >/dev/null 2>&1 || fail "xdotool not found"

# ---- part 1: a real window, real input ----
timeout 10 "$NYA" "$SCRIPT" >"$tmp/out" 2>&1 </dev/null &
pid=$!
wid=$(timeout 5 xdotool search --sync --onlyvisible --name '^Nyathon smoke$' 2>/dev/null | head -n 1)
if [ -z "$wid" ]; then
    kill "$pid" 2>/dev/null
    wait "$pid" 2>/dev/null
    fail "the window never appeared"
fi
xdotool mousemove --window "$wid" 30 30 click 1   # a real click focuses the text box
xdotool windowfocus --sync "$wid"                  # keyboard focus (there is no window manager)
LC_ALL=C.UTF-8 xdotool type --delay 40 'héllo'
xdotool key Escape
wait "$pid"
code=$?
[ "$code" -eq 124 ] && fail "the program did not end within 10 s"
[ "$code" -eq 0 ] || fail "exit code $code"
expect_line "mouse_down: left 30 30"
expect_line "mouse_up: left 30 30"
expect_line "key: h"
expect_line "key_up: h"
expect_line "key: l"
expect_line "key: o"
expect_line "text: héllo"
expect_line "key: escape"
expect_line "done"

# ---- part 2: no display ----
DISPLAY= timeout 5 "$NYA" "$SCRIPT" >"$tmp/out2" 2>&1 </dev/null
code=$?
[ "$code" -eq 124 ] && fail "with no display the program did not end within 5 s"
[ "$code" -ne 0 ] || fail "with no display the exit code was 0"
grep -qF "Can't open a window: no display found (is DISPLAY set?)." "$tmp/out2" ||
    fail "with no display: no 'Can't open a window' message"

# ---- part 3: DISPLAY names a server that isn't there ----
DISPLAY=:4321 timeout 5 "$NYA" "$SCRIPT" >"$tmp/out3" 2>&1 </dev/null
code=$?
[ "$code" -eq 124 ] && fail "with an unreachable display the program did not end within 5 s"
[ "$code" -ne 0 ] || fail "with an unreachable display the exit code was 0"
grep -qF "Can't open a window: the X display ':4321' can't be reached" "$tmp/out3" ||
    fail "with an unreachable display: no 'can't be reached' message"

echo "gui smoke: PASS"
