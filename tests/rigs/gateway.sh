#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Connect to the server from a different home with a code. Each home has its own
# router, which stops the connections from the internet. The real gateway program
# operates on the internet of the test. The script needs solidvnc-gateway, nft,
# ip and Xvfb.
#
# Usage: gateway.sh BUILD_DIRECTORY
#
# SOLIDVNC_TEST_USER and SOLIDVNC_TEST_PASSWORD give the account. The caller
# must be the administrator.
set -euo pipefail

build=$(realpath "$1")
source "$(dirname "$0")/networks.sh"
gateway=11.0.0.1
make_two_homes $gateway
start_screen 97
mkdir "$work/gateway"
echo 'a secret key' >"$work/access-key"
ip netns exec sv-internet solidvnc-gateway -data "$work/gateway" -listen $gateway:5990 -access-key-file "$work/access-key" \
  >"$work/gateway.log" 2>&1 & programs+=($!)

# Connect from the office with a code. The time is short, because a sign-in must not wait for DNS.
#   $1  The code.
visit() {
  in_network office env PROBE_GATEWAY=$gateway PROBE_GATEWAY_KEY='a secret key' timeout 10 "$build/sendkeys" "$1" wait=500 >"$work/client.log" 2>&1
}

# Change settings, and wait until the server uses them.
#   $@  The settings, as options.
change() {
  local before
  before=$(grep -c ' started ' "$work/server.log")
  command_server --change "$@"
  for _ in {1..150}; do
    if [ "$(grep -c ' started ' "$work/server.log")" -gt "$before" ]; then return; fi
    sleep 0.1
  done
  fail 'The server does not use the new settings.'
}

# Get a value from the state of the server.
#   $1  The name.
value() { state | sed -n "s/^$1 = //p"; }

start_server --port=5995
wait_for_state 'condition = ready'
if state | grep -q gateway; then fail 'The server uses a gateway without a setting.'; fi

echo '== A new gateway'
change "--gateway=$gateway" '--gateway-key=a secret key'
wait_for_state '^new-gateway-signature = '
if state | grep -q '^code'; then fail 'The server trusts a gateway that nobody accepted.'; fi
change "--gateway-signature=$(value new-gateway-signature)"
wait_for_state '^code = '
code=$(value code)

echo '== The permanent code'
visit "$code" || fail 'The client cannot connect with the permanent code.'
grep -q 'connected address="gateway"' "$work/server.log" || fail 'The log does not have the connection.'
if PROBE_PASSWORD=wrong visit "$code"; then fail 'The server accepts a wrong password.'; fi

echo '== A one-time code'
once=$(command_server --one-time-code)
state | grep -qx "one-time-code = $once" || fail 'The state does not have the code.'
visit "$once" || fail 'The client cannot connect with the one-time code.'
if visit "$once"; then fail 'The code is good for two connections.'; fi
command_server --one-time-code >/dev/null
command_server --remove-code
for _ in {1..50}; do [ -z "$(value one-time-code)" ] && break; sleep 0.1; done
[ -z "$(value one-time-code)" ] || fail 'The server does not remove the code.'

echo '== The code stays the same after a start'
change --idle-minutes=60
wait_for_state "^code = $code"
visit "$code" || fail 'The client cannot connect after a change of the settings.'

echo '== A different gateway'
change --gateway=11.0.0.9
if grep -q '^gateway-signature = .' "$work/settings/server.conf"; then fail 'The server keeps the signature of the old gateway.'; fi
if grep -q 'a secret key' "$work/server.log"; then fail 'The log has the access key.'; fi
echo PASSED
