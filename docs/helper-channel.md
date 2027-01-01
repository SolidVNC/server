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

Numbers are big-endian. `u8` has 1 byte, `u32` and `s32` have 4 bytes, and `u64` has 8 bytes. Texts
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
| 8 | Receive a file | file `u32`, size `u64`, time `u64`, source length `u32`, source, name |
| 9 | Write | file `u32`, bytes |
| 10 | Finish | file `u32` |
| 11 | Open a file | file `u32`, path |
| 12 | Read | file `u32`, position `u64`, number of bytes `u32` |
| 13 | Close | file `u32`, keep the part `u8` |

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
| 71 | Sound | samples |
| 72 | Written | file `u32`, position `u64` |
| 73 | Saved | file `u32`, path |
| 74 | Opened | file `u32`, size `u64`, time `u64`, name |
| 75 | Data | file `u32`, bytes |
| 76 | Failed | file `u32`, cause `u8` |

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
| 12 | Start to send the sound | None |
| 13 | Stop to send the sound | None |

The effects are 0 (black screen), 1 (block the local input), 2 (no desktop
picture) and 3 (no visual effects).

For Unlock, the helper types the password and Enter only if the lock screen is
active. If not, the reply has the result 1.

The helper can send the reply to Ask much later than the other replies.

## Sound

The sound has 48,000 samples in each second, for the left and then for the right
channel. A sample is a signed 16-bit number, and its low byte is first. The
helper sends nothing while no program plays sound.

## Files

The service selects the number of a file, and uses it only one time. The helper
reads and writes the files with the rights of the user of the desktop. On the
logon screen and on the secure desktop of Windows, the service sends no messages
for files.

**To receive a file:**

1. The service sends Receive a file.
2. The helper sends Written with the length of the part that it has from an
   earlier connection, or 0. The source is the name of the user, and a part from
   a different source does not count.
3. The service sends Write for each block. The helper sends Written after the
   block is on the disk.
4. The service sends Finish. The helper compares the size, gives the file its
   name and sends Saved.

**To send a file:**

1. The service sends Open a file. The helper sends Opened.
2. The service sends Read for each block. The helper sends Data. A Data message
   without bytes tells the end of the file.
3. The service sends Close.

The causes of Failed are those of
[the channel between two SolidVNC computers](https://github.com/SolidVNC/core/blob/main/docs/peer-channel.md#files).
If a new helper comes for the same user, the service starts the file again with
a new number and continues from the last position.

## The end

If the channel closes, the helper releases all keys and buttons, ends all
effects and stops. Thus a computer does not stay black after a failure of the
service.

The service does not trust the helper. If a message is not correct, the
service closes the channel.
