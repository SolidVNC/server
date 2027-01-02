# SolidVNC server

SolidVNC server lets you share a computer, so that you can see and control it
from a different place. It is a part of
[SolidVNC](https://solidvnc.github.io).

**The first version of the server operates on Windows, macOS and Linux.** You
can connect with the SolidVNC client or with TigerVNC, and sign in with a user
name and a password of the computer. The connection has 256-bit encryption.
The SolidVNC client can also use the account of your organization without a
password, or answer a question for a code from your telephone. The server can
also ask the RADIUS server of your organization for this second step.

**You see who is connected.** A window shows the address, the identity check and
the connected users, and changes the settings. You select what each user can do.

![The window of the server](docs/images/server-window-windows.png)

**It starts with the computer.** Users can then connect before somebody signs
in. You can also share only your desktop.

**You can connect with a code.** With a
[SolidVNC gateway](https://github.com/SolidVNC/gateway), a user on a different
network needs only a code and the usual sign-in. Nobody has to change a router.

**You can work together.** A connected user and the person at the computer can
chat and send files to each other. The user can also hear the sound of the
computer, and print on their own printer.

**Each user can have an own desktop.** On Linux, each user can sign in and work
alone, and find the open programs again at the next connection.

**You can wake the computer.** If the computer sleeps, the SolidVNC client can
start it from the same local network.

**You can record a session.** The connected users see that the server records.

**Video plays smoothly.** The server compresses video with the encoder of the
computer. This needs a SolidVNC client that can show such video.

**An organization can lock the settings.** An administrator makes them for all
computers, for example with the Group Policy of Windows.

## Status

This is early work, and there is no finished release. You can try the
[latest build](https://github.com/SolidVNC/server/releases/tag/latest), which
changes after each improvement.

**It is not ready for daily use.** The tests of the service on macOS and on
some versions of Windows are not complete.

**Some systems ask first.** macOS and most Linux desktops ask the person at the
computer for permission.

**Old Windows is not tested yet.** There is a build for Windows 95 and later,
but we did not test the server on these old systems.

## More information

- [How to install it](docs/installing.md)
- [How to install it on many computers](docs/mass-installation.md)
- [What each system permits](docs/screen-sharing.md)
- [How the server sends video](docs/video.md)
- [Who can connect](docs/access.md)
- [How an organization locks the settings](docs/policy.md)
- [How to connect from the internet](docs/router.md)
- [How to connect with a code](docs/gateway.md)
- [The settings](docs/settings.md)
- [How to use the server](docs/server.md)
- [How to give each user an own desktop](docs/own-desktops.md)
- [How to wake the computer](docs/waking.md)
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
