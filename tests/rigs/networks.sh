# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Functions for rigs that need more than one network and a server in one of
# them. The networks are only in the kernel, and have no connection to the real
# internet. Thus each address is permitted. Use this file with "source". The
# caller must be the administrator, and must set the variable "build".
#
# SOLIDVNC_TEST_USER and SOLIDVNC_TEST_PASSWORD give the account.

user=$SOLIDVNC_TEST_USER
export PROBE_USER=$user PROBE_PASSWORD=$SOLIDVNC_TEST_PASSWORD
work=$(mktemp -d)
programs=()
networks=()

# Stop the programs, and remove the networks.
finish() {
  kill "${programs[@]}" 2>/dev/null || true
  for name in "${networks[@]}"; do ip netns del "sv-$name" 2>/dev/null || true; done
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

# Make networks.
#   $@  The names.
add_networks() {
  local name
  for name in "$@"; do
    ip netns add "sv-$name"
    networks+=("$name")
    in_network "$name" ip link set lo up
  done
}

# Operate a program in one of the networks. Do not use this function with "&",
# because the number of the job is then not the number of the program.
#   $1  The network.
#   $@  The program.
in_network() { ip netns exec "sv-$1" "${@:2}"; }

# Connect two networks with a cable.
#   $1 $2 $3  The first network, the name of its plug, and its address.
#   $4 $5 $6  The same for the second network.
connect() {
  ip link add "$2" netns "sv-$1" type veth peer name "$5" netns "sv-$4"
  in_network "$1" ip address add "$3" dev "$2"
  in_network "$4" ip address add "$6" dev "$5"
  in_network "$1" ip link set "$2" up
  in_network "$4" ip link set "$5" up
}

# Make a home router from a network with the plugs "lan" and "wan". It stops the connections from the internet.
#   $1  The network.
make_router() {
  in_network "$1" sh -c 'echo 1 >/proc/sys/net/ipv4/ip_forward'
  in_network "$1" nft -f - <<'RULES'
table inet filter {
  # Without this rule, a packet that comes too early keeps its port busy. Home routers have it.
  chain input {
    type filter hook input priority 0; policy accept;
    iifname "wan" ct state != established drop
  }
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
}

# Make two homes, "home" and "office". Each one has a router, with the addresses 11.0.0.5 and 11.0.0.6 on the network "internet".
#   $1  The address of a computer on the internet.
make_two_homes() {
  add_networks internet router home router2 office
  in_network internet ip link add net type bridge
  in_network internet ip address add $1/24 dev net
  in_network internet ip link set net up
  connect router wan 11.0.0.5/24 internet port1 0.0.0.0/32
  connect router2 wan 11.0.0.6/24 internet port2 0.0.0.0/32
  in_network internet ip link set port1 master net
  in_network internet ip link set port2 master net
  connect router lan 192.168.77.1/24 home eth0 192.168.77.2/24
  connect router2 lan 192.168.78.1/24 office eth0 192.168.78.2/24
  in_network home ip route add default via 192.168.77.1
  in_network office ip route add default via 192.168.78.1
  make_router router
  make_router router2
}

# Start a screen without a monitor, for the server.
#   $1  The number.
start_screen() {
  export DISPLAY=:$1
  Xvfb "$DISPLAY" -screen 0 800x600x24 -ac >/dev/null 2>&1 & programs+=($!)
  for _ in {1..50}; do [ -S "/tmp/.X11-unix/X$1" ] && break; sleep 0.1; done
}

# Start the server in the network "home". Its number goes to the variable "server".
#   $@  The arguments.
start_server() {
  ip netns exec sv-home setpriv --reuid "$user" --regid "$(id -g "$user")" --init-groups \
    env SOLIDVNC_CONFIG_DIR="$work/settings" "$work/server" "$@" >"$work/server.log" 2>&1 &
  server=$!
  programs+=("$server")
}

# Give a command to the server.
#   $@  The arguments.
command_server() {
  setpriv --reuid "$user" --regid "$(id -g "$user")" --init-groups \
    env SOLIDVNC_CONFIG_DIR="$work/settings" "$work/server" "$@"
}

# Get the state of the server.
state() { command_server --state 2>/dev/null || true; }

# Wait until the state of the server has a line, for a maximum of 15 seconds.
#   $1  The pattern.
wait_for_state() {
  for _ in {1..150}; do
    if state | grep -q "$1"; then return; fi
    sleep 0.1
  done
  fail "The state of the server has no line with $1."
}
