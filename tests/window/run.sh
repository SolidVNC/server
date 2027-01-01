#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Operate the settings window on Linux, with a server in user mode.
#   $1  The directory with solidvnc-server and solidvnc-server-window.
#   $2  The directory for the screenshots.
set -euo pipefail
programs=$(cd "$1" && pwd)
mkdir -p "$2"
pictures=$(cd "$2" && pwd)
# The icon of the window needs a D-Bus session.
if [ -z "${SOLIDVNC_BUS:-}" ]; then SOLIDVNC_BUS=1 exec dbus-run-session -- "$0" "$programs" "$pictures"; fi
rig=$(cd "$(dirname "$0")" && pwd)
export DISPLAY=:93 SOLIDVNC_CONFIG_DIR
SOLIDVNC_CONFIG_DIR=$(mktemp -d)
jobs=()
trap 'kill "${jobs[@]}" 2>/dev/null || true; rm -rf "$SOLIDVNC_CONFIG_DIR" "${bar:-}"' EXIT

# Stop with a message.
#   $1  The message.
fail() {
  import -window root "$pictures/failure.png" || true
  echo "FAILED: $1"
  exit 1
}

# Wait for a condition, at most 15 seconds.
#   $1  The message for a failure.
#   $@  The command.
wait_for() {
  local message=$1
  shift
  for _ in $(seq 75); do
    if "$@" >/dev/null 2>&1; then return; fi
    sleep 0.2
  done
  fail "$message"
}

# Tell if the state of the server has a line.
#   $1  The line.
has_state() { "$programs/solidvnc-server" --state | grep -qx "$1"; }

# Tell if the file with the settings has a line.
#   $1  The line.
has_setting() { grep -qx "$1" "$SOLIDVNC_CONFIG_DIR/server.conf"; }

# Click a position of a window.
#   $1  The title of the window.
#   $2  The distance from the left side.
#   $3  The distance from the top.
click() {
  local window
  window=$(xdotool search --onlyvisible --name "^$1\$" | tail -n 1)
  xdotool mousemove --window "$window" "$2" "$3" click 1
  sleep 0.5
}

Xvfb "$DISPLAY" -screen 0 1100x800x24 >/dev/null 2>&1 & jobs+=($!)
wait_for "There is no X server." xdotool getmouselocation
"$programs/solidvnc-server" --port=5993 & jobs+=($!)
wait_for "The server did not start." has_state "condition = ready"
bar=$(mktemp -d)
python3 "$rig/bar.py" "$bar" & jobs+=($!)
"$programs/solidvnc-server-window" & window=$!; jobs+=($window)
wait_for "The window did not open." xdotool search --onlyvisible --name '^SolidVNC Server$'
sleep 2
import -window root "$pictures/summary.png"

echo "Close the window, and open it from the icon"
is_open() { xdotool search --onlyvisible --name '^SolidVNC Server$'; }
is_closed() { ! is_open; }
wait_for "The bar has no icon." grep -qx 'SolidVNC Server: Ready' "$bar/tip.txt"
cp "$bar/icon.ppm" "$pictures/icon.ppm"
click 'SolidVNC Server' 603 12
wait_for "The window did not close." is_closed
kill -0 "$window" || fail "The window ended."
touch "$bar/click"
wait_for "The icon did not open the window." is_open
sleep 1

echo "Add a user in the settings"
click 'SolidVNC Server' 585 43
xdotool key s
settings='SolidVNC Server settings'
wait_for "The settings did not open." xdotool search --onlyvisible --name "^$settings\$"
sleep 1
click "$settings" 107 43
click "$settings" 84 289
xdotool type "$(id -un)"
click "$settings" 236 288
click "$settings" 223 167
import -window root "$pictures/settings.png"
click "$settings" 275 343
wait_for "The window did not save the user." has_setting "permissions = $(id -un):view+keyboard+mouse"

echo "Stop the server"
wait_for "The server did not start again." has_state "condition = ready"
kill "${jobs[1]}"
wait "${jobs[1]}" || true
sleep 2
import -window root "$pictures/not-started.png"
kill -0 "$window" || fail "The window ended."
echo "PASSED"
