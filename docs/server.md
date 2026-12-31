# The server program

`solidvnc-server` shares the desktop of the user that starts it. This is user
mode. Service mode is not ready yet.

## Start the server

1. On Linux and macOS, install the PAM file. Refer to [Access to the server](access.md).
2. Start `solidvnc-server` in a terminal on the desktop.
3. Write down the catchphrase. It shows the client that this is the correct computer.
4. Connect with a VNC client. Use the user name and the password of the computer.

To change a setting, write `--name=value`, for example `--port=5901`. The option
`--help` shows all settings. The file `server.conf` keeps settings. Refer to
[Server settings](settings.md).

## Files

| System | Directory |
| --- | --- |
| Linux | `~/.config/solidvnc` |
| macOS | `~/Library/Application Support/SolidVNC` |
| Windows | `%APPDATA%\SolidVNC` |

The variable `SOLIDVNC_CONFIG_DIR` selects a different directory.

- `server.conf` has the settings.
- `server.crt` is the certificate, and `server.key` is its secret key. The first
  start makes them. If you delete them, each client warns its user.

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
