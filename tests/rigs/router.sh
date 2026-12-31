#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Connect to the server from a different network, through a router that the
# server controls. There are three networks: a home with the server, the
# router, and the internet with the client. The router
# program is miniupnpd, which many real routers use. The script needs
# miniupnpd (nftables), nft, ip and Xvfb.
#
# Usage: router.sh BUILD_DIRECTORY
#
# SOLIDVNC_TEST_USER and SOLIDVNC_TEST_PASSWORD give the account. The caller
# must be the administrator.
set -euo pipefail

build=$(realpath "$1")
source "$(dirname "$0")/networks.sh"
port=5996
internet=11.0.0.9
outside=11.0.0.5

add_networks home router internet
connect router lan 192.168.77.1/24 home eth0 192.168.77.2/24
connect router wan $outside/24 internet eth0 $internet/24
in_network home ip route add default via 192.168.77.1
make_router router
start_screen 96

# Connect through the router with one method.
#   $1  The name of the method.
#   $2  The value of enable_upnp for miniupnpd.
#   $3  The value of enable_natpmp. It is also for PCP.
examine() {
  cat >"$work/miniupnpd.conf" <<CONF
ext_ifname=wan
listening_ip=lan
enable_upnp=$2
enable_pcp_pmp=$3
enable_natpmp=$3
secure_mode=yes
uuid=6d5a9f3e-4f0b-4f0e-9d4c-0a4d8a9f7c11
allow 1024-65535 192.168.77.0/24 1024-65535
deny 0-65535 0.0.0.0/0 0-65535
CONF
  ip netns exec sv-router miniupnpd -d -f "$work/miniupnpd.conf" -P "$work/miniupnpd.pid" >"$work/router.log" 2>&1 & local router=$!
  programs+=($router)
  sleep 1
  start_server --port=$port --router-port=on
  wait_for_state '^\(internet-address\|router-problem\)'
  state | grep -qx "internet-address = $outside $port" || fail "$1 did not open the port: $(state | grep router)"
  in_network internet "$build/vncprobe" $outside::$port >"$work/client.log" 2>&1 || fail "The client cannot connect with $1."
  grep -q "address=\"$internet\"" "$work/server.log" || fail 'The connection did not come from the internet.'
  kill "$server"
  wait "$server" || true
  if in_network internet timeout 3 "$build/vncprobe" $outside::$port >/dev/null 2>&1; then fail "$1 did not close the port."; fi
  in_network router nft list chain inet filter prerouting_miniupnpd | grep -q dnat && fail "$1 did not remove the rule."
  kill $router
  wait $router || true
  echo "$1: passed"
}

examine 'PCP' no yes
examine 'UPnP' yes no
echo PASSED
