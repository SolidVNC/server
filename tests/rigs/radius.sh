#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Sign in with the password of this computer, and then with a RADIUS server.
# The RADIUS server is FreeRADIUS. It asks for a code. The script needs
# freeradius, Xvfb and xterm.
#
# Usage: radius.sh BUILD_DIRECTORY
#
# SOLIDVNC_TEST_USER and SOLIDVNC_TEST_PASSWORD give the account. The script
# must start as root.
set -euo pipefail

build=$(realpath "$1")
export PROBE_USER=$SOLIDVNC_TEST_USER PROBE_PASSWORD=$SOLIDVNC_TEST_PASSWORD DISPLAY=:93
port=5992
# The package of FreeRADIUS starts a service, which uses the ports 1812, 1813 and 18120.
radius_port=18129
secret=$(head -c 12 /dev/urandom | xxd -p)
code=271828
work=$(mktemp -d)
programs=()
server=
trap 'kill "${programs[@]}" $server 2>/dev/null || true; wait; rm -rf "$work"' EXIT

# Stop with a message and the logs.
#   $1  The message.
fail() {
  echo "FAILED: $1"
  tail -n 40 "$work"/*.log
  exit 1
}

# Wait for a condition, at most 30 seconds.
#   $1  The message for a failure.
#   $@  The command.
wait_for() {
  local message=$1
  shift
  for _ in {1..150}; do
    if "$@" >/dev/null 2>&1; then return; fi
    sleep 0.2
  done
  fail "$message"
}

# Start the server, and stop the one before it.
#   $@  The options.
start_server() {
  if [ -n "$server" ]; then kill "$server"; wait "$server" || true; fi
  SOLIDVNC_CONFIG_DIR=$work/settings "$build/solidvnc-server" --port=$port "--permissions=$PROBE_USER:normal" \
    --radius-server=127.0.0.1::$radius_port --radius-seconds=5 "$@" >"$work/server.log" 2>&1 & server=$!
  wait_for 'The server did not start.' grep -q ' started ' "$work/server.log"
}

# Connect, and answer the question with a code.
#   $1  The code.
connect() { PROBE_CODE=$1 "$build/sendkeys" 127.0.0.1::$port wait=100 >"$work/client.log" 2>&1; }

# This server asks for the code after a correct password. It also accepts the code in the place of the password.
mkdir "$work/radius" "$work/settings"
cat >"$work/radius/radiusd.conf" <<END
logdir = $work
run_dir = $work
pidfile = $work/radius.pid
libdir = /usr/lib/freeradius
security {
  require_message_authenticator = yes
}
client here {
  ipaddr = 127.0.0.1
  secret = $secret
}
modules {
  always reject {
    rcode = reject
  }
  always handled {
    rcode = handled
  }
}
server default {
  listen {
    type = auth
    ipaddr = 127.0.0.1
    port = $radius_port
  }
  authorize {
    if (&User-Name != "$PROBE_USER" || &NAS-Identifier != "SolidVNC" || &Calling-Station-Id != "127.0.0.1") {
      reject
    }
    if (&User-Password == "$code") {
      update control {
        Auth-Type := Accept
      }
    }
    elsif (!&State && &User-Password == "$PROBE_PASSWORD") {
      update control {
        Response-Packet-Type := Access-Challenge
      }
      update reply {
        Reply-Message := "Type the code from your telephone"
        State := 0x2a
      }
      handled
    }
    else {
      update reply {
        Reply-Message := "The code is wrong"
      }
      reject
    }
  }
}
END
"$(command -v freeradius || command -v radiusd)" -f -l stdout -xx -d "$work/radius" >"$work/radius.log" 2>&1 & programs+=($!)
wait_for 'The RADIUS server did not start.' grep -q 'Ready to process requests' "$work/radius.log"
Xvfb "$DISPLAY" -screen 0 640x480x24 -ac -noreset >/dev/null 2>&1 & programs+=($!)
wait_for 'There is no X server.' test -S /tmp/.X11-unix/X93
xterm -e sleep 100 & programs+=($!)

echo '== The RADIUS server asks for a code'
start_server "--radius-secret=$secret"
connect $code || fail 'The user cannot sign in with a code.'
grep -q 'question: Answer' "$work/client.log" || fail 'The client did not get the question.'
if connect 000000; then fail 'A wrong code works.'; fi
grep -q 'refused the user. The code is wrong' "$work/server.log" || fail 'The log does not have the cause.'
if "$build/vncprobe" 127.0.0.1::$port >"$work/client.log" 2>&1; then fail 'A client connects without a code.'; fi
before=$(grep -c 'Received Access-Request' "$work/radius.log")
if PROBE_PASSWORD=wrong connect $code; then fail 'A wrong password works.'; fi
[ "$(grep -c 'Received Access-Request' "$work/radius.log")" = "$before" ] || fail 'The RADIUS server got a question after a wrong password.'

echo '== SolidVNC asks for a code'
start_server "--radius-secret=$secret" --radius-ask=on
before=$(grep -c 'Sent Access-Challenge' "$work/radius.log")
connect $code || fail 'The user cannot sign in with a code.'
grep -q 'question: Code' "$work/client.log" || fail 'The client did not get the question.'
[ "$(grep -c 'Sent Access-Challenge' "$work/radius.log")" = "$before" ] || fail 'The RADIUS server got the password.'

echo '== The secret is wrong'
start_server --radius-secret=different
if connect $code; then fail 'A wrong secret works.'; fi
grep -q 'The RADIUS server did not answer' "$work/server.log" || fail 'The log does not have the cause.'
for text in "$PROBE_PASSWORD" "$secret" $code; do
  if grep -qF "$text" "$work/server.log"; then fail 'The log has a secret.'; fi
done
cat "$work/server.log"
echo PASSED
