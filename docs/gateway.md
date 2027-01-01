# Connect with a code

A SolidVNC gateway connects two computers that are behind different routers.
The client then needs only a code. An organization operates its own gateway.
Refer to [the gateway](https://github.com/SolidVNC/gateway).

![The codes in the window of the server](images/server-gateway.png)

## Use a gateway

1. Open the settings in the window, and select the page **Gateway**.
2. Type the address of the gateway. If the gateway has an access key, also type
   the key.
3. Select **OK**. The window shows the catchphrase and the signature of the
   gateway.
4. Compare them with the values in the log of the gateway. If they are the same,
   select **Yes**.

The window then shows the code below **Other ways to connect**.

![The settings for the gateway](images/server-gateway-settings.png)

Without a window, use these commands:

    solidvnc-server --change --gateway=gateway.example.com
    solidvnc-server --state
    solidvnc-server --change --gateway-signature=SIGNATURE

The second command shows the new signature with the name `new-gateway-signature`.

## The two codes

| Code | Length | Use |
| --- | --- | --- |
| Permanent | 16 letters and digits | Always stays the same. Use it for your own computers. |
| For one connection | 9 digits | Ends after one connection, or after 15 minutes. Use it to get help. |

To get a code for one connection, open the menu and select **Get a one-time
code**, or start `solidvnc-server --one-time-code`. The command `--remove-code`
removes it. An administrator of the gateway can select a different time limit.

## Security

- A code only finds the computer. The client must also sign in, as for each other
  connection. The [permissions](access.md#permissions) stay the same.
- The encryption is between the client and the server. The gateway cannot read
  the session. The client examines the signature of the server.
- The server uses no gateway until you type an address.
- The server sends nothing secret before an administrator accepts the signature
  of the gateway. If the gateway gets a different certificate, the server stops
  to use it. It then shows the new signature, and waits for your answer.
- If you change the address of the gateway, you must accept the signature again.
- If the setting `encryption` is `optional`, the server does not use the gateway.
- The server does not know the address of a client of the gateway. In the log,
  the address is `gateway`. The setting `addresses` has no effect on these
  clients. They also share one [limit of wrong passwords](access.md#wrong-passwords).
- Each user of the computer can see the codes in the window of the server.
- To get a new permanent code, delete the file `gateway.key` in
  [the directory of the server](server.md#files), and then start the server again.

## Problems

| Message | Solution |
| --- | --- |
| An administrator must accept the gateway first. | Open the menu, and select **Accept the gateway**. |
| The gateway has a different certificate now. | Ask the administrator of the gateway for the cause. Then accept the new signature. |
| Cannot connect to the gateway. | Examine the address. The gateway uses TCP port 5990. The server tries again after some time, at most one minute. |
| There is no path to the other computer. | A router stops the direct connection. The gateway needs a TURN server. |

## Tests

`tests/rigs/gateway.sh` has two homes, and each one has a router that stops
connections. The real gateway program is on the internet of the test. The
script connects with the two codes. It also makes sure that the server does not
use a gateway that nobody accepted.
