#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Share monitors with different scales on sway, and add one while a client is
# connected. Use this script only with wayland.sh:
#
#   wayland.sh sway monitors.sh PROGRAM_DIRECTORY
#
# SOLIDVNC_TEST_USER and SOLIDVNC_TEST_PASSWORD give the account.
set -euo pipefail

programs=$1
port=5994
export PROBE_USER=$SOLIDVNC_TEST_USER PROBE_PASSWORD=$SOLIDVNC_TEST_PASSWORD
SWAYSOCK=$(echo "$XDG_RUNTIME_DIR"/sway-ipc.*)
export SWAYSOCK

work=$(mktemp -d)
mkdir "$work/settings"
export SOLIDVNC_CONFIG_DIR=$work/settings
jobs=()
trap 'kill "${jobs[@]}" 2>/dev/null || true; rm -rf "$work"' EXIT

# Stop with a message, the log of the server and the text of the client.
#   $1  The message.
fail() {
  echo "FAILED: $1"
  cat "$work/log" "$work/probe" 2>/dev/null
  exit 1
}

# Move the pointer of the client, and examine which window gets the keyboard.
#   $1  The position in the picture.
#   $2  The title of the window.
points_to() {
  "$programs/sendkeys" 127.0.0.1::$port "move=$1" wait=500 >/dev/null
  swaymsg -t get_tree >"$work/tree"; python3 -c "
import json, sys
def focused(node):
    return node['name'] if node['focused'] else next(filter(None, map(focused, node['nodes'])), None)
name = focused(json.load(open('$work/tree')))
sys.exit(name != '$2' and f'The pointer at $1 is on {name}.')" || fail "The pointer does not go to $2."
}

"$programs/solidvnc-server" --port=$port "--permissions=$PROBE_USER:normal" >"$work/log" 2>&1 & jobs+=($!)
for _ in {1..100}; do grep -qs ' started ' "$work/log" && break; sleep 0.1; done

"$programs/vncprobe" -q 6000 127.0.0.1::$port >"$work/probe" & client=$!
sleep 1
# The second monitor is on the left side, and has a scale of 2.
swaymsg -q create_output
swaymsg -q -- output HEADLESS-2 resolution 800x600 scale 2 position -400 0
wait "$client"
cat "$work/probe"
grep -q 'size: 1280x720, 1 screens' "$work/probe" || fail 'The client did not get the first monitor.'
grep -q 'size: 2080x720, 2 screens' "$work/probe" || fail 'The client did not get the second monitor.'

# Two windows share the second monitor. Each one uses 200 units, thus 400 pixels.
swaymsg -q focus output HEADLESS-2
for name in left right; do
  zenity --info --title "$name" --text "$name" 2>/dev/null & jobs+=($!)
  sleep 2
  swaymsg -q "[title=$name] floating disable"
done
points_to 390,300 left
points_to 410,300 right
echo 'PASSED'
