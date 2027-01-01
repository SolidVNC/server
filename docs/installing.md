# Install the SolidVNC server

There is no finished release yet. CI makes the
[latest build](https://github.com/SolidVNC/server/releases/tag/latest) after
each change. These links always get the newest files:

| System | File |
| --- | --- |
| Windows 95, 98, ME, NT 4 and 2000 | [solidvnc-server-win95.zip](https://github.com/SolidVNC/server/releases/download/latest/solidvnc-server-win95.zip) |
| Windows XP and Vista, and all 32-bit versions | [solidvnc-server-winxp.zip](https://github.com/SolidVNC/server/releases/download/latest/solidvnc-server-winxp.zip) |
| 64-bit Windows 7 and later | [solidvnc-server-win7-x64.zip](https://github.com/SolidVNC/server/releases/download/latest/solidvnc-server-win7-x64.zip) |
| Windows 10 and 11 on an ARM processor | [solidvnc-server-win10-arm64.zip](https://github.com/SolidVNC/server/releases/download/latest/solidvnc-server-win10-arm64.zip) |
| macOS 11 and later, Apple processor | [solidvnc-server-macos11-arm64.tar.gz](https://github.com/SolidVNC/server/releases/download/latest/solidvnc-server-macos11-arm64.tar.gz) |
| macOS 11 and later, Intel processor | [solidvnc-server-macos11-x86_64.tar.gz](https://github.com/SolidVNC/server/releases/download/latest/solidvnc-server-macos11-x86_64.tar.gz) |
| Ubuntu 24.04 or later, Intel or AMD processor | [solidvnc-server-linux-x86_64.tar.gz](https://github.com/SolidVNC/server/releases/download/latest/solidvnc-server-linux-x86_64.tar.gz) |

There is no installer yet. Extract the archive, and put the programs in one
directory. Then start `solidvnc-server-window`, or refer to
[The server program](server.md).

The files have no signature yet, thus Windows and macOS show a warning. CI
does not test the server on the older systems of this list. Refer to
[Status](../README.md#status).

On Linux and macOS, the directory `pam` has the files for the
[sign-in](access.md#sign-in) and, on Linux, for the [own desktops](own-desktops.md).

## Examine a download

`SHA256SUMS` has the checksum of each file. With the
[GitHub CLI](https://cli.github.com), you can also make sure that GitHub made
the file from our source:

```sh
gh attestation verify solidvnc-server-win7-x64.zip --repo SolidVNC/server
```

## Make the archives

`packaging/archives.sh` makes the archives from the programs that CI built and
tested. `cmake/notices.cmake` makes the file `third-party.txt` with the
licenses of the dependencies.
