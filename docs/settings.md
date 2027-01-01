# Server settings

The settings file has one setting on each line, as `name = value`. If a line is
not correct, the server does not start. It does not use only a part of the
access rules.

An organization can lock the settings of many computers. Refer to
[Policies](policy.md).

| Name | Value at first | Meaning |
| --- | --- | --- |
| `port` | `5900` | The TCP port for connections. |
| `encryption` | `require` | The smallest protection: require-256, require or optional. |
| `addresses` | (empty) | The computers that can connect, for example "+192.168.0.0/16, -*". Empty permits all. |
| `permissions` | (empty) | The users that can connect, for example "alice:admin, @helpers:view". |
| `blank-screen` | `off` | Make the screen black while a user is connected. |
| `block-local-input` | `off` | Stop the local keyboard and mouse while a user is connected. |
| `notify` | `on` | Show a message when a user connects or disconnects. |
| `approval` | `never` | Ask the local user: never, always or when-logged-on. |
| `approval-seconds` | `30` | The time to answer. Then the server refuses. |
| `idle-minutes` | `0` | Disconnect idle users after this time. 0 is off. |
| `remove-background` | `off` | Remove the desktop picture while a user is connected. |
| `disable-effects` | `off` | Stop the visual effects while a user is connected. |
| `last-user` | `nothing` | After the last user: nothing, lock or log-off. |
| `directx` | `on` | Use DirectX to read the screen, where Windows supports it. |
| `video` | `on` | Send the video on the screen as H.264, if this computer and the client have the functions. Refer to [Video](video.md). |
| `pass-sign-in` | `on` | In service mode, unlock the computer with the sign-in of the user. |
| `router-port` | `off` | Ask the router to open a port, for connections from the internet. |
| `radius-server` | empty | The address of a RADIUS server that examines each user after the password. Empty is off. Refer to [RADIUS](access.md#radius). |
| `radius-secret` | empty | The common secret of this computer and the RADIUS server. Only an administrator can see it. |
| `radius-seconds` | `60` | The time for the answer of the RADIUS server, from 5 to 300 seconds. Then the server refuses the user. |
| `radius-ask` | `off` | Ask the user for a code, and send it to the RADIUS server. Off sends the password. |
| `gateway` | empty | The address of a SolidVNC gateway. Clients can then connect with a code. Empty is off. Refer to [Connect with a code](gateway.md). |
| `gateway-key` | empty | The access key of the gateway, if it has one. Only an administrator can see it. |
| `gateway-signature` | empty | The signature of the gateway that an administrator accepted. |
| `record` | `off` | Record each session to a file. The connected users see that. Refer to [Recording](server.md#recording). |
| `record-directory` | empty | The directory for the recordings. If it is empty, this is `recordings` beside the file with the settings, and `/var/lib/solidvnc` for the service on Linux. |
| `own-desktop` | `off` | In service mode on Linux, give each user an own desktop. Off shares the monitor. Refer to [Own desktops](own-desktops.md). |
| `desktop-size` | `1280x800` | The size of a new own desktop. Each side has 320 to 8192 pixels. |
| `desktop-command` | empty | The command that starts the programs of an own desktop. Empty uses the standard desktop of the computer. |
| `password` | `on` | Permit a user name with a password. Off permits only single sign-on. |
| `kerberos` | `off` | Permit single sign-on with an account of a Windows domain or a Kerberos realm. Refer to [Single sign-on](access.md#single-sign-on). |
| `openid-issuer` | empty | The https address of the account service for OpenID Connect. Empty is off. |
| `openid-client` | empty | The client ID of SolidVNC at the account service. |
| `openid-secret` | empty | The client secret, if the account service gives one. All clients can read it. |

`require-256` accepts only connections with 256-bit keys. `require` accepts each
encrypted connection. `optional` also accepts connections without encryption.

[Access to the server](access.md) tells about `addresses` and `permissions`.
[What each system permits](screen-sharing.md) tells which systems can make the
screen black, block the keyboard and mouse, and remove the visual effects. If a
system cannot do this, the server tells the connected user.
