# Own desktops

Usually, all users see the desktop that the monitor of the computer shows. In
service mode on Linux, the server can give each user an own desktop instead.
Many users can then work on one computer at the same time. No user sees the
desktop of a different user, and the monitor does not show these desktops.

## Turn on the own desktops

1. Install the program `Xvfb` and a desktop environment that operates on X11.
   For example, on Debian and Ubuntu: `sudo apt install xvfb xfce4`.
2. Install the service. Refer to
   [The server program](server.md#install-the-service-on-linux).
3. Select the users that can connect. Refer to [Access to the server](access.md).
   Without a list, only the administrators of the computer can connect.
4. Turn on the mode. Use the page **Desktop** of the [settings window](window.md),
   or this command:

       sudo solidvnc-server --change --own-desktop=on

To share the monitor again, use `--own-desktop=off`. This ends all own desktops.

**Caution:** Programs that are open can lose data when a desktop ends.

## The life of a desktop

| Event | Result |
| --- | --- |
| The user connects for the first time | The server starts a new desktop |
| The user disconnects, or loses the connection | The desktop and its programs continue |
| The user connects again | The user sees the same desktop |
| The user connects from a second device | The two devices show the same desktop |
| The user logs off in the desktop | The desktop ends. The next connection starts a new one |
| An administrator changes a setting | The users connect again, and see the same desktops |
| The service stops, or the computer starts again | All desktops end |

If the setting `last-user` is `log-off`, a desktop ends when its user
disconnects.

## Select the desktop environment

The setting `desktop-command` gives the command, for example
`exec startxfce4`. The shell `/bin/sh` starts it with the account of the user.
If the setting is empty, the server uses the first of these items:

1. The program `Xsession` of the distribution. It also obeys the file
   `.xsession` of the user.
2. The first desktop in `/usr/share/xsessions`.

Xfce 4.18 and KDE Plasma 5.27 were tested on Ubuntu 24.04. GNOME is not tested.
KDE Plasma also needs its parts for X11, for example the package `kwin-x11`.

The messages of the programs go to the file `.xsession-errors` in the home
directory of the user.

The desktop ends when this command ends. The setting `desktop-size` gives the
size of a new desktop. It does not change a desktop that is open.

## Security

- Each desktop operates with the account of its user. Only the small program
  that keeps the session of the user open is `root`.
- Each desktop has its own secret. The server writes it to a file that only the
  user can read. Thus a different user of the computer cannot open the desktop.
- The desktops do not listen on the network. Connections come only through the
  server, with its encryption and its sign-in.
- PAM opens the session with the file `/etc/pam.d/solidvnc-desktop`. Thus the
  limits of the computer for a session apply.

## What is different from a shared monitor

- The settings `blank-screen`, `block-local-input` and `pass-sign-in` have no
  effect, because there is no monitor and no logon screen.
- Nobody at the computer can accept a user. If the setting `approval` is
  `always`, the server refuses each user without the permission
  `skip-approval`. The setting `when-logged-on` asks no question.
- The messages of the chat go to the other connections of the same user.
- Each desktop has its own recording. The name of the file has the name of the user.
- Each desktop has its own [printer](printing.md). The print system shows it only
  to the user of the desktop.

## Limits of this version

- Windows and macOS cannot give own desktops. If the setting is on, the server
  reports this and does not share the monitor.
- There is no hardware acceleration for 3D programs.
- There is no sound, if the session of the user does not start PulseAudio or
  PipeWire.
- The user must have an account of the computer. An account of an account
  service or of a different Kerberos realm is not sufficient.
- The server does not unlock the key ring of the user. Programs can ask for its
  password.
- Some desktop environments do not operate two times for one user. Do not use
  the same account at the monitor and in an own desktop at the same time.
- Commands in a desktop cannot set the clock of the computer or load kernel
  modules, because the service does not have these rights.
- After an update of the program, the service starts again and the desktops end.

## How it works

The service starts the program `solidvnc-server --desktop` for each desktop.

1. This program opens a session with PAM, and starts a process with the account
   of the user.
2. The process makes the secret, starts `Xvfb`, and starts the desktop
   environment.
3. It sends the variables of the desktop to the service.
4. The service starts a [helper](helper-channel.md) in this desktop. The helper
   ends when the user disconnects, and the desktop continues.

If the service closes its connection to the program, the desktop ends. The
programs of the user get 3 seconds to close.
