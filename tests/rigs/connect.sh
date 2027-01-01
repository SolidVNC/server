#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Start the server on the desktop of this computer, and connect to it with an
# account of the computer. The script operates on macOS, and on Windows with
# the shell of Git. For Linux, use server.sh.
#
# Usage: connect.sh PROGRAM_DIRECTORY [PICTURE]
#
# SOLIDVNC_TEST_USER and SOLIDVNC_TEST_PASSWORD give the account.
set -euo pipefail

programs=$1
picture=${2:-}
port=5995
export PROBE_USER=$SOLIDVNC_TEST_USER PROBE_PASSWORD=$SOLIDVNC_TEST_PASSWORD

work=$(mktemp -d)
mkdir "$work/settings"
export SOLIDVNC_CONFIG_DIR=$work/settings
# Windows programs need a path with a drive.
if command -v cygpath >/dev/null; then SOLIDVNC_CONFIG_DIR=$(cygpath -w "$work/settings"); fi
server=

# Stop the server, and wait for its end. If not, the next server finds that one already operates.
clean_up() {
  if [ -n "$server" ]; then
    kill "$server" 2>/dev/null || true
    wait "$server" 2>/dev/null || true
  fi
  rm -rf "$work"
}
trap clean_up EXIT

# Stop with a message, the log of the server and the text of the client.
#   $1  The message.
fail() {
  echo "FAILED: $1"
  cat "$work/log" "$work/probe" 2>/dev/null
  exit 1
}

"$programs/solidvnc-server" --port=$port --encryption=require-256 "--permissions=$PROBE_USER:normal" >"$work/log" 2>&1 &
server=$!
# A Wayland desktop can ask for the permission first.
for _ in {1..600}; do grep -qs ' started ' "$work/log" && break; sleep 0.1; done

cd "$work"
"$OLDPWD/$programs/vncprobe" -b 256 -m 100,100 -o picture.ppm 127.0.0.1::$port >probe 2>&1 || fail 'The client cannot connect.'
[ -z "$picture" ] || cp picture.ppm "$OLDPWD/$picture"
grep -q '256-bit' probe || fail 'The connection does not have 256-bit encryption.'
colors=$(tail -c +20 picture.ppm | xxd -p -c 3 | sort -u | sed -n 1,5p)
[ "$(wc -l <<<"$colors")" -gt 1 ] || fail "The picture has only the color $colors."
if [ -x "$OLDPWD/$programs/sendkeys" ]; then
  "$OLDPWD/$programs/sendkeys" 127.0.0.1::$port move=300,300 wait=1000 pointer || fail 'The client cannot move the pointer.'
fi
if PROBE_PASSWORD=wrong "$OLDPWD/$programs/vncprobe" 127.0.0.1::$port >probe 2>&1; then fail 'A wrong password works.'; fi
grep -q ' sign-in-failed ' log || fail 'The log does not have the wrong password.'
cat log
echo 'PASSED'
