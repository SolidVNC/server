# The settings window

`solidvnc-server-window` shows the state of the server and changes its
settings. The server continues to operate when you close the window.

![The window, with one connected user](images/server-window.png)

## Start the server

If no server operates, the window asks for the rights of an administrator, and
then installs the service. If you decline, the window can start the server in
user mode. Refer to [The server program](server.md) for the two modes.

Keep `solidvnc-server` in the same directory as the window.

## The summary screen

| Part | Contents |
| --- | --- |
| Top | The mode, the state, and the menu |
| Connectivity | The address for the client, and the connected users |
| Security | The catchphrase and the signature, the sign-in and the encryption |

Compare the catchphrase and the signature with those in the client before the
first connection.

The icon at the top shows the state:

| Color | State |
| --- | --- |
| Blue | Ready |
| Red | A user is connected |
| Yellow | The server does not operate, or it has a problem |

On Windows, the same icon is in the notification area of the taskbar. There,
the window also shows a message when a user connects. On Linux and macOS there
is no such icon yet. On these systems, the server shows the messages.

## Change the settings

Open the menu and select **Settings**. In service mode, only an administrator
can save a change. After a change, the server starts again and disconnects the
users.

![The settings, with the permissions of a user](images/server-settings.png)

[Server settings](settings.md) explains each setting.

## Build the window

The window uses MFC from clang-retro, thus it needs Clang. Set
`SOLIDVNC_WINDOW=ON` for CMake. The first build also builds MFC, which takes
some minutes. To build only the window, set `SOLIDVNC_SERVER=OFF`.

The window connects to the server through
[a local channel](control-channel.md).
