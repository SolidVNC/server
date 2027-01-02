# The server program

`solidvnc-server` has two modes.

| Mode | Use |
| --- | --- |
| User mode | Shares the desktop of the user that starts it, until this user logs off |
| Service mode | Starts with the computer, and also shares the logon screen and the lock screen |

## Start the server in user mode

1. On Linux and macOS, install the PAM file. Refer to [Access to the server](access.md).
2. Start `solidvnc-server` in a terminal on the desktop.
3. If the desktop asks, permit the server to share the screen and to use the
   keyboard and the mouse. On GNOME, also turn on **Allow Remote Interaction**.
   The desktop remembers your answer.
4. Write down the catchphrase. It shows the client that this is the correct computer.
5. Connect with a VNC client. Use the user name and the password of the computer.

To change a setting, write `--name=value`, for example `--port=5901`. The option
`--help` shows all settings. The file `server.conf` keeps settings. Refer to
[Server settings](settings.md).

## Install the service on Windows

1. Put the program in a directory that only administrators can change, for
   example `C:\Program Files\SolidVNC`.
2. Open a terminal as an administrator.
3. Start `solidvnc-server --install`.
4. Write down the catchphrase.

The installation makes these changes:

- It adds the service `SolidVNCServer`, which starts with the computer.
- It adds a rule for the program to the firewall of Windows.
- It sets the policy `SoftwareSASGeneration` to 1, if there is no value. This
  permits a service to press Ctrl+Alt+Delete.
