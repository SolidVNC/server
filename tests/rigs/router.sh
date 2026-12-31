#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Connect to the server from a different network, through a router that the
# server controls. The script makes three small networks in the kernel: a home
# with the server, the router, and the internet with the client. The router
# program is miniupnpd, which many real routers use. The script needs
# miniupnpd (nftables), nft, ip and Xvfb.
#
# Usage: router.sh BUILD_DIRECTORY
#
# SOLIDVNC_TEST_USER and SOLIDVNC_TEST_PASSWORD give the account. The caller
# must be the administrator.
set -euo pipefail

build=$(realpath "$1")
user=$SOLIDVNC_TEST_USER
export VNC_USER=$user VNC_PASSWORD=$SOLIDVNC_TEST_PASSWORD DISPLAY=:96
port=5996
# These networks have no connection to the real internet, thus each address is permitted.
internet=11.0.0.9
outside=11.0.0.5

work=$(mktemp -d)
programs=()
# Stop the programs, and remove the networks.
finish() {
  kill "${programs[@]}" 2>/dev/null || true
  for name in home router internet; do ip netns del "sv-$name" 2>/dev/null || true; done
  rm -rf "$work"
}
trap finish EXIT
chmod 755 "$work"
install -m 755 "$build/solidvnc-server" "$work/server"
install -d -m 700 -o "$user" "$work/settings"

# Stop with a message and the logs.
#   $1  The message.
fail() {
  echo "FAILED: $1"
  tail -n 50 "$work"/*.log
  exit 1
}

# Operate a program in one of the networks.
#   $1  The network.
#   $@  The program.
in_network() { ip netns exec "sv-$1" "${@:2}"; }

for name in home router internet; do
  ip netns add "sv-$name"
  in_network $name ip link set lo up
done
ip link add lan netns sv-router type veth peer name eth0 netns sv-home
ip link add wan netns sv-router type veth peer name eth0 netns sv-internet
in_network home ip address add 192.168.77.2/24 dev eth0
in_network router ip address add 192.168.77.1/24 dev lan
in_network router ip address add $outside/24 dev wan
in_network internet ip address add $internet/24 dev eth0
in_network home ip link set eth0 up
in_network router ip link set lan up
in_network router ip link set wan up
in_network internet ip link set eth0 up
in_network home ip route add default via 192.168.77.1
in_network router sh -c 'echo 1 >/proc/sys/net/ipv4/ip_forward'
in_network router nft -f - <<'RULES'
table inet filter {
  chain forward {
    type filter hook forward priority 0; policy drop;
    ct state established,related accept
    iifname "lan" accept
    jump miniupnpd
  }
  chain miniupnpd { }
  chain prerouting { type nat hook prerouting priority -100; jump prerouting_miniupnpd; }
  chain postrouting { type nat hook postrouting priority 100; oifname "wan" masquerade; jump postrouting_miniupnpd; }
  chain prerouting_miniupnpd { }
  chain postrouting_miniupnpd { }
}
RULES
Xvfb "$DISPLAY" -screen 0 800x600x24 -ac >/dev/null 2>&1 & programs+=($!)
for _ in {1..50}; do [ -S /tmp/.X11-unix/X96 ] && break; sleep 0.1; done

# Start the server program as the user of the test.
#   $@  The arguments.
server() {
  setpriv --reuid "$user" --regid "$(id -g "$user")" --init-groups env SOLIDVNC_CONFIG_DIR="$work/settings" "$work/server" "$@"
}

# Get the state of the server.
state() { server --state 2>/dev/null || true; }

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
  # Without the function in_network, the number of the job is the number of the program.
  ip netns exec sv-router miniupnpd -d -f "$work/miniupnpd.conf" -P "$work/miniupnpd.pid" >"$work/router.log" 2>&1 & local router=$!
  programs+=($router)
  sleep 1
  ip netns exec sv-home setpriv --reuid "$user" --regid "$(id -g "$user")" --init-groups \
    env SOLIDVNC_CONFIG_DIR="$work/settings" "$work/server" --port=$port --router-port=on >"$work/server.log" 2>&1 &
  local server=$!
  programs+=($server)
  for _ in {1..150}; do
    if state | grep -q '^\(internet-address\|router-problem\)'; then break; fi
    sleep 0.1
  done
  state | grep -qx "internet-address = $outside $port" || fail "$1 did not open the port: $(state | grep router)"
  in_network internet "$build/vncprobe" $outside::$port >"$work/client.log" 2>&1 || fail "The client cannot connect with $1."
  grep -q "address=\"$internet\"" "$work/server.log" || fail 'The connection did not come from the internet.'
  kill $server
  wait $server || true
  if in_network internet timeout 3 "$build/vncprobe" $outside::$port >/dev/null 2>&1; then fail "$1 did not close the port."; fi
  in_network router nft list chain inet filter prerouting_miniupnpd | grep -q dnat && fail "$1 did not remove the rule."
  kill $router
  wait $router || true
  echo "$1: passed"
}

examine 'PCP' no yes
examine 'UPnP' yes no
echo PASSED
