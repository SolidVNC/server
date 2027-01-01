#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Operate the settings window on Linux, with a server in user mode.
#   $1  The directory with solidvnc-server and solidvnc-server-window.
#   $2  The directory for the screenshots.
# The program solidvnc-gateway must be in the path.
# PROBE_PASSWORD gives the password of the current user, for the chat and the files.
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
click "$settings" 223 132
import -window root "$pictures/settings.png"
click "$settings" 147 43
click "$settings" 34 113
import -window root "$pictures/sign-in.png"
click "$settings" 227 43
click "$settings" 47 226
import -window root "$pictures/desktop.png"
click "$settings" 352 43
click "$settings" 35 236
import -window root "$pictures/radius.png"
click "$settings" 305 343
wait_for "The window did not save the user." has_setting "permissions = $(id -un):view+keyboard+mouse+chat+send-files+get-files+sound+print"

echo "Chat with a connected user"
wait_for "The server did not start again." has_state "condition = ready"
has_setting 'kerberos = on' || fail "The window did not save the sign-in method."
has_setting 'radius-ask = on' || fail "The window did not save the use of RADIUS."
has_setting 'own-desktop = on' || fail "The window did not save the own desktops."
# The chat must also open if the window is only an icon.
click 'SolidVNC Server' 603 12
wait_for "The window did not close." is_closed
PROBE_USER=$(id -un) "$programs/sendkeys" 127.0.0.1::5993 wait=1000 'chat=Can you help me?' wait=10000 >"$bar/chat.txt" & client=$!
chat='SolidVNC Server chat'
wait_for "The chat did not open." xdotool search --onlyvisible --name "^$chat\$"
sleep 1
click "$chat" 100 265
xdotool type 'Yes, I see your screen.'
xdotool key Return
wait_for "The user did not get the answer." grep -qx 'chat : Yes, I see your screen.' "$bar/chat.txt"
sleep 0.5
import -window root "$pictures/chat.png"
touch "$bar/click"
wait_for "The icon did not open the window." is_open
wait "$client"

echo "Send a file to a connected user"
mkdir "$bar/home"
head -c 3000000 /dev/urandom >"$bar/report.bin"
HOME="$bar/home" PROBE_USER=$(id -un) "$programs/sendkeys" 127.0.0.1::5993 files=1 >"$bar/files.txt" & client=$!
wait_for "The user did not connect." has_state 'file-guest = .*'
sleep 1
click 'SolidVNC Server' 585 43
xdotool key f
wait_for "The dialog for files did not open." xdotool search --onlyvisible --name '^Open$'
sleep 1
xdotool key alt+n
xdotool type "$bar/report.bin"
sleep 0.5
import -window root "$pictures/files.png"
xdotool key Return
wait "$client"
cmp "$bar/report.bin" "$bar/home/Downloads/report.bin" || fail "The user did not get the file."

echo "Record the session"
PROBE_USER=$(id -un) "$programs/sendkeys" 127.0.0.1::5993 wait=8000 >/dev/null & client=$!
wait_for "The user did not connect." has_state 'guest = .*'
sleep 1
click 'SolidVNC Server' 585 43
xdotool key r
wait_for "The recording did not start." has_state 'recording = on'
sleep 0.5
import -window root "$pictures/recording.png"
wait "$client"
has_recording() { tail -qc 8 "$SOLIDVNC_CONFIG_DIR"/recordings/* | grep -q SVNCEND; }
wait_for "The recording did not end with the session." has_recording

echo "Use a gateway"
echo 'a secret key' >"$bar/access-key"
mkdir "$bar/gateway"
solidvnc-gateway -data "$bar/gateway" -listen 127.0.0.1:5994 -access-key-file "$bar/access-key" >"$bar/gateway.log" 2>&1 & jobs+=($!)
click 'SolidVNC Server' 585 43
xdotool key s
wait_for "The settings did not open." xdotool search --onlyvisible --name "^$settings\$"
sleep 1
click "$settings" 302 43
click "$settings" 183 131
xdotool type '127.0.0.1::5994'
xdotool key Tab
xdotool type 'a secret key'
import -window root "$pictures/gateway-settings.png"
click "$settings" 305 343
wait_for "The server did not find the gateway." has_state 'new-gateway-signature = .*'
sleep 1
import -window root "$pictures/gateway-question.png"
if has_state 'code = .*'; then fail "The server used a gateway that nobody accepted."; fi
xdotool key y
wait_for "The server has no code." has_state 'code = .*'
click 'SolidVNC Server' 585 43
xdotool key t
wait_for "The server has no code for one connection." has_state 'one-time-code = .*'
sleep 1
import -window root "$pictures/gateway.png"

echo "Stop the server"
kill "${jobs[1]}"
wait "${jobs[1]}" || true
sleep 2
import -window root "$pictures/not-started.png"
kill -0 "$window" || fail "The window ended."
echo "PASSED"
