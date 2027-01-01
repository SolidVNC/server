# Access to the server

This page tells how the server decides who can connect.

## The sequence of checks

The server refuses a client at the first check that fails.

1. The address rules must permit the address of the client.
2. The address must not have too many wrong passwords.
3. The user name and the password must be correct.
4. The user must have the permission to see the screen.
5. The person at the computer must accept, if the settings say so.

The client gets the same answer for a refusal at step 2, 3 or 4. Thus a
stranger cannot find the names of users. The activity log has the true cause.

## Address rules

The setting `addresses` has rules with a comma between them. Each rule is `+`
to permit or `-` to refuse, and then an address, a network or `*` for all.

    addresses = -192.168.1.13, +192.168.0.0/16, +fd00::/8

- The first rule that agrees gives the result.
- If no rule agrees, the server refuses.
- If there are no rules, the server permits all addresses.

## Wrong passwords

An address can send five wrong passwords. Then it must wait 10 seconds, and
the wait doubles after each more wrong password. The maximum is one hour. An
IPv6 network with 64 bits counts as one address.

## Sign-in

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

## Permissions

The setting `permissions` has entries with a comma between them. Each entry has
a user name, or `@` and the name of a group, or `*` for all users. Then comes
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
