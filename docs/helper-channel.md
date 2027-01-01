# The channel between the service and the helper

In service mode, the server has two programs.

| Program | Work |
| --- | --- |
| The service | Accepts connections, examines users, encrypts, and sends the picture |
| The helper | Reads the screen, sends the input, and shows questions |

The helper operates on the desktop that a person sees. If a different user gets
the screen, the service starts a new helper. The clients stay connected.

A program in a different language can replace one of the two sides. This page
has all that it needs.

## Messages

The channel is one connection in two directions. Each message has these parts:

1. The type, as one byte.
2. The length of the contents, as 4 bytes. The maximum is 4 MiB.
3. The contents.

Numbers are big-endian. `u8` has 1 byte, and `u32` and `s32` have 4 bytes. Texts
are UTF-8. The last text of a message goes up to the end of the contents.

### From the service to the helper

| Type | Name | Contents |
| --- | --- | --- |
| 1 | Screen | active `u8`, DirectX `u8` |
| 2 | Grab | maximum wait in milliseconds `u32` |
| 3 | Key | X11 key symbol `u32`, down `u8` |
| 4 | Move | x `s32`, y `s32` |
| 5 | Button | button `u8`, down `u8` |
| 6 | Set clipboard | text |
| 7 | Request | number `u32`, action `u8`, parameters |

The buttons are 1 (left), 2 (middle), 4 (right), 8 (wheel up) and 16 (wheel down).

### From the helper to the service

| Type | Name | Contents |
| --- | --- | --- |
| 64 | Rows | width `u32`, height `u32`, first row `u32`, pixels |
| 65 | Grabbed | result `u8`, cause |
| 66 | Clipboard text | text |
| 67 | Reply | number `u32`, result `u8`, cause |
| 68 | Problem | cause |
| 69 | Pointer | width `u32`, height `u32`, hotspot x `s32`, hotspot y `s32`, pixels |
| 70 | Monitors | x, y, width and height as `s32` for each monitor |

A pixel has the bytes blue, green, red and one byte without a function. In the
shape of the pointer, the last byte is 255 for a visible pixel and 0 for a
transparent one. If the width is 0, the pointer is not visible. The maximum
width and height are 512.

The results are 0 (yes), 1 (no), 2 (not available), 3 (not permitted) and 4 (failed).

## The picture

1. The service sends Screen with the value 1. The next picture is then complete.
2. The service sends Grab.
3. The helper waits for a change. It sends Rows for each group of changed rows.
4. The helper sends Grabbed. The result is 0 if the screen changed, or 1 if not.
5. The service sends Grab again when it wants the next picture.

If the size changes, the helper sends all rows with the new size. After the rows,
it sends Monitors if the areas of the monitors changed. An empty list is one
monitor with the full picture.

## Requests

The helper sends one Reply for each request. If the number is 0, it sends no
Reply. Then it sends Problem if the work failed.

| Action | Name | Parameters |
| --- | --- | --- |
| 1 | Open the input | None |
| 2 | Open the clipboard | None |
| 3 | Start an effect | effect `u8` |
| 4 | End an effect | effect `u8` |
| 5 | Ask the person | seconds `u32`, title length `u32`, title, text |
| 6 | Show a message | title length `u32`, title, text |
| 7 | Lock the computer | None |
| 8 | Log off | None |
| 9 | Unlock the computer | password |
| 10 | Start to send the shape of the pointer | None |
| 11 | Stop to send the shape of the pointer | None |

The effects are 0 (black screen), 1 (block the local input), 2 (no desktop
picture) and 3 (no visual effects).

For Unlock, the helper types the password and Enter only if the lock screen is
active. If not, the reply has the result 1.

The helper can send the reply to Ask much later than the other replies.

## The end

If the channel closes, the helper releases all keys and buttons, ends all
effects and stops. Thus a computer does not stay black after a failure of the
service.

The service does not trust the helper. If a message is not correct, the
service closes the channel.
