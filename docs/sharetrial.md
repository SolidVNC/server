# How to use the trial program

`sharetrial` finds out if a computer can share its screen and accept input.
It opens a window with four colors, and reads the colors from the screen. Then
it types and clicks in the window, and makes sure that the window receives the
input.

**CAUTION: Save your work first. The program moves the pointer, types text and
makes the screen black for a short time.**

## Build

You need CMake 3.24 or later and a C++20 compiler.

On Linux, install the development packages for PipeWire, GLib, Wayland,
xkbcommon and the X11 extensions. The job `linux` in
[ci.yml](../.github/workflows/ci.yml) has the names for Ubuntu. Then do this
on Linux or macOS:

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

For Windows, build on Linux with
[clang-retro](https://clang-retro.github.io):

```sh
cmake -B build-win95 -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE=cmake/clang-retro.cmake -DCLANG_RETRO_TARGET=win95
cmake --build build-win95
```

The trials used the targets `win95`, `winxp` and `win7-x64`.

| CMake option | Use |
| --- | --- |
| `SOLIDVNC_RIGS` | Build `press`, which answers the prompts in the automatic trials (Linux only) |
| `SOLIDVNC_WERROR` | Stop the build on a compiler warning |

## Run

Start `sharetrial` in the desktop session that you want to examine.

| Option | Use |
| --- | --- |
| `--only TEXT` | Do only the checks that have this text in the name |
| `--save PREFIX` | Write the pictures to files that start with this text |
| `--hold SECONDS` | Keep each change for this time, so that you can see it |
| `--lock` | Lock the computer at the end |
| `--secure-desktop` | Examine the logon screen (Windows, with the account `SYSTEM`) |

| Variable | Use |
| --- | --- |
| `SHARETRIAL_TOKEN_FILE` | The file for the token of the desktop portal. Keep this file secret. |
| `SHARETRIAL_X11` | Use X11 in a Wayland session |

## Results

Each line has a result, the name of the check and more data.

| Result | Meaning |
| --- | --- |
| `works` | The check passed |
| `partial` | A part of the check passed |
| `blocked` | The system has the function, but did not give permission |
| `absent` | The system does not have the function |
| `fails` | An error occurred |

The exit code is 0 if one or more checks passed.

To find out if the monitor becomes black and if the local keyboard is blocked,
use a real computer:

1. Start `sharetrial --only blank --hold 10`. Look at the monitor.
2. Start `sharetrial --only block-input --hold 10`. Press keys and move the
   mouse. The program counts the local events that it removed.

## Automatic trials

| Script | Use |
| --- | --- |
| `tests/rigs/wayland.sh` | Start GNOME, KDE or sway without a monitor, and do a command in it |
| `tests/rigs/monitors.sh` | Share monitors with different scales on sway, and add one |
| `tests/rigs/clipboard.sh` | Copy text between a client and a Wayland desktop |
| `tests/rigs/portal.sh` | Answer the prompt, then find out if the approval stays after a restart |
| `tests/rigs/container.sh` | Do `portal.sh` with the newest GNOME and KDE in a container |
| `tests/windows/run.ps1` | Do the trials on Windows, also on the lock screen |

**CAUTION: Use `run.ps1` only on a computer that has no important data. It
locks the computer and starts a task with the account `SYSTEM`.**

KDE needs a graphics device for its picture stream. Without this device, KDE
accepts the prompt and then refuses to start. On a computer without graphics
hardware, load the kernel module `vgem`.

The lock-screen check needs the Windows policy `SoftwareSASGeneration` with the
value 1. The GitHub workflow sets it. The script does not change it.

On a pull request, GitHub does the trials only for the systems that changed.
After a merge to `main`, it does all of the trials. It then publishes the
[latest build](installing.md).