- If `solidvnc-logon.dll` is in the directory of the program, the installation
  adds it to the logon screen. Refer to [The logon screen](#the-logon-screen).

`solidvnc-server --uninstall` removes the service, the firewall rule and
the library. The settings and the policy stay.

## Install the service on Linux

The computer must have systemd and a graphical logon screen.

1. Put the program in a directory that only root can change, for example
   `/usr/local/sbin`.
2. Start `sudo solidvnc-server --install`.
3. Write down the catchphrase.

The installation adds the service `solidvnc-server.service`. It also adds the
files `solidvnc` and `solidvnc-desktop` to `/etc/pam.d`, if there are none. To see the activity log, use
`journalctl -u solidvnc-server`. `sudo solidvnc-server --uninstall` removes
the service.

If the monitor shows a text console, the client gets no new picture.

The service can also give each user an own desktop, without a monitor. Refer to
[Own desktops](own-desktops.md).

## Install the service on macOS

1. Put the program in a directory that only root can change, for example
   `/usr/local/sbin`.
2. Start `sudo solidvnc-server --install`.
3. Write down the catchphrase.
4. Open System Settings, then Privacy & Security. Permit `solidvnc-server` for
   Screen & System Audio Recording and for Accessibility.

The installation adds the service `com.solidvnc.server`, and the helper
`com.solidvnc.server.helper` for each user and for the logon screen.
`sudo solidvnc-server --uninstall` removes them.

## The settings of the service

Change the settings in [the window](window.md), or with a command:

    solidvnc-server --change --port=5901

Only an administrator can change the service. The server then starts again and
disconnects the users. If you edit the file `server.conf`, start the command
`--install` again. If the setting `permissions` is empty, only
the administrators of the computer can connect.

## Connect from a different network

Use Tailscale, or let the server open a port of the router. Refer to
[Connections from the internet](router.md). With a gateway, a client can also
[connect with a code](gateway.md).

## Start a computer that sleeps

The SolidVNC client can wake the computer in the local network. Refer to
[Start a computer that sleeps](waking.md).

## Examine and control a server that operates

| Command | Result |
| --- | --- |
| `--state` | Shows the state, the addresses, the catchphrase and the connected users |
| `--change --name=value` | Changes one or more settings |
| `--disconnect` | Disconnects all users |
| `--one-time-code` | Gets [a code for one connection](gateway.md) from the gateway, and shows it |
| `--remove-code` | Removes this code |
| `--start-recording` | Records the session, until the last user disconnects |
| `--stop-recording` | Ends the recording |

These commands go to the service. If there is no service, they go to the
server in user mode. If the server cannot start, for example because a
different program uses the port, it tries again each 5 seconds.

## Compression

If the viewer is also SolidVNC, the server compresses the picture with zstd. It
uses a maximum of 8 MB for each viewer, or 2 MB in a 32-bit program, and also 2
to 12 MB for the tables of zstd. Other viewers select a standard encoding. Refer
to [the zstd encoding](https://github.com/SolidVNC/core/blob/main/docs/zstd-encoding.md).

## Chat

A connected user and the person at the computer can send messages to each other.
The client must be SolidVNC, and the connection must be encrypted. The user must have the
permission `chat`. Refer to [Access to the server](access.md).

- The person at the computer reads and writes in [the window](window.md#chat).
- Each other connected user with the permission gets the messages too.
- If nobody can read a message, the server tells the author.
- The server does not write the messages to the activity log. It keeps them only
  in a [recording](#recording).

## Files

A connected user with the permission `send-files` can send files and folders to
the computer. The person at the computer can send files to all connected users
who have the permission `get-files`. Refer to [The settings window](window.md#files).

- The server puts the files in the directory for downloads of the person at the
  computer. It does not replace a file that is there.
- No side can look at the directories of the other side.
- While nobody is logged on at the computer, the files wait.
- On Windows, the files also wait while the computer is locked, and during an
  administrator question.
- If a different person logs on, the transfers stop.
- On macOS, the system asks the person one time if the server can use the
  directory for downloads. Allow this.
- After a lost connection, the viewer can offer the same file again. The
  transfer then continues from its last position.
- The activity log has the name of each file and the name of the user.

## Sound

A connected user with the permission `sound` hears the sound of the computer.
The server records it only while a viewer plays it.

| System | Method |
| --- | --- |
| Windows Vista and later | WASAPI |
| macOS 13 and later | ScreenCaptureKit, with the permission Screen & System Audio Recording |
| Linux | PulseAudio, or PipeWire with its PulseAudio functions. The library `libpulse-simple` is necessary. |

Other systems send no sound. The computer also plays the sound.

## Printing

A program of this computer can print on the printer of the connected user.
Refer to [Printing](printing.md).

## Recording

The server can write the picture, the pointer, the sound and the chat to a file.
It writes no keys, no passwords and no clipboard. But a password that the screen
shows is in the picture.

- **For one session:** select **Record the session** in the menu of
  [the window](window.md), or use `--start-recording`. In service mode, this
  needs an administrator.
- **For each session:** set [`record = on`](settings.md).

The recording starts when a user is connected, and ends when the last user
disconnects. Each recording has its own file, with the date and the time (UTC)
as its name. SolidVNC shows such a file. Its name ends with `.svr`. On Linux and macOS, only the account of
the server can read it. On Windows, the directory selects who can read it. The
file has no encryption, and the server does not remove old files.

The sound is in the file only while a connected user hears it.

**The connected users know about the recording.** SolidVNC shows it. For other
VNC programs, the server adds a text to the name of the computer, which most
programs show in their title. If a program possibly does not show it, the
person at the computer gets a message, and must tell the user. In some
countries, the law says that you must ask each person before you record.

**A user can also record**, but only with the permission `record`. The person at
the computer sees this in the window, and gets a message. This is a rule for
correct programs: no server can prevent a recording with a camera or with a
different program.

If the disk is full, the recording ends and the session continues. The activity
log has the start and the end of each recording.

[Session recordings](https://github.com/SolidVNC/core/blob/main/docs/session-recordings.md)
gives the file format.

## The logon screen

The user signs in to the server with the name and the password of the
computer. If the setting `pass-sign-in` is `on` and the user can use the
keyboard, the server also uses this sign-in for the computer:

| System | The lock screen of the same user | The logon screen |
| --- | --- | --- |
| Windows Vista and later | Unlocks | Logs on |
| Linux | Unlocks, if the desktop obeys `loginctl` | The user types the password |
| macOS | The helper types the password | The user types the password |

- If a different user locked the computer, the sign-in has no effect.
- On Windows, the library `solidvnc-logon.dll` does this work. Its type must
  agree with Windows: use the 64-bit library for 64-bit Windows, and the ARM64
  library for Windows on ARM.
- A message on the logon screen of Windows, for example about an incorrect
  password, stops the sign-in. Thus the helper presses the space bar to close the
  message, and then the Backspace key. If there is no message, the two keys have
  no effect.
- The library offers the sign-in to Windows every 3 seconds. After 15 seconds, it
  stops and removes the password from the memory.
- The server keeps the password only until this work is complete, for a maximum
  of 35 seconds. It never writes the password to a file.

## The helper of the service

A service cannot open a desktop, thus it starts a helper. Refer to
[The channel between the service and the helper](helper-channel.md).

| System | Desktop | Account of the helper |
| --- | --- | --- |
| Windows | The desktop of a user | This user |
| Windows | The logon screen, the lock screen and the administrator question | `SYSTEM` |
| Linux | The desktop and the lock screen of a user | This user |
| Linux | The logon screen | The account of the logon screen, for example `gdm` |
| macOS | The desktop and the lock screen of a user | This user |
| macOS | The logon screen | `root` |

When the monitor shows a desktop for a different account, the service changes
the helper. The clients stay connected. In privacy mode, the monitor can show the desktop
for a short time during this change.

## Files

| System | Directory |
| --- | --- |
| Linux | `~/.config/solidvnc` |
| Linux, service mode | `/etc/solidvnc` |
| macOS | `~/Library/Application Support/SolidVNC` |
| macOS, service mode | `/Library/Application Support/SolidVNC` |
| Windows | `%APPDATA%\SolidVNC` |
| Windows, service mode | `%ProgramData%\SolidVNC` |

The variable `SOLIDVNC_CONFIG_DIR` selects a different directory.

- `server.conf` has the settings.
- `server.crt` is the certificate, and `server.key` is its secret key. The first
  start makes them. If you delete them, each client warns its user.
- `gateway.key` is the secret of the permanent code. If you delete it, the
  [gateway](gateway.md) gives a new code.
- `activity.log` has the events of the service on Windows and macOS. If the file is larger than 1 MiB,
  it becomes `activity.log.old`.

Only administrators can open the directory of the service.

## The threads

| Thread | Work |
| --- | --- |
| The main thread | Sends the input, and makes the changes such as privacy mode |
| The screen thread | Reads the screen, only while a user is connected |
| The accept thread | Accepts connections, and applies the address rules |
| The watch thread | Removes sessions that ended, and stops idle ones |
| Two threads for each client | One receives messages, and one sends the picture |

The input and the changes must be in the main thread, because macOS and Windows
connect them to one thread. A slow client does not stop the other clients.

## The monitors

The server shares all monitors as one picture. It tells the clients the area of
each monitor. Parts of the picture that no monitor shows are black. If a monitor
comes or goes, the size changes and the clients stay connected.

On Windows, DirectX reads the monitors of one graphics adapter. If the monitors
use two adapters, or if a monitor is turned, the server reads them with GDI.

On Wayland, each monitor can have its own scale. The picture has the pixels of
each monitor without a change. The largest scale sets the distances between the
monitors, thus there can be black areas between them.

## The pointer

The picture has no pointer. The server sends the shape of the pointer, and each
client draws it at the position of its own mouse. Thus the pointer moves without
a delay.

| System | Source of the shape |
| --- | --- |
| Windows 98 and later | `GetCursorInfo` |
| macOS | `NSCursor.currentSystemCursor` |
| Linux with X11 | The extension XFIXES |
| Linux with Wayland | The data of the PipeWire stream |

A client can show only pixels that are fully visible or fully transparent. Thus
the server removes shadows. If Windows inverts the screen below the pointer, the
server uses black with a white edge.

## Limits of this version

- On Linux, the question of the setting `approval` needs `zenity`, `kdialog` or
  `xmessage`. The messages of the setting `notify` need `notify-send`. If the
  server cannot ask, it refuses the user.
- On Windows, only the open settings window shows the messages of the setting
  `notify`. The window can be in the notification area.
- The settings window cannot connect to the server on Windows 95, 98 and ME.
- On GNOME and KDE with Wayland, the user selects the monitors in the prompt of
  the desktop. To share a monitor that you add later, delete the file
  `~/.local/share/solidvnc/desktop-permission` and start the server again.
- The server does not tell the shape of the pointer on Wayland desktops without
  a portal for it, such as sway, and on Windows 95.
- Windows 95, 98 and ME refuse all users, because they have no accounts with
  passwords.
- If a client asks to disconnect the other users, the server ignores this.
