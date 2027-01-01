# Policies of an organization

An administrator can lock the settings of the server on many computers. A
policy has the name and the value of [a setting](settings.md). It has priority
over the file `server.conf`, the command line and the window.

## Where the policies are

| System | Place | Usual tool |
| --- | --- | --- |
| Windows | `HKEY_LOCAL_MACHINE\Software\Policies\SolidVNC\Server` | Group Policy |
| macOS | `/Library/Managed Preferences/com.solidvnc.server.plist` | A profile from a device management service |
| Linux | `/etc/solidvnc/policy/server.conf` | A configuration tool, for example Ansible |

[The core library](https://github.com/SolidVNC/core/blob/main/docs/policy.md)
describes the types of the values.

For example, this file on Linux permits only strong encryption and the accounts
of one group:

```
encryption = require-256
permissions = @helpdesk:normal
```

## Windows

1. Make the files for the Group Policy editor:

   ```
   solidvnc-server --policy-files=C:\Windows\PolicyDefinitions
   ```

   In a domain, write them to the central store
   `\\DOMAIN\SYSVOL\DOMAIN\Policies\PolicyDefinitions`.
2. Open the Group Policy editor.
3. Open Computer Configuration, Administrative Templates, SolidVNC Server.

The command writes `SolidVNCServer.admx` and `en-US\SolidVNCServer.adml`. Make
them again after an update of SolidVNC, because a new version can have more
settings.

## Linux

All users must be able to read the file. The service gives the directory
`/etc/solidvnc` the mode 711, and its files the mode 600.

```sh
sudo install -d -m 711 /etc/solidvnc
sudo install -d -m 755 /etc/solidvnc/policy
sudo install -m 644 server.conf /etc/solidvnc/policy/server.conf
```

## How the server uses the policies

- The server reads the policies at the start, and then every 10 seconds. It
  uses a change after two equal tests, because Windows removes all policies for
  a moment when it updates them. Thus a change is active after 10 to 20 seconds.
- After a change, the server starts again and disconnects the users.
- If a policy is not correct, the server does not operate. The window and the
  log show the cause. The server tries again every 5 seconds.
- The window shows a locked setting, but the person cannot change it. The
  command `--change` gives an error.
- The server never writes a policy to `server.conf`. Without the policy, the
  value of the computer is active again.

All users of the computer can read the policies. Thus the setting `gateway-key`
cannot be a policy.

In user mode, a person starts the program with their own account. A person who
can start other programs can also start a different server. To prevent this, use
the functions of the system, for example AppLocker.

## Tests

| Script | What it does |
| --- | --- |
| `tests/rigs/policy.sh` | Uses, changes and damages a policy on Linux |
| `tests/windows/policy.ps1` | Uses the local Group Policy of Windows, and examines the names in the report of `gpresult` on Windows Server |
| `tests/rigs/service-macos.sh` | Writes the file that a profile makes |

We did not test a domain, a device management service, or the window of the Group
Policy editor.
