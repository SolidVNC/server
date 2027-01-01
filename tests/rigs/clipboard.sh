#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Copy text between a client and a Wayland desktop. The script needs
# wl-clipboard. Use it only with wayland.sh:
#
#   wayland.sh DESKTOP clipboard.sh PROGRAM_DIRECTORY [KEYSYM...]
#
# KEYSYM gives the keys that answer the prompt of the desktop, for press.
# SOLIDVNC_TEST_USER and SOLIDVNC_TEST_PASSWORD give the account.
set -euo pipefail

programs=$1
shift
port=5993
export PROBE_USER=$SOLIDVNC_TEST_USER PROBE_PASSWORD=$SOLIDVNC_TEST_PASSWORD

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

if [ $# -gt 0 ]; then "$programs/press" 5 - "$@" & jobs+=($!); fi
"$programs/solidvnc-server" --port=$port "--permissions=$PROBE_USER:normal" >"$work/log" 2>&1 & jobs+=($!)
for _ in {1..300}; do grep -qs ' started ' "$work/log" && break; sleep 0.1; done

# The text must stay on the clipboard after the user left.
# On GNOME, wl-clipboard needs a keyboard, which starts with the first key.
"$programs/vncprobe" -k x -c 'from the client' 127.0.0.1::$port >"$work/probe" || fail 'The client cannot connect.'
text=$(timeout 5 wl-paste --no-newline) || true
[ "$text" = 'from the client' ] || fail "The desktop received: $text"

"$programs/vncprobe" -q 3000 127.0.0.1::$port >"$work/probe" & client=$!
sleep 1.5
# This text is longer than the memory of a pipe.
{ printf 'from the desktop '; head -c 200000 /dev/zero | tr '\0' x; } | wl-copy
wait "$client"
[ "$(grep -o 'clipboard: from the desktop x*' "$work/probe" | wc -c)" = 200029 ] || fail 'The client did not get the clipboard.'
if grep -q ' problem ' "$work/log"; then fail 'The log has a problem.'; fi
echo 'PASSED'
