#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Sign in with a ticket of a real Kerberos server, and without a password.
#
# Usage: single_sign_on.sh BUILD_DIRECTORY
#
# The script of the core starts the Kerberos server. It needs krb5-kdc,
# krb5-admin-server, krb5-user and Xvfb.
set -euo pipefail

build=$(realpath "$1")
if [ -z "${SOLIDVNC_KERBEROS_USER:-}" ]; then
  core=$(sed -n 's/^solidvnc-core_SOURCE_DIR:STATIC=//p' "$build/CMakeCache.txt")
  exec "$core/tests/interop/kerberos.sh" "$0" "$build"
fi

port=5997
export DISPLAY=:97
work=$(mktemp -d)
programs=()
trap 'kill "${programs[@]}" 2>/dev/null || true; rm -rf "$work"' EXIT

# Stop with a message and the log of the server.
#   $1  The message.
fail() {
  echo "FAILED: $1"
  cat "$work/log"
  exit 1
}

# Start the server, and wait until it is ready.
#   $1  The setting "permissions".
#   $@  More options.
start_server() {
  SOLIDVNC_CONFIG_DIR="$work/settings" "$build/solidvnc-server" --port=$port --kerberos=on --permissions="$@" \
    >"$work/log" 2>&1 & server=$!; programs+=($server)
  for _ in {1..50}; do grep -qs ' started ' "$work/log" && return; sleep 0.1; done
  fail 'The server did not start.'
}

# Stop the server.
stop_server() { kill "$server"; wait "$server" || true; }

# Connect with the ticket of the user.
connect() { PROBE_KERBEROS=localhost "$build/sendkeys" 127.0.0.1::$port wait=100; }

Xvfb "$DISPLAY" -screen 0 640x480x24 -ac -noreset >/dev/null 2>&1 & programs+=($!)
for _ in {1..50}; do [ -S /tmp/.X11-unix/X97 ] && break; sleep 0.1; done

start_server "$SOLIDVNC_KERBEROS_USER:view" --password=off
connect || fail 'The user cannot sign in with a ticket.'
grep -q " connected .*user=\"$SOLIDVNC_KERBEROS_USER\"" "$work/log" || fail 'The log does not have the user.'
if PROBE_USER=root PROBE_PASSWORD=wrong "$build/vncprobe" 127.0.0.1::$port >"$work/probe" 2>&1; then
  fail 'A client without a ticket connects.'
fi
stop_server
cat "$work/log"

# Each person of the realm can have a ticket, thus an entry for all users is not sufficient.
start_server '*:admin'
if connect; then fail 'A user without an entry connects.'; fi
grep -q "refused .*user=\"$SOLIDVNC_KERBEROS_USER\" detail=\"This user has no permission" "$work/log" ||
  fail 'The log does not tell the cause.'
stop_server
cat "$work/log"
echo 'PASSED'
