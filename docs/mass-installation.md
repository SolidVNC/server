# Install the server on many computers

An administrator can install the server without questions on the screen. Put
the settings in [a policy](policy.md). Then all computers have the same
settings, and the users cannot change them.

Install the policy first. The server then uses it from its first start.

## Windows

The installer is an MSI file. It operates with Group Policy, Microsoft Intune
and other tools that start Windows Installer. There is no installer for
Windows 95, 98, ME and NT 4.

```
msiexec /i solidvnc-server-win7-x64.msi SERVICE=1 /qn
```

| Option | Use |
| --- | --- |
| `SERVICE=1` | Install [the service](server.md#install-the-service-on-windows) and start it. Without this option, the installer only copies the files. |
| `INSTALLDIR=path` | Use a different directory. Only administrators must be able to change it. |
| `/qn` | Show no window |
| `/l*v file` | Write a log |

- Group Policy cannot give options to an installer. Make a transform (MST file)
  that sets the property `SERVICE` to `1`.
- To install an update, start the new installer. If the service was installed,
  it starts again with the new program. An older installer does not replace a
  newer version.
- To remove the server, use `msiexec /x` with the same file. This also removes
  the service.
- The exit code 0 shows a good result. The code 3010 also shows a good result,
  but Windows must start again.

## Ubuntu and Debian

```sh
sudo apt install ./solidvnc-server-linux-x86_64.deb
sudo solidvnc-server --install
```

The package only copies the files. The second command installs
[the service](server.md#install-the-service-on-linux) and starts it. After an
update of the package, the service starts again. `sudo apt remove
solidvnc-server` also removes the service.

The package needs the libraries of Ubuntu 24.04 or later. We did not test it on
Debian.

## macOS

The installer is the package on the disk image. Copy it from the image. Your
device management service can install it, or you can use these commands:

```sh
sudo installer -pkg 'Install SolidVNC Server.pkg' -target /
sudo /Library/SolidVNC/solidvnc-server --install
```

macOS always asks a person to permit the recording of the screen. A device
management service cannot give this permission. Most of these services can
install only a signed package, and our files have no signature yet.

## Copies of a disk

The service makes a secret key at its first start. The key gives the computer
its identity. If you copy the disk of one computer to others, install the
server after the copy. If this is not possible, stop the service and remove
these files before the copy:

| System | Files |
| --- | --- |
| Windows | `server.key` and `server.crt` in `C:\ProgramData\SolidVNC` |
| Linux | `server.key` and `server.crt` in `/etc/solidvnc` |
| macOS | `server.key` and `server.crt` in `/Library/Application Support/SolidVNC` |

If two computers have the same key, a person with access to one of them can
pretend to be the other one.

## Tests

CI installs, updates and removes the server with `tests/packaging/windows.ps1`
on Windows Server and on Windows 11 for ARM, and with
`tests/packaging/linux.sh` on Ubuntu. We did not test Group Policy and Intune.
