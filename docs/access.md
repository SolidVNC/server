# Access to the server

This page tells how the server decides who can connect.

## The sequence of checks

The server refuses a client at the first check that fails.

1. The address rules must permit the address of the client.
2. The address must not have too many wrong passwords.
3. The user name and the password must be correct, or the token of single sign-on.
4. The user must have the permission to see the screen.
5. The RADIUS server must accept the user, if there is one. Single sign-on does
   not use this step.
6. The person at the computer must accept, if the settings say so.

The client gets the same answer for a refusal at steps 2 to 5. Thus a
stranger cannot find the names of users. The activity log has the true cause.

## Address rules

The setting `addresses` has rules with a comma between them. Each rule is `+`
to permit or `-` to refuse, and then an address, a network or `*` for all.

    addresses = -192.168.1.13, +192.168.0.0/16, +fd00::/8

- The first rule that agrees gives the result.
- If no rule agrees, the server refuses.
- If there are no rules, the server permits all addresses.

All clients of [a gateway](gateway.md) have the address `gateway`. The rules
have no effect on them.

## Wrong passwords

An address can send five wrong passwords. Then it must wait 10 seconds, and
the wait doubles after each more wrong password. The maximum is one hour. An
IPv6 network with 64 bits counts as one address.

## Many connections

A stranger can open many connections and not sign in. These limits keep a place
for the users:

| Limit | Value |
| --- | --- |
| Signed-in users at the same time | 32 |
| Connections that did not sign in yet | 32 |

If there are more connections without a sign-in, the server closes one of them.
It selects the computer that has the most, and closes its oldest connection. A
user that signs in from a different computer is thus safe.

The activity log has a maximum of 20 refusals with the same cause in one
minute, and 20 problems. Then it has one line with the number of the others.


The server uses the accounts of the computer. It does not keep a password, and
it does not write a password to the log.

| System | Method | Notes |
| --- | --- | --- |
| Linux | PAM, with the service `solidvnc` | Install a file from `packaging/pam` as `/etc/pam.d/solidvnc` |
| macOS | PAM, with the service `solidvnc` | The same, with `solidvnc.macos` |
| Windows NT 4.0 and later | `LogonUser` | Also accounts from a domain |
| Windows 95, 98 and ME | None | These systems have no accounts with passwords |

An empty password never works. The guest account of Windows never works. On
Linux, only the administrator can usually examine the password of a
different user. Thus, in user mode, only the user that started the server can
sign in.

## Directories

The server can use the accounts of a company directory, for example LDAP or
Active Directory. Connect the computer to the directory first. The server then
needs no settings of its own, because it asks the system.

| System | How to connect the computer |
| --- | --- |
| Linux | Use SSSD, or `nslcd` with `libpam-ldapd` and `libnss-ldapd` |
| macOS | Add a network account server in System Settings |
| Windows | Join the computer to the domain |

The groups of the directory also operate in `permissions`. Use TLS between the
computer and the directory. If not, other persons in the network can see the
passwords.

The test `tests/rigs/directory.sh` signs in with an account that only an LDAP
directory has. The tests do not include SSSD, Active Directory and macOS.

## Codes from a telephone

On Linux and macOS, PAM can ask for more than the password, for example for a
code from a telephone. SolidVNC shows these questions to its user. To use this,
install a module for PAM, such as `pam_google_authenticator` or `pam_oath`. Add
it to `/etc/pam.d/solidvnc`, after the lines for the password:

    auth required pam_google_authenticator.so

Other VNC programs cannot show a question, thus they cannot connect then.

