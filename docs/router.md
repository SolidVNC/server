# Connections from the internet

A home router stops connections from the internet. This page tells about two
methods to connect from a different network. A third method is a
[gateway with codes](gateway.md).

## Tailscale

Tailscale connects your computers through a private network. It is the
recommended method, because the router needs no change and strangers cannot
find the server.

1. Install Tailscale on the two computers, and sign in to the same network.
2. In the window of the server, select **Other ways to connect**.
3. Type the address with the note "Tailscale" in the client.

The server needs no setting for this. It recognizes the addresses in
`100.64.0.0/10` and `fd7a:115c:a1e0::/48`.

## An open port of the router

If the setting `router-port` is `on`, the server asks the router to open a
port. The window then shows the address for clients on the internet.

- The setting is `off` at first. Each computer on the internet can then try to
  sign in, thus use long passwords. Refer to [Access to the server](access.md)
  for the limit of wrong passwords.
- If the setting `encryption` is `optional`, the server does not open the port.
- If a different computer uses the port at the router, the server selects a
  different one. Then type the full address from the window, with the port.

The server tries these methods and uses the first one that works:

| Method | Document | Notes |
| --- | --- | --- |
| PCP | RFC 6887 | UDP port 5351 of the router |
| NAT-PMP | RFC 6886 | UDP port 5351 of the router |
| UPnP | Internet Gateway Device 1 and 2 | The services `WANIPConnection` and `WANPPPConnection` |

- The port stays open for one hour. The server does this again after half of
  the time, and closes the port when it stops.
- Some UPnP routers know no time limit. If the computer has a power failure,
  the port of such a router stays open until the server starts and stops again.
- If there is an error, the server tries again after one minute.
- The server uses only IPv4 for this.

The server accepts only answers from the address of the router. The router
cannot send the server to a different computer.

## If the router does not open the port

| Message | Solution |
| --- | --- |
| There is no router. | Connect the computer to the network. |
| The router does not answer. | Turn on UPnP or NAT-PMP in the settings of the router, or open the port manually. |
| The router refuses, or does not permit this computer to open a port. | Examine the settings of the router. |
| The router has no address on the internet of its own. | The internet provider shares one address between its customers. Use Tailscale. |

## Tests

The tests make small networks in the Linux kernel, without a connection to the
real internet.

- `tests/rigs/router.sh` has a real router program between the server and the
  client. It opens the port with PCP and with UPnP, connects from the outside,
  and makes sure that the port closes.
- `tests/rigs/tailscale.sh` has two homes, and each one has a router that stops
  connections. The real Tailscale program connects them. The free program
  headscale replaces the control server of Tailscale.
