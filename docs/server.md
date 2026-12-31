# The server program

`solidvnc-server` has two modes.

| Mode | Use |
| --- | --- |
| User mode | Shares the desktop of the user that starts it, until this user logs off |
| Service mode | Starts with the computer, and also shares the logon screen and the lock screen |

This version has service mode only on Windows.

## Start the server in user mode

1. On Linux and macOS, install the PAM file. Refer to [Access to the server](access.md).
2. Start `solidvnc-server` in a terminal on the desktop.
3. Write down the catchphrase. It shows the client that this is the correct computer.
4. Connect with a VNC client. Use the user name and the password of the computer.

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

`solidvnc-server --uninstall` removes the service and the firewall rule. The
settings and the policy stay.

The service reads its settings only from `server.conf`. Stop and start the
service after a change. If the setting `permissions` is empty, only the
administrators of the computer can connect.

### The helper

A service cannot open a desktop, thus it starts a helper. Refer to
[The channel between the service and the helper](helper-channel.md).

| Desktop | Account of the helper |
| --- | --- |
| The desktop of a user | This user |
| The logon screen, the lock screen and the administrator question | `SYSTEM` |

Windows permits only `SYSTEM` on the second group of desktops. When the
monitor changes from one group to the other, the service changes the helper.
The clients stay connected. In privacy mode, the monitor can show the desktop
for a short time during this change.

## Files

| System | Directory |
| --- | --- |
| Linux | `~/.config/solidvnc` |
| macOS | `~/Library/Application Support/SolidVNC` |
| Windows | `%APPDATA%\SolidVNC` |
| Windows, service mode | `%ProgramData%\SolidVNC` |

The variable `SOLIDVNC_CONFIG_DIR` selects a different directory.

- `server.conf` has the settings.
- `server.crt` is the certificate, and `server.key` is its secret key. The first
  start makes them. If you delete them, each client warns its user.
- `activity.log` has the events of the service. If the file is larger than 1 MiB,
  it becomes `activity.log.old`.

On Windows, only administrators can open the directory of the service.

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

## Limits of this version

- On Linux, the question of the setting `approval` needs `zenity`, `kdialog` or
  `xmessage`. The messages of the setting `notify` need `notify-send`. If the
  server cannot ask, it refuses the user.
- On Windows, the setting `notify` has no effect.
- On Wayland, the server does not share the clipboard.
- The server does not share the shape of the pointer or more than one monitor.
- The server knows the Unicode key symbols. Some old clients send different
  symbols for Greek, Cyrillic and other letters, and those do not operate.
- Windows 95, 98 and ME refuse all users, because they have no accounts with
  passwords.
- If a client asks to disconnect the other users, the server ignores this.
