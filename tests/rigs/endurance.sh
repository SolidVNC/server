#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Connect many times, and make sure that the server does not use more memory,
# files or threads at the end. Strangers also send wrong data, and open many
# connections while a user connects. The script needs Xvfb, xterm and python3.
#
# Usage: endurance.sh BUILD_DIRECTORY [ROUNDS]
#
# ROUNDS is the number of connections of a user, divided by 4. The usual value
# is 50. SOLIDVNC_TEST_USER and SOLIDVNC_TEST_PASSWORD give the account. The
# caller must be the administrator.
set -euo pipefail

build=$(realpath "$1")
rounds=${2:-50}
export PROBE_USER=$SOLIDVNC_TEST_USER PROBE_PASSWORD=$SOLIDVNC_TEST_PASSWORD DISPLAY=:91
port=5991
work=$(mktemp -d)
programs=()
trap 'kill "${programs[@]}" 2>/dev/null || true; wait; rm -rf "$work"' EXIT

# Stop with a message and the log.
#   $1  The message.
fail() {
  echo "FAILED: $1"
  tail -n 40 "$work"/log "$work"/client*
  exit 1
}

# Connect as the user, and wait for the picture.
#   $1  A name for the log.
connect() { timeout 30 "$build/sendkeys" 127.0.0.1::$port wait=100 >"$work/client-$1" 2>&1; }

# Measure the server: the memory in kilobytes, the open files and the threads.
#   $1  The name of the array for the result.
measure() {
  # The last connection needs a short time to end.
  sleep 2
  local -n result=$1
  # shellcheck disable=SC2034
  result=("$(awk '/^VmRSS/ { print $2 }' "/proc/$server/status")" "$(find "/proc/$server/fd" -type l | wc -l)"
    "$(awk '/^Threads/ { print $2 }' "/proc/$server/status")")
  echo "$1: ${result[0]} KB, ${result[1]} files, ${result[2]} threads"
}

# Connect four clients at the same time, again and again.
#   $1  The number of the rounds.
use_server() {
  local clients
  for ((round = 0; round < $1; ++round)); do
    clients=()
    for number in 1 2 3 4; do connect $number & clients+=($!); done
    for client in "${clients[@]}"; do wait "$client" || fail 'A client cannot connect.'; done
  done
}

Xvfb "$DISPLAY" -screen 0 800x600x24 -ac -noreset >/dev/null 2>&1 & programs+=($!)
for _ in {1..50}; do [ -S /tmp/.X11-unix/X91 ] && break; sleep 0.1; done
xterm -e sh -c 'while :; do date; sleep 0.2; done' & programs+=($!)
mkdir "$work/settings"
SOLIDVNC_CONFIG_DIR=$work/settings "$build/solidvnc-server" --port=$port "--permissions=$PROBE_USER:normal" \
  >"$work/log" 2>&1 & server=$!
programs+=("$server")
for _ in {1..300}; do grep -qs ' started ' "$work/log" && break; sleep 0.1; done

use_server 10
measure before
use_server "$rounds"

echo '== Strangers send wrong data'
python3 - $port <<'END'
import os, random, socket, sys
# Each list has the answers to the messages of the server, up to the start of the encryption.
hello, encrypt, version = b"RFB 003.008\n", b"\x13", b"\0\2"
method = lambda: random.choice([260, 261, 262]).to_bytes(4, "big")
for number in range(600):
    steps = [[], [b""], [os.urandom(200)], [hello, os.urandom(3)], [hello, encrypt, os.urandom(50)],
             [hello, encrypt, version, method() + os.urandom(60)]][number % 6]
    try:
        with socket.create_connection(("127.0.0.1", int(sys.argv[1])), 5) as stream:
            for step in steps:
                stream.recv(100)
                stream.sendall(step)
    except OSError:
        pass  # The server closed the connection.
END

echo '== Strangers use all connections'
python3 - $port >"$work/strangers" <<'END' & programs+=($!)
import socket, sys, time
address = ("127.0.0.1", int(sys.argv[1]))
# This connection is the oldest one, but it comes from a different computer.
other = socket.create_connection(address, 30)
other.recv(100)
streams = [socket.create_connection(address, 30, ("127.0.0.2", 0)) for _ in range(200)]
# The server closes a connection with an end or a reset. An open connection gives no data.
other.settimeout(3)
try:
    other.recv(100)
    print("closed", flush=True)
except TimeoutError:
    print("open", flush=True)
except OSError:
    print("closed", flush=True)
print("ready", flush=True)
time.sleep(60)
END
strangers=$!
for _ in {1..300}; do grep -qs ready "$work/strangers" && break; sleep 0.1; done
grep -q open "$work/strangers" || fail 'Strangers stop a connection from a different computer.'
connect last || fail 'Strangers stop the user.'
kill "$strangers"
measure after

# The system library keeps some memory for the next connections.
[ $((after[0] - before[0])) -lt 8000 ] || fail 'The server uses more memory after each connection.'
[ $((after[1] - before[1])) -lt 3 ] || fail 'The server does not close files.'
[ $((after[2] - before[2])) -lt 3 ] || fail 'The server does not end threads.'
[ "$(wc -l <"$work/log")" -lt $((rounds * 8 + 300)) ] || fail 'Strangers fill the log.'
kill -TERM "$server"
wait "$server" || fail 'The server did not stop correctly.'
echo PASSED
