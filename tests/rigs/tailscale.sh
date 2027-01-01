#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Connect to the server from a different home through Tailscale. Each home has
# its own router, which stops the connections from the internet. The test does
# not use an account of Tailscale: headscale, a free control server, operates
# on the internet of the test. The script needs tailscaled, tailscale,
# headscale, openssl, nft, ip and Xvfb.
#
# Usage: tailscale.sh BUILD_DIRECTORY
#
# SOLIDVNC_TEST_USER and SOLIDVNC_TEST_PASSWORD give the account. The caller
# must be the administrator.
set -euo pipefail

build=$(realpath "$1")
source "$(dirname "$0")/networks.sh"
port=5995
control=11.0.0.1
# The networks of the test have no web proxy.
export NO_PROXY=${NO_PROXY:+$NO_PROXY,}$control no_proxy=${no_proxy:+$no_proxy,}$control

add_networks internet router home router2 office
in_network internet ip link add net type bridge
in_network internet ip address add $control/24 dev net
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
start_screen 97

# The relay of Tailscale needs a certificate.
openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:P-256 -nodes -days 2 -subj /CN=$control \
  -addext "subjectAltName=IP:$control" -keyout "$work/key.pem" -out "$work/cert.pem" 2>/dev/null
cat >"$work/headscale.yaml" <<CONF
server_url: https://$control:8443
listen_addr: $control:8443
grpc_listen_addr: 127.0.0.1:50443
metrics_listen_addr: 127.0.0.1:9090
tls_cert_path: $work/cert.pem
tls_key_path: $work/key.pem
noise: { private_key_path: $work/noise.key }
prefixes: { v4: 100.64.0.0/10, v6: "fd7a:115c:a1e0::/48", allocation: sequential }
database: { type: sqlite, sqlite: { path: $work/headscale.db } }
dns: { magic_dns: false, override_local_dns: false, base_domain: test.internal }
disable_check_updates: true
unix_socket: $work/headscale.sock
derp:
  urls: []
  auto_update_enabled: false
  server:
    enabled: true
    region_id: 999
    region_code: test
    region_name: test
    verify_clients: false
    stun_listen_addr: $control:3478
    private_key_path: $work/derp.key
    ipv4: $control
CONF
headscale() { in_network internet headscale --config "$work/headscale.yaml" "$@"; }
ip netns exec sv-internet headscale --config "$work/headscale.yaml" serve >"$work/headscale.log" 2>&1 & programs+=($!)
for _ in {1..50}; do [ -S "$work/headscale.sock" ] && break; sleep 0.2; done
headscale users create test >/dev/null
key=$(headscale preauthkeys create --user 1 --reusable --expiration 1h | tail -n 1)

for name in home office; do
  mkdir "$work/$name"
  SSL_CERT_FILE="$work/cert.pem" ip netns exec "sv-$name" tailscaled --statedir="$work/$name" \
    --socket="$work/$name.sock" --port=41641 --no-logs-no-support >"$work/tailscaled-$name.log" 2>&1 & programs+=($!)
  for _ in {1..50}; do [ -S "$work/$name.sock" ] && break; sleep 0.2; done
  in_network $name timeout 40 tailscale --socket="$work/$name.sock" up --login-server=https://$control:8443 --authkey="$key" \
    --hostname=$name --accept-dns=false >"$work/up.log" 2>&1 || fail "$name cannot use Tailscale."
done
address=$(in_network home tailscale --socket="$work/home.sock" ip -4)

start_server --port=$port
wait_for_state 'condition = ready'
state | grep -qx "tailscale-address = $address" || fail 'The server does not show its Tailscale address.'
if in_network office timeout 5 "$build/vncprobe" 11.0.0.5::$port >/dev/null 2>&1; then fail 'The router lets the client through.'; fi
in_network office timeout 60 "$build/vncprobe" "$address::$port" >"$work/client.log" 2>&1 || fail 'The client cannot connect.'
grep connected "$work/server.log"
grep -q "address=\"$(in_network office tailscale --socket="$work/office.sock" ip -4)\"" "$work/server.log" ||
  fail 'The connection did not come through Tailscale.'
echo PASSED
