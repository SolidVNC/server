# SolidVNC server

SolidVNC server will let you share a computer, so that you can see and
control it from a different place. It is a part of
[SolidVNC](https://solidvnc.github.io).

## Status

**The first version of the server operates on Windows, macOS and Linux.** You
can connect with the SolidVNC client or with TigerVNC, and sign in with a user
name and a password of the computer. The connection has 256-bit encryption.
The SolidVNC client can also use the account of your organization without a
password, or answer a question for a code from your telephone. The server can
also ask the RADIUS server of your organization for this second step.

A window shows the address, the identity check and the connected users, and
changes the settings. The server can start with the computer and show the logon
screen, or share only your desktop.

A connected user and the person at the computer can chat and send files to each
other. The user can also hear the sound of the computer. Programs of the
computer can print on the printer of the user. You select what each user can
do. The server can also record a session, and the connected users then see
that.

With a SolidVNC gateway, a user can connect from a different network with only a
code and the usual sign-in.

Video on the screen plays smoothly, because the server compresses it with the
encoder of the computer. This needs the SolidVNC client.

An organization can lock the settings of all its computers, for example with the
Group Policy of Windows.

On Linux, the server can also give each user an own desktop. Each user signs
in, works alone, and finds the open programs again at the next connection.

![The window of the server](docs/images/server-window-windows.png)

**It is not ready for daily use.** The tests of the service on macOS and on
some versions of Windows are not complete.

**The trials work on current Windows, macOS and Linux.** macOS and most Linux
desktops first ask the person at the computer for permission.

**Old Windows is not tested yet.** The Windows 95 version of the trial program
works on current Windows and on ReactOS, a free system that is similar to
Windows.

**You can try the
[latest build](https://github.com/SolidVNC/server/releases/tag/latest).** It
changes after each improvement, and it is not a finished release.

## More information

- [How to install it](docs/installing.md)
- [What each system permits](docs/screen-sharing.md)
- [How the server sends video](docs/video.md)
- [Who can connect](docs/access.md)
- [How an organization locks the settings](docs/policy.md)
- [How to connect from the internet](docs/router.md)
- [How to connect with a code](docs/gateway.md)
- [The settings](docs/settings.md)
- [How to use the server](docs/server.md)
- [How to give each user an own desktop](docs/own-desktops.md)
- [How to print](docs/printing.md)
- [The settings window](docs/window.md)
- [The channel to the window](docs/control-channel.md)
- [The channel to the helper](docs/helper-channel.md)
- [How to use the trial program](docs/sharetrial.md)
- [How to contribute](CONTRIBUTING.md)

## License

SolidVNC server is free software under the [AGPL, version 3](LICENSE). A
[commercial license](COMMERCIAL.md) is planned for companies that cannot
use the AGPL. Refer to [COPYRIGHT.md](COPYRIGHT.md).
