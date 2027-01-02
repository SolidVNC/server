# Install the SolidVNC server

There is no finished release yet. CI makes the
[latest build](https://github.com/SolidVNC/server/releases/tag/latest) after
each change. These links always get the newest files:

| System | Installer | Archive |
| --- | --- | --- |
| Windows 95, 98, ME, NT 4 and 2000 | None | [solidvnc-server-win95.zip](https://github.com/SolidVNC/server/releases/download/latest/solidvnc-server-win95.zip) |
| Windows XP and Vista, and all 32-bit versions | [solidvnc-server-winxp.msi](https://github.com/SolidVNC/server/releases/download/latest/solidvnc-server-winxp.msi) | [solidvnc-server-winxp.zip](https://github.com/SolidVNC/server/releases/download/latest/solidvnc-server-winxp.zip) |
| 64-bit Windows 7 and later | [solidvnc-server-win7-x64.msi](https://github.com/SolidVNC/server/releases/download/latest/solidvnc-server-win7-x64.msi) | [solidvnc-server-win7-x64.zip](https://github.com/SolidVNC/server/releases/download/latest/solidvnc-server-win7-x64.zip) |
| Windows 10 and 11 on an ARM processor | [solidvnc-server-win10-arm64.msi](https://github.com/SolidVNC/server/releases/download/latest/solidvnc-server-win10-arm64.msi) | [solidvnc-server-win10-arm64.zip](https://github.com/SolidVNC/server/releases/download/latest/solidvnc-server-win10-arm64.zip) |
| macOS 11 and later | [SolidVNC-Server.dmg](https://github.com/SolidVNC/server/releases/download/latest/SolidVNC-Server.dmg) | None |
| Ubuntu 24.04 or later, Intel or AMD processor | [solidvnc-server-linux-x86_64.deb](https://github.com/SolidVNC/server/releases/download/latest/solidvnc-server-linux-x86_64.deb) | [solidvnc-server-linux-x86_64.tar.gz](https://github.com/SolidVNC/server/releases/download/latest/solidvnc-server-linux-x86_64.tar.gz) |

The files have no signature yet, thus Windows and macOS show a warning. CI
does not test the server on the older systems of this list. Refer to
[Status](../README.md#status).

To install the server on many computers, refer to
[Install the server on many computers](mass-installation.md).

## Windows

1. Open the installer. Windows asks for the permission of an administrator.
2. Open **SolidVNC Server** in the Start menu. It asks if the server must start
   with the computer.

To remove the server, use the list of the installed programs in the settings of
Windows. This keeps the settings and the identity of the computer in
`C:\ProgramData\SolidVNC`.

## Ubuntu

1. Install the package:

   ```sh
   sudo apt install ./solidvnc-server-linux-x86_64.deb
   ```

2. Open **SolidVNC Server** in the list of the programs.

`sudo apt remove solidvnc-server` removes the server. It keeps the directory
`/etc/solidvnc`.

## Archives for Windows and Linux

Extract the archive, and put the programs in one directory. Then start
`solidvnc-server-window`, or refer to [The server program](server.md).

On Linux, the directory `pam` has the files for the
[sign-in](access.md#sign-in) and for the [own desktops](own-desktops.md). To
send video with much less data, also install the
[plugins of GStreamer](video.md#linux).

## macOS

1. Open the disk image, and then open **Install SolidVNC Server**.
2. Follow the instructions. macOS asks for the password of an administrator.
3. Open **SolidVNC Server** in Applications. It asks if the server must start
   with the computer.
4. Open System Settings, then Privacy & Security. Permit `solidvnc-server` for
   Screen & System Audio Recording and for Accessibility.

The installer does not start to share the computer. It installs these files:

| File | Contents |
| --- | --- |
| `/Applications/SolidVNC Server.app` | The window |
| `/Library/SolidVNC/solidvnc-server` | The server. Only root can change this directory. |
| `/etc/pam.d/solidvnc` | The sign-in, if the file does not exist |

To get a newer build, use its installer. If the service is installed, it
starts again with the new program. Because the programs have no signature yet,
macOS can ask for the two permissions again.

To remove the server:

```sh
sudo /Library/SolidVNC/solidvnc-server --uninstall  # If the service is installed.
sudo rm -r /Library/SolidVNC '/Applications/SolidVNC Server.app'
sudo pkgutil --forget io.github.solidvnc.server
```

## Examine a download

`SHA256SUMS` has the checksum of each file. With the
[GitHub CLI](https://cli.github.com), you can also make sure that GitHub made
the file from our source:

```sh
gh attestation verify solidvnc-server-win7-x64.zip --repo SolidVNC/server
```

## Make the packages

`packaging/archives.sh` makes the archives and the installers for Windows and
Linux, and `packaging/macos/build.sh` makes the disk image for macOS. They use the
programs that CI built and tested. `cmake/notices.cmake` makes the file
`third-party.txt` with the licenses of the dependencies.

The pictures in `packaging/macos` come from the
[brand repository](https://github.com/SolidVNC/brand/tree/main/installers/macos).
Change them there, and then copy them. The script signs the files when these
variables have a value:

| Variable | Value |
| --- | --- |
| `SIGN_IDENTITY` | The Developer ID Application certificate in the keychain |
| `SIGN_INSTALLER_IDENTITY` | The Developer ID Installer certificate |
| `NOTARY_PROFILE` | The keychain profile for `notarytool` |
