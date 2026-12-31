#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Connect to the server on a real X11 desktop: sign in with an account of the
# computer, type a text, and look at the picture. The script needs Xvfb and xterm.
#
# Usage: server.sh BUILD_DIRECTORY
#
# SOLIDVNC_TEST_USER and SOLIDVNC_TEST_PASSWORD give the account. The caller
# must be the administrator, because the server operates as this user.
set -euo pipefail

build=$(realpath "$1")
user=$SOLIDVNC_TEST_USER
export VNC_USER=$user VNC_PASSWORD=$SOLIDVNC_TEST_PASSWORD DISPLAY=:95
port=5995
text='Hello, World! {a+B} "C" ~5% _x_'

work=$(mktemp -d)
programs=()
trap 'kill "${programs[@]}" 2>/dev/null || true; rm -rf "$work"' EXIT
chmod 755 "$work"
install -m 755 "$build/solidvnc-server" "$work/server"
install -d -m 700 -o "$user" "$work/settings"

# Stop with a message and the log of the server.
#   $1  The message.
fail() {
  echo "FAILED: $1"
  cat "$work/log"
  exit 1
}

Xvfb "$DISPLAY" -screen 0 800x600x24 -ac >/dev/null 2>&1 & programs+=($!)
for _ in {1..50}; do [ -S /tmp/.X11-unix/X95 ] && break; sleep 0.1; done
xterm -geometry 80x20+0+0 -e "cat > $work/typed" & programs+=($!)

setpriv --reuid "$user" --regid "$(id -g "$user")" --init-groups \
  env SOLIDVNC_CONFIG_DIR="$work/settings" "$work/server" --port=$port --encryption=require-256 \
  >"$work/log" 2>&1 & programs+=($!)
for _ in {1..50}; do grep -qs ' started ' "$work/log" && break; sleep 0.1; done

probe=$(find "$build" -name vncprobe -type f | head -1)
[ -n "$probe" ] || fail 'There is no vncprobe. Build the target test_service.'
"$probe" -b 256 -m 100,100 -k "$text"$'\n' -o "$work/picture.ppm" 127.0.0.1::$port | tee "$work/probe"
grep -q '256-bit' "$work/probe" || fail 'The connection does not have 256-bit encryption.'
[ "$(cat "$work/typed")" = "$text" ] || fail "The desktop received: $(cat "$work/typed")"
# The terminal is white, and the rest of the desktop is black.
[ "$(head -c 15 "$work/picture.ppm" | head -2 | tail -1)" = '800 600' ] || fail 'The picture has a wrong size.'
tail -c +16 "$work/picture.ppm" | od -An -v -tx1 -w3 | sort -u | grep -q 'ff ff ff' || fail 'The picture is empty.'

if VNC_PASSWORD=wrong "$probe" 127.0.0.1::$port >"$work/probe"; then fail 'A wrong password works.'; fi
grep -q ' sign-in-failed ' "$work/log" || fail 'The log does not have the wrong password.'
if grep -qF "$SOLIDVNC_TEST_PASSWORD" "$work/log"; then fail 'The log has the password.'; fi
[ "$(stat -c %a "$work/settings/server.key")" = 600 ] || fail 'Other users can read the key.'

kill -TERM "${programs[-1]}"
wait "${programs[-1]}" || fail 'The server did not stop correctly.'
grep -q ' stopped' "$work/log" || fail 'The server did not write its stop to the log.'
cat "$work/log"
echo 'PASSED'
