# What each system permits

This document gives the results of the screen-sharing trials. It also gives
the permission limits that the server must obey. The trials ran on
31 December 2026. To do them again, refer to [sharetrial.md](sharetrial.md).

## Summary

| System | Read the screen | Send input | Permission |
| --- | --- | --- | --- |
| Windows Server 2022 and 2025, Windows 11 | Works | Works | None. The logon screen needs a service. |
| macOS 15 and 26 | Works | Works | Two permissions for each program |
| Linux with X11 | Works | Works | None |
| GNOME 46 and 50 (Wayland) | Works | Works | One prompt, then a token |
| KDE Plasma 6.6 (Wayland) | Works | Works | One prompt, then a token |
| sway 1.9 and 1.11 (Wayland) | Works | Works | None |

## What the trials did not include

- **Old Windows.** No trial ran on real Windows 95, 98, Me, NT 4.0, 2000, XP,
  Vista, 7, 8 or 10. The Windows 95 and Windows XP builds passed on current
  Windows. The Windows 95 build also ran on ReactOS 0.4.16. This does not prove
  that they operate on the real systems.
- **Real monitors, keyboards and mouse devices.** All of the computers were
  virtual. Thus no person saw a monitor become black, or found that the local
  keyboard was blocked.
- **The macOS prompts.** The macOS computers had the permissions before the
  trials started.
- **The logon screen of macOS, and the lock screens of Linux.**
- **The lock screen of Windows 11.** The Windows 11 computer accepted the
  lock command, but did not lock.
- **KDE Plasma 5.** A trial of version 5.27 gave no picture. The test desktop
  was not complete, thus this result is not sufficient for a decision.
- **More than one monitor, high-resolution monitors and hardware graphics.**
- **Old macOS.** No trial ran on a version before macOS 15.

## Windows

### Screen and input

These methods passed with the three builds (`win95`, `winxp` and `win7-x64`):

| Method | Function | Notes |
| --- | --- | --- |
| `gdi` | `BitBlt` | Available on all versions of Windows |
| `gdi-layered` | `BitBlt` with `CAPTUREBLT` | Also reads transparent windows |
| `dxgi` | Desktop duplication | Windows 8 and later. It reports the changes. |
| `SendInput` | Keyboard and mouse | Windows 98, Windows NT 4.0 SP3 and later |
| `mouse_event` | Keyboard and mouse | Available on all versions of Windows |

One picture of 1024x768 took between 23 ms and 63 ms. These computers have
no graphics hardware, thus do not use these times to compare the methods.

The `dxgi` method is the "DirectX" selection in the server settings. The
server must use `gdi` when `dxgi` is not available.

### Lock screen and logon screen

Windows shows these screens on a different desktop, with the name `Winlogon`.

- A program of the user cannot read this desktop. `BitBlt` gives the error 5
  or 6, and desktop duplication gives the error `0x80070005`.
- A program with the account `SYSTEM`, in the session of the monitor, can read
  it with the three methods. This passed on Server 2022 and Server 2025.
- The screen first asks for Ctrl+Alt+Delete. `SendInput` cannot press these
  keys. The function `SendSAS` can, but only from a service in session 0.
  A call from the program in the session of the monitor had no effect.
- `SendSAS` needs the Windows policy `SoftwareSASGeneration` with the value 1
  or 3. The installer must set it, or tell the administrator to set it.
- After `SendSAS`, the password field opened on Server 2025. `SendInput` and
  `mouse_event` then typed characters in the field.
- **On Server 2022 this did not pass.** The capture was correct before
  Ctrl+Alt+Delete. After it, the picture was empty, and the typed characters had
  no effect that we could see. The cause is not known. Examine this again when
  the service exists.

Thus the server needs two parts: a service in session 0, and a helper with the
account `SYSTEM` in the session of the monitor.

### Session settings

| Setting | Method | Result |
| --- | --- | --- |
| Make the screen black | A black window that Windows excludes from the capture | Works. The remote user continues to see the desktop. |
| Block the local input | `BlockInput` | Works. Windows accepted it, and remote input continued. |
| Block the local input | Low-level input hooks | Works. Remote input continued. |
| Remove the background | `SystemParametersInfo` | Works |
| Set the visual effects to off | `SystemParametersInfo` | Works. Seven types of effects went off. |
| Lock the computer | `LockWorkStation` | Works on Server 2022 and Server 2025 |

Limits:

- Windows excludes a window from the capture only from Windows 10, version
  2004. On older versions, the black window would also hide the desktop from
  the remote user. A different method is necessary there.
- `BlockInput` needs administrator rights on Windows Vista and later.
- Windows always lets the local user press Ctrl+Alt+Delete. This stops
  `BlockInput`. A program cannot prevent this.
- The trials did not log off, because that stops the trial computer.

## macOS

### Screen and input

ScreenCaptureKit, `CGDisplayCreateImage` and `CGEventPost` passed on macOS 15
(Apple silicon and Intel) and on macOS 26 (Apple silicon).

`CGDisplayCreateImage` is obsolete, and Apple can remove it. Use
ScreenCaptureKit on macOS 12.3 and later.

### Permissions

