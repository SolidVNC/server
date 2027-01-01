# Video

When a part of the screen plays video, the server sends this part as H.264.
All other parts stay exact. When the video stops, the user gets the exact
pixels of this part also.

## Conditions

- The user connects with a SolidVNC viewer. TigerVNC always gets exact pixels.
- The computer has an encoder. SolidVNC contains none.
- The setting `video` is `on`. This is the initial value.

If one condition is not true, the server sends exact pixels.

| System | Source of the encoder |
| --- | --- |
| Windows 7 and later | Media Foundation of Windows, with the hardware if possible. Windows Server needs the feature "Media Foundation". |
| macOS | VideoToolbox, with the hardware if possible |
| Linux | GStreamer |
| Windows before Windows 7 | None |

## Linux

Install the GStreamer plugins. On Debian and Ubuntu:

```sh
sudo apt install gstreamer1.0-plugins-base gstreamer1.0-plugins-bad
```

Then start the server again. The server uses the first encoder that operates:

| Element | Encoder |
| --- | --- |
| `vah264lpenc`, `vah264enc` | The VA-API hardware of Intel and AMD |
| `nvh264enc` | The hardware of NVIDIA |
| `qsvh264enc` | The Quick Sync hardware of Intel |
| `openh264enc` | The processor |

To see if the computer has an element, use `gst-inspect-1.0 openh264enc`. This
program is in the package `gstreamer1.0-tools`.

## How the server does it

The server loads the functions of the system one time, when it starts. This can
use some seconds, thus a different thread does it. A new client waits for a
maximum of 3 seconds. Then its session has no video.

The core library finds the video and encodes it. Refer to
[the description of the core](https://github.com/SolidVNC/core/blob/main/docs/video.md).

In service mode, the encoder operates with the account of the service. It gets
only the pixels of the screen. The server does not decode video.

## Measurements

`tests/rigs/server.sh` plays a video and compares the quantity of data. We also
measured a video of 640 x 480 pixels for 4 seconds, with `openh264enc` on a
computer without graphics hardware:

| Pattern of `videotestsrc` | Exact pixels | H.264 |
| --- | --- | --- |
| `zone-plate`, which moves smoothly | 34.5 MB | 0.6 MB |
| `snow`, the most difficult picture | 74.6 MB | 10.7 MB |

We did not test hardware encoders on Linux and Windows.
