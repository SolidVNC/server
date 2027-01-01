#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Make a policy for the computer, and examine the settings of a server in user
# mode. The script must start as root, and needs Xvfb. It replaces
# /etc/solidvnc/policy/server.conf, thus use it only on a test machine.
#
# Usage: policy.sh BUILD_DIRECTORY
#
# SOLIDVNC_TEST_USER gives the account of the server.
set -euo pipefail

build=$(realpath "$1")
user=$SOLIDVNC_TEST_USER
policy=/etc/solidvnc/policy/server.conf
display=:93
work=$(mktemp -d)
programs=()
trap 'kill "${programs[@]}" 2>/dev/null || true; rm -rf "$work" "$policy"' EXIT
chmod 755 "$work"
install -m 755 "$build/solidvnc-server" "$work/server"
install -d -m 700 -o "$user" "$work/settings"
# The service makes this directory with the same rights.
install -d -m 711 /etc/solidvnc
install -d -m 755 /etc/solidvnc/policy

# Stop with a message and the log of the server.
#   $1  The message.
fail() {
  echo "FAILED: $1"
  cat "$work/log"
  exit 1
}

# Start the server program as the user, in the place of this shell. Use it in a subshell.
#   $@  The options.
server() {
  exec setpriv --reuid "$user" --regid "$(id -g "$user")" --init-groups env -i PATH="$PATH" DISPLAY=$display \
    HOME="$work/settings" XDG_RUNTIME_DIR="$work/settings" SOLIDVNC_CONFIG_DIR="$work/settings" "$work/server" "$@"
}

# Wait until the state of the server has a line.
#   $1  The line, as a regular expression.
wait_state() {
  for _ in {1..300}; do
    if (server --state) 2>/dev/null | grep -qx "$1"; then return; fi
    sleep 0.1
  done
  (server --state) || true
  fail "The state has no line \"$1\"."
}

Xvfb $display -screen 0 640x480x24 -ac -noreset >/dev/null 2>&1 & programs+=($!)
for _ in {1..50}; do [ -S /tmp/.X11-unix/X93 ] && break; sleep 0.1; done

printf '# A policy\nport = 5993\nencryption = require-256\n' >"$policy"
server --port=5901 >"$work/log" 2>&1 & programs+=($!)
wait_state 'port = 5993'
wait_state 'encryption = require-256'

if (server --change --encryption=optional) 2>"$work/refused"; then fail 'The user changed a locked setting.'; fi
grep 'Your organization manages the setting "encryption".' "$work/refused" || fail 'The user does not get the cause.'
(server --change --notify=off) || fail 'The user cannot change a different setting.'
wait_state 'condition = ready'
grep -qx 'notify = off' "$work/settings/server.conf" || fail 'The file does not have the change.'
grep -qx 'encryption = require' "$work/settings/server.conf" || fail 'The policy is in the file of the user.'

echo 'Change the policy while the server operates'
printf 'port = 5994\n' >"$policy"
wait_state 'port = 5994'
echo 'Make an error in the policy'
printf 'port = 5994\npermisions = alice:view\n' >"$policy"
wait_state 'condition = problem'
(server --state) | grep '^problem = '
if "$build/vncprobe" 127.0.0.1::5994 2>/dev/null; then fail 'The server operates with an incorrect policy.'; fi
echo 'Hide the policy from the user'
chmod 700 /etc/solidvnc
wait_state 'problem = .*cannot read.*'
chmod 711 /etc/solidvnc
printf 'port = 5994\n' >"$policy"
wait_state 'condition = ready'

cat "$work/log"
echo 'PASSED'