The person at the computer must permit these two items in System Settings:

1. **Screen Recording**, to read the screen.
2. **Accessibility**, to send input.

A program can ask for the permissions, but it cannot give them to itself.

Users report that macOS 15 and later ask again at regular intervals if a
program continues to record the screen
([discussion](https://developer.apple.com/forums/thread/761641)). The trials
did not find this, because each trial was short.

Apple has a special permission for VNC programs: the entitlement
`com.apple.developer.persistent-content-capture`. It prevents these repeated
prompts. The rules are:

- Apple must approve it. The owner of the Apple developer account must send
  the request.
- Developers report that a program cannot ask macOS if the entitlement is in
  effect ([discussion](https://developer.apple.com/forums/thread/831795)).
- Developers report that a company cannot give this permission to its
  computers with device management
  ([discussion](https://developer.apple.com/forums/thread/841530)).

### Lock screen and logon screen

- An ordinary program continued to read the screen after the screen locked.
  macOS showed the text "Your screen is being observed".
- To read the logon screen, a server needs an agent for the session type
  `LoginWindow`. Apple tells that ScreenCaptureKit operates there from
  macOS 14.4 ([answer](https://developer.apple.com/forums/thread/814152)).
  The trials did not examine this.
- It is not known if a program can send input to the logon screen
  ([discussion](https://developer.apple.com/forums/thread/768146)).

### Session settings

| Setting | Method | Result |
| --- | --- | --- |
| Make the screen black | The gamma table of the monitor | Works. The remote user continues to see the desktop. |
| Block the local input | An event tap | Works. Remote input continued. |
| Remove the background | `NSWorkspace` | Not known. The background was already black. |
| Set the visual effects to off | None | No trial |
| Lock the computer | `SACLockScreenImmediate`, a private Apple function | Works. Apple can remove it at any time. |

## Linux with X11

| Item | Method | Result |
| --- | --- | --- |
| Read the screen | Shared memory and the DAMAGE extension | Works, less than 1 ms for each picture |
| Read the screen | `XGetImage` | Works, 2 ms to 4 ms for each picture |
| Send input | The XTEST extension | Works |
| Make the screen black | The RandR gamma table | Works with the Xorg `dummy` driver. Xvfb ignores it. |
| Block the local input | Set the devices to off with XInput 2 | Works. Remote input continued. |

X11 has no permission prompt. Each program that can connect to the X server
can read the screen and send input.

## Linux with Wayland

An ordinary Wayland program cannot read the screen or send input. Each
desktop has its own way to permit this.

### GNOME and KDE

These desktops use the desktop portal (`org.freedesktop.portal.RemoteDesktop`).
The results are the same for GNOME 46, GNOME 50.1 and KDE Plasma 6.6.7:

1. The first start shows a prompt. A person at the computer must accept it.
2. The desktop then gives a token to the program.
3. With this token, the next start shows no prompt. The start took
   approximately 10 ms.
4. **The approval stays after a restart of the desktop.**

Rules for the server:

- Each start gives a new token. Keep only the newest token.
- Keep the token in a file that only the user can read. The token lets a
  program control the desktop.
- Do not examine the contents of the token. Its format is not specified.
- **Somebody must be at the computer for the first start.** Tell the user to
  accept the prompt during the installation.
- In the GNOME prompt, "Allow Remote Interaction" is off by default. If the
  person does not set it to on, the server gets a picture but no input. Tell
  the user about this.
- "Allow Clipboard Access" is in the same prompt, and it is on by default.
- KDE Plasma 6.3 and later let an administrator give the approval with a
  command, without a prompt
  ([instructions](https://develop.kde.org/docs/administration/portal-permissions/)).
  The trials did not examine this.
- KDE Plasma 6.1.0 and earlier have a defect in the token
  ([report](https://bugs.kde.org/show_bug.cgi?id=480235)).

GNOME also has a private interface (`org.gnome.Mutter.RemoteDesktop`), which
passed without a prompt. GNOME can change it at any time. Use the portal.

On a computer without a keyboard and mouse, GNOME loses the first input
event. The server must send one event that has no effect after it connects.

### sway

sway passed without a prompt, with the wlroots protocols for screen copy, the
virtual pointer and the virtual keyboard. Other desktops that use wlroots can
have the same protocols. The trials did not examine them.

### Session settings

- **Make the screen black, and block the local input:** Wayland has no
  protocol that lets an ordinary program do this. The server must tell the
  user that privacy mode is not available.
- **Remove the background, and set the visual effects to off:** no trial. Each
  desktop has its own settings for this.
- **Lock the computer:** `loginctl lock-session` is the planned method. No
  trial.

## What the full server must do

1. On Windows, use a service and a helper. The service does Ctrl+Alt+Delete,
   and the helper shows and controls the logon screen.
2. On macOS, ask for the two permissions during the installation. Ask Apple for
   the special permission before the first release.
3. On GNOME and KDE, get the approval during the installation, and keep the
   newest token.
4. Show privacy mode only on the systems that have it.
5. Select the capture method when the program starts. If one method fails, use
   the next method.
6. Do the trials on real old Windows and on computers with real monitors before
   the server supports them.