On Windows, use [RADIUS](#radius).

## RADIUS

Many organizations have a RADIUS server that asks for a second factor, for
example a code or a touch on a telephone. SolidVNC can use it on Windows, Linux
and macOS. The password of the computer stays the first step.

1. Add the computer as a client of the RADIUS server, with a long random secret.
2. Set `radius-server`, for example `radius.example.com`. The port is 1812. For
   a different port, add it after two colons: `radius.example.com::1645`.
3. Set `radius-secret`.
4. Select what the RADIUS server gets:

| Setting | Use |
| --- | --- |
| `radius-ask = off` | The RADIUS server examines the same password. Then it asks for a code, or sends a question to a telephone. |
| `radius-ask = on` | SolidVNC asks for a code. The RADIUS server gets only the code. |

The user has 60 seconds to answer on the telephone. To change this, use
`radius-seconds`.

Only the SolidVNC client can show a question for a code. Other VNC programs can
connect if the user answers on a telephone.

- If the RADIUS server does not answer, the server refuses the user. The activity
  log has the cause.
- The RADIUS server gets the name of the user as the computer knows it. For a
  Windows domain, this is `DOMAIN\name`.
- RADIUS hides the password only with an old method. Use a protected network
  between the two computers, or set `radius-ask = on`.
- The server refuses an answer without the attribute `Message-Authenticator`,
  because a stranger in the network could forge it. Old RADIUS servers need an
  update for this (CVE-2024-3596).
- Single sign-on does not use the RADIUS server. Set up the second factor at the
  account service.
- SolidVNC uses one RADIUS server. It has no second address for a failure.

The test `tests/rigs/radius.sh` uses FreeRADIUS. We did not test the Network
Policy Server of Windows, or a commercial service.

## Single sign-on

With single sign-on, the server gets no password. Only the SolidVNC client can
use it, and only with encryption. To refuse all passwords, set `password = off`.
Other VNC programs then cannot connect.

A token shows only who the user is. With some account services, each person in
the world can have one. Thus add each user or group to `permissions`. The entry
`*`, and a server without a list of users, do not permit these users. The
exception is Kerberos on Windows, because the server then uses the same account
as with a password.

If a user has no entry, the server refuses the connection. The activity log
then shows the name to add.

### Kerberos

1. Make the service account of the server. Refer to
   [Set up Kerberos](https://github.com/SolidVNC/core/blob/main/docs/sign-in.md#set-up-kerberos-for-a-server).
2. Set `kerberos = on`.
3. Add the users to `permissions`.

| System | Name of the user | Groups |
| --- | --- | --- |
| Windows 7 and later | `DOMAIN\name` | The groups of the user in Windows |
| Linux | `name@REALM` | None. Add each user. |
| macOS | The server cannot use Kerberos | |

On Linux, only the administrator can usually read the key of the server. Thus
use the service mode.

### OpenID Connect

1. Add SolidVNC to the account service. Refer to
   [Set up OpenID Connect](https://github.com/SolidVNC/core/blob/main/docs/sign-in.md#set-up-openid-connect-for-a-server).
2. Set `openid-issuer` and `openid-client`. If the service gives a client
   secret, also set `openid-secret`.
3. Connect one time as each user. The server refuses this connection.
4. Find the name in the activity log, for example `openid:10769150350006150715`.
   The log also shows the mail address, if the service examined it.
5. Add this name to `permissions`, for example
   `openid:10769150350006150715:normal`.

The name contains the number of the user at the service, because only this
number never changes. A mail address in `permissions` has no effect. For a group
of the service, use `@openid:` and the name of the group. Not all services give
the groups.

### Limits

- The server cannot unlock the computer, because it has no password. The user
  types the password on the logon screen.
- The test `tests/rigs/single_sign_on.sh` uses a Kerberos server on Linux. There
  is no test with a Windows domain, or with a real account of an account service.

## Permissions

The setting `permissions` has entries with a comma between them. Each entry has
a user name, or `@` and the name of a group, or `*` for all accounts of the
computer. Then comes
`:` and a list with `+` between the items.

    permissions = alice:admin, @support:view+keyboard, *:view

| Item | Meaning |
| --- | --- |
| `view` | See the screen |
| `keyboard` | Use the keyboard |
| `mouse` | Use the mouse |
| `clipboard` | Copy and paste |
| `chat` | Send and read chat messages |
| `send-files` | Send files to this computer |
| `get-files` | Get the files that the person at this computer sends |
| `sound` | Hear the sound of this computer |
| `print` | Get the documents that persons print on this computer. Refer to [Printing](printing.md). |
| `record` | Record the session. Refer to [Recording](server.md#recording). |
| `skip-approval` | Connect without a question to the person at the computer |
| `normal` | All items before this line, but not `record` and `skip-approval` |
| `admin` | All items |
| `none` | Refuse the user |

An entry for the user is the most important. Then come all entries for the
groups of the user, together. The entry for `*` is the last.

A user or a group from a Windows domain has the name `DOMAIN\name`. Thus this
user does not get the permissions of a local user with the same name.

## One controller at a time

Only one user controls the computer at a time. A different user can take the
control after the first user releases all keys and buttons, and then does
nothing for one second. If a user disconnects, the server releases all keys
and buttons of this user.

## Activity log

Each event is one line, with the time in UTC. Control characters and quotation
marks from a client become codes. Thus a client cannot add a false line.
