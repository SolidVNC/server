# Start a computer that sleeps

A client cannot connect to a computer that sleeps. But most network cards can
start the computer when they get a special message, the "magic packet"
(Wake-on-LAN). The SolidVNC client can send this message.

## How it operates

1. A user signs in. The server sends the hardware address and the network of
   each network card to the client.
2. The client keeps the addresses with the saved connection.
3. Later, the computer sleeps. The user tells the client to wake it.
4. The client sends the message to all its local networks. The computer starts,
   and the user connects as usual.

The message contains no password. Each device in the local network can send it.
It only starts the computer. The user must sign in as usual.

The server sends the addresses only to users who signed in. It sends only real
network cards that are connected to an IPv4 network, with a maximum of 8. Cards
of a VPN or of a virtual network cannot wake a computer.

## Conditions

- The client is in the same local network as the computer. Routers and gateways
  usually do not send this message to a different network.
- The computer has electrical power.
- A network cable is the safest connection. Many computers cannot wake through
  Wi-Fi.
- The user connected one time with the SolidVNC client while the computer was
  on.

## Prepare Windows

1. Open the setup program of the computer (BIOS or UEFI). If there is a function
   with a name such as "Wake on LAN", switch it on.
2. Open the Device Manager, and then the properties of the network card.
3. On the tab "Power Management", select "Allow this device to wake the
   computer". Also select "Only allow a magic packet to wake the computer".
4. If the tab "Advanced" has the item "Wake on Magic Packet", enable it.

Not all network cards have all of these items.

Use sleep or hibernation, not "Shut down". Windows 10 and 11 do not prepare the
network card at a shutdown with "fast startup". Refer to
[the description by Microsoft](https://learn.microsoft.com/en-US/troubleshoot/windows-client/setup-upgrade-and-drivers/wake-on-lan-feature).

## Prepare macOS

| Computer | Where to find the setting |
| --- | --- |
| Desktop | System Settings > Energy > "Wake for network access" |
| Laptop | System Settings > Battery > Options > "Wake for network access" |

A Mac wakes from sleep only, and not after a shutdown. Refer to
[the description by Apple](https://support.apple.com/guide/mac-help/mchle41a6ccd/mac).

## Prepare Linux

1. Switch on the function in the setup program of the computer, as for Windows.
2. Find the name of the network card with `ip link`, for example `enp3s0`.
3. Examine the card:

   ```sh
   sudo ethtool enp3s0 | grep Wake-on
   ```

   If "Supports Wake-on" contains the letter `g`, the card can wake the
   computer. If "Wake-on" is `d`, the function is off.
4. Switch it on. With NetworkManager, this command also keeps the setting after
   a restart. Use the name of your connection from `nmcli connection`:

   ```sh
   sudo nmcli connection modify "Wired connection 1" 802-3-ethernet.wake-on-lan magic
   sudo nmcli connection up "Wired connection 1"
   ```

   Without NetworkManager, use `sudo ethtool -s enp3s0 wol g` after each start.

If the IPv4 address is on a network bridge and not on the card, the server does
not send the card.

## If the computer does not wake

- Put the computer to sleep, and look at the lights of its network connector. If
  they are off, the card has no power and cannot get the message.
- Connect one time again after you change the network card or the network. The
  client then gets the new addresses.
