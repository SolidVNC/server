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

The same icon is in the bar of the desktop. If you close the window, the icon
stays. Click it to open the window again.

| System | Position of the icon |
| --- | --- |
| Windows | The notification area of the taskbar |
| macOS | The menu bar |
| Linux | The bar, if the desktop has `StatusNotifierItem`, for example KDE and Xfce |

GNOME shows the icon only with the extension AppIndicator. If there is no icon,
the window ends when you close it.

On Windows, the window also shows a message when a user connects. On the other
systems, the server shows the messages.

## Change the settings

Open the menu and select **Settings**. In service mode, only an administrator
can save a change. After a change, the server starts again and disconnects the
users.

![The settings, with the permissions of a user](images/server-settings.png)

The page **Sign-in** selects how a user can sign in. [Single sign-on](access.md#single-sign-on)
tells how to set up Kerberos and OpenID Connect.

![The settings, with the sign-in methods](images/server-sign-in.png)

The page **Gateway** permits [connections with a code](gateway.md).

The page **RADIUS** selects a server that examines each user
[after the password](access.md#radius).

![The settings, with the RADIUS server](images/server-radius.png)

The page **Desktop** can give each user of a Linux computer an
[own desktop](own-desktops.md). It can also stop the [video](video.md).

![The settings, with the own desktops](images/server-own-desktops.png)

An organization can lock settings with [a policy](policy.md). The window shows
them in gray.

![The settings, with the users that the organization selected](images/server-locked-settings.png)

[Server settings](settings.md) explains each setting.

## Chat

If a connected user sends a chat message, the chat opens. It does not take the
keyboard from the program that you use. To open it yourself, select **Chat** in
the window or in the menu.

![The chat](images/server-chat.png)

The program keeps the messages until it ends. The icon does not show the text
of a message, because other persons can see it. If the window does not operate,
you get no messages.

## Files

To send files to all connected users, open the menu and select **Send files**.
You can also drop files and folders on the window. The users must have the
permission to get files.

The window shows how many files come and go. The server puts the files from a
connected user in your directory for downloads, and shows a message after the
last file.

## Recording

To record the session, open the menu and select **Record the session**. Select it
again to stop. In service mode, only an administrator can do this. While there
is a recording, the window shows it below **Connectivity**. It also shows each
user who records the session.

![The window during a recording](images/server-recording.png)

To record each session, open the settings and select **Record each session to a
file** on the page **Privacy**. [Recording](server.md#recording) tells where the
files are.

## Build the window

The window uses MFC from clang-retro, thus it needs Clang. Set
`SOLIDVNC_WINDOW=ON` for CMake. The first build also builds MFC, which takes
some minutes. To build only the window, set `SOLIDVNC_SERVER=OFF`.

The window connects to the server through
[a local channel](control-channel.md).
