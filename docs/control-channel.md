# The channel between the server and its window

The settings window and the commands `--state`, `--change` and `--disconnect`
use this channel. A program in a different language, for example Go, can use
it too, as the client or as the server. The version of the channel is 1.

## Address

| System | Service mode | User mode |
| --- | --- | --- |
| Linux and macOS | The socket file `/var/run/solidvnc/control` | The socket file `control` in the settings directory of the user |
| Windows | The pipe `\\.\pipe\SolidVNC-control` | The pipe `\\.\pipe\SolidVNC-control-`, and then the SID of the user |

[The server program](server.md#files) gives the settings directory. Other
computers cannot connect.

## Rights

| User | Service mode | User mode |
| --- | --- | --- |
| Administrator (`root`, or an elevated program on Windows) | See and change | See and change |
| The user that started the server | See | See and change |
| A different user | See | No connection |

- The server asks the system who the client is. The client sends no password.
- In service mode, the client must make sure that the server has the rights of
  the system: `root`, or the account `SYSTEM`. If not, the client must
  disconnect.
- Only the person at the computer can chat and send files. In service mode, this is the user of
  the desktop that the monitor shows. An administrator with a different desktop
  cannot do this, and does not get the names of the files. On Windows XP, nobody
  can chat or send files in service mode, because the system does not tell who the client is.
- In each mode, only one server can use the address. A second server must stop.

## Message format

A message is text in UTF-8. The end of each line is one line feed.

1. The first line is the type of the message.
2. Each subsequent line is a name, then ` = `, then a value.
3. An empty line is the end of the message.

For example:

    change
    port = 5901
    approval = ask

- A name can occur more than one time.
- The sender must replace each control character in a value with a space.
- The maximum length of a message is 256 KiB.
- The receiver must ignore the names that it does not know.
- If a message is wrong, the receiver disconnects.

## Requests

| Type | Values | Right | Answer |
| --- | --- | --- | --- |
| `state` | None | See | `state` |
| `settings` | None | See | `settings` |
| `watch` | None | See | `state` now and after each change, `event`, `chat` and `transfers` |
| `change` | The settings with new values | Change | `done` |
| `disconnect` | `guest`: the number of a user, or 0 for all | Change | `done` |
| `chat` | `text`: one line of the message. It can occur more than one time. | The person at the computer | `done` |
| `send-files` | `guest`: the number of a user, or 0 for all. Then `path` and `name` for each file. | The person at the computer | `done`. The server sends the files later. |
| `record` | `on`: `on` or `off` | Change | `done`. The recording starts less than a second later. If nobody is connected, the server refuses. |
| `one-time-code` | `on`: `on` for a new code, `off` to remove it | Change | `done`. The code comes later in the `state`. If there is no connection to the gateway, the server refuses. |
| `stop` | None | Change | `done`. Then the server stops. |

The server answers the requests in their sequence. If it cannot do a request,
the answer is `refused` with the value `cause`. A `state`, an `event` or a
`chat` can come between a request and its answer. A service refuses `stop`, because the
system stops a service.

If one value of `change` is wrong, no setting changes. After a change, the
server starts again and disconnects the users. The names and the values are
those of [the settings](settings.md).

The answer `settings` also has the name `locked` for each setting that the
[policy](policy.md) of the organization gives. Its value is the name of the
setting. The server refuses a `change` of this setting.

Only a client with the right "Change" gets the secret value of the setting
`gateway-key`. Other clients get `********`. Do not send these characters back
as a new value.

## The message `state`

| Name | Value |
| --- | --- |
| `version` | The version of the channel |
| `mode` | `service` or `user` |
| `condition` | `ready`, `connected` or `problem` |
| `computer` | The name of the computer |
| `port` | The port for the clients |
| `encryption` | The value of the setting `encryption` |
| `problem` | A text for the person, only for the condition `problem` |
| `signature` | The SHA-256 signature of the certificate |
| `catchphrase` | The words that agree with the signature |
| `address` | An address of the computer. The first one is the best. |
| `tailscale-address` | An address in a Tailscale network |
| `internet-address` | The address and the open port of the router, with a space between them |
| `router-problem` | The cause why there is no open port of the router |
| `gateway` | The address of the gateway |
| `code` | The permanent code. If it is there, the server has a connection to the gateway. |
| `one-time-code` | The code for one connection |
| `gateway-problem` | The cause why no client can connect through the gateway |
| `new-gateway-signature` | The signature of a gateway that no administrator accepted. To accept it, change the setting `gateway-signature` to this value. |
| `new-gateway-catchphrase` | The words that agree with this signature |
| `guest` | A connected user: the number, the address and the user name, with spaces between them |
| `chat-guest` | The number of a connected user who can chat |
| `file-guest` | The number of a connected user who can get files |
| `recording` | `on` while the server records the session |
| `record-guest` | The number of a connected user who records the session |

The names `address`, `tailscale-address`, `guest`, `chat-guest`,
`file-guest` and `record-guest` can occur zero or more
times. The two names for the router occur only if the setting `router-port` is
`on`. The names for the gateway occur only if the setting `gateway` has a
value. A user name can contain
spaces.

## The message `event`

The value `text` is a text for the person at the computer, for example that a
user connected. The server sends it only if the setting `notify` is `on`.

## The message `chat`

A connected user sent a chat message. The value `sender` is the name of the
user. Each value `text` is one line. The server sends the message only to the
programs of the person at the computer that sent `watch`. It does not keep the
message. The maximum length of a text is 16 KiB.

## The message `transfers`

The file transfers changed. The server sends this message only to the programs
of the person at the computer that sent `watch`.

| Name | Value |
| --- | --- |
| `receiving` | The number of files that come, the number of bytes on the disk, and the number of all bytes, with spaces between them |
| `sending` | The same values for the files that go to connected users |

If a value is not there, there are no transfers in that direction.
