#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Connect to the server on a real X11 desktop: sign in with an account of the
# computer, type a text, look at the picture, hear the sound, send files and play
# a video. The script needs Xvfb, xterm, xclip, xrandr, python3, pulseaudio,
# paplay, ImageMagick, and GStreamer with the X11 and openh264 plugins.
#
# Usage: server.sh BUILD_DIRECTORY
#
# SOLIDVNC_TEST_USER and SOLIDVNC_TEST_PASSWORD give the account. The caller
# must be the administrator, because the server operates as this user.
set -euo pipefail

build=$(realpath "$1")
user=$SOLIDVNC_TEST_USER
export PROBE_USER=$user PROBE_PASSWORD=$SOLIDVNC_TEST_PASSWORD DISPLAY=:95
port=5995
text='Hello, World! {a+B} "C" ~5% _x_'

work=$(mktemp -d)
programs=()
trap 'kill "${programs[@]}" 2>/dev/null || true; rm -rf "$work"' EXIT
chmod 755 "$work"
install -m 755 "$build/solidvnc-server" "$work/server"
install -m 644 "$(dirname "$0")/thread-sanitizer.txt" "$work/thread-sanitizer.txt"
install -d -m 700 -o "$user" "$work/settings"
export TSAN_OPTIONS="suppressions=$work/thread-sanitizer.txt"

# Stop with a message and the log of the server.
#   $1  The message.
fail() {
  echo "FAILED: $1"
  cat "$work/log"
  exit 1
}

Xvfb "$DISPLAY" -screen 0 800x600x24 -ac -noreset >/dev/null 2>&1 & programs+=($!)
for _ in {1..50}; do [ -S /tmp/.X11-unix/X95 ] && break; sleep 0.1; done
xterm -geometry 80x20+0+0 -e "cat > $work/typed" & programs+=($!)

# Start a program as the user, without the environment of the caller.
#   $@  The command.
as_user() { exec setpriv --reuid "$user" --regid "$(id -g "$user")" --init-groups env -i PATH="$PATH" \
  DISPLAY="$DISPLAY" PULSE_SERVER="${PULSE_SERVER:-}" HOME="$work/settings" XDG_RUNTIME_DIR="$work/settings" \
  TSAN_OPTIONS="$TSAN_OPTIONS" "$@"; }

# The sound goes to a device without hardware.
export PULSE_SERVER=unix:$work/settings/sound
as_user pulseaudio -n --daemonize=no --exit-idle-time=-1 --use-pid-file=no --load=module-null-sink \
  --load="module-native-protocol-unix socket=$work/settings/sound auth-anonymous=1" >"$work/pulse" 2>&1 & programs+=($!)

begin=$SECONDS
as_user env SOLIDVNC_CONFIG_DIR="$work/settings" "$work/server" --port=$port --encryption=require-256 \
  >"$work/log" 2>&1 & programs+=($!)
server=$!
# The first start on a new computer must read many libraries from the disk.
for _ in {1..300}; do grep -qs ' started ' "$work/log" && break; sleep 0.1; done
grep -q ' started ' "$work/log" || fail 'The server does not start.'
echo "The server started after $((SECONDS - begin)) seconds."

probe=$build/vncprobe
[ -x "$probe" ] || fail 'There is no vncprobe. Build the target test_service.'
"$probe" -b 256 -m 100,100 -k "$text"$'\n' -o "$work/picture.ppm" 127.0.0.1::$port | tee "$work/probe"
grep -q '256-bit' "$work/probe" || fail 'The connection does not have 256-bit encryption.'
[ "$(cat "$work/typed")" = "$text" ] || fail "The desktop received: $(cat "$work/typed")"
# The terminal is white, and the rest of the desktop is black.
[ "$(head -c 15 "$work/picture.ppm" | head -2 | tail -1)" = '800 600' ] || fail 'The picture has a wrong size.'
tail -c +16 "$work/picture.ppm" | od -An -v -tx1 -w3 | sort -u | grep -q 'ff ff ff' || fail 'The picture is empty.'

# The terminal has a different pointer than the desktop.
"$build/sendkeys" 127.0.0.1::$port move=100,100 wait=500 pointer | tee "$work/terminal"
"$build/sendkeys" 127.0.0.1::$port move=700,500 wait=500 pointer | tee "$work/desktop"
grep -q '#' "$work/terminal" && grep -q '#' "$work/desktop" || fail 'The client did not get the shape of the pointer.'
if cmp -s "$work/terminal" "$work/desktop"; then fail 'The shape of the pointer did not change.'; fi

# Play a tone of 440 Hz. With ThreadSanitizer, the sound starts only after approximately two seconds.
python3 -c "
import math, sys, wave
with wave.open(sys.argv[1], 'wb') as file:
    file.setparams((1, 2, 44100, 0, 'NONE', ''))
    file.writeframes(b''.join(int(9000 * math.sin(i * 440 * 2 * math.pi / 44100)).to_bytes(2, 'little', signed=True) for i in range(8 * 44100)))
" "$work/settings/tone.wav"
(as_user paplay "$work/settings/tone.wav") & programs+=($!)
"$build/sendkeys" 127.0.0.1::$port wait=5000 sound | tee "$work/sound"
grep -Eq 'sound: [2-5]\.[0-9] seconds, 4[34][0-9] Hz' "$work/sound" || fail "The client did not hear the tone. $(cat "$work/pulse")"

# Send a folder.
mkdir -p "$work/folder/inner"
head -c 5000000 /dev/urandom >"$work/folder/large"
echo small >"$work/folder/inner/small"
"$build/sendkeys" 127.0.0.1::$port send="$work/folder" files=2 | tee "$work/files"
[ "$(grep -c ': done' "$work/files")" = 2 ] || fail 'The server did not get the files.'
diff -r "$work/folder" "$work/settings/Downloads/folder" || fail 'The files are different.'
[ "$(stat -c %U "$work/settings/Downloads/folder/large")" = "$user" ] || fail 'A wrong user owns the files.'

# Play a video. As H.264, it must need much less data than the exact pixels.
as_user gst-launch-1.0 -q videotestsrc pattern=zone-plate kx2=10 ky2=10 kt2=2 num-buffers=450 \
  ! video/x-raw,width=320,height=240,framerate=30/1 ! videoconvert ! ximagesink >"$work/player" 2>&1 & player=$!
programs+=($player)
sleep 1
"$probe" -t 5 -r "$work/exact" 127.0.0.1::$port >"$work/probe"
"$probe" -t 5 -r "$work/h264" -e h264 127.0.0.1::$port >"$work/probe"
exact=$(stat -c %s "$work/exact") h264=$(stat -c %s "$work/h264")
echo "video: $exact bytes with exact pixels, $h264 bytes as H.264"
[ "$h264" -gt 50000 ] && [ "$exact" -gt $((h264 * 4)) ] || fail "The server did not send H.264. $(cat "$work/player")"
# After the video, the picture must be exact again.
"$probe" -q 2000 -e h264 -o "$work/picture.ppm" 127.0.0.1::$port >"$work/probe" & client=$!
wait "$player" || fail "The video did not play. $(cat "$work/player")"
wait "$client"
import -window root -depth 8 "$work/screen.ppm"
cmp "$work/picture.ppm" "$work/screen.ppm" || fail 'The picture is not exact after the video.'

# The text must stay on the clipboard after the user left.
"$probe" -c 'from the client' 127.0.0.1::$port >"$work/probe"
[ "$(timeout 5 xclip -o -selection clipboard -t UTF8_STRING)" = 'from the client' ] || fail 'The desktop did not get the clipboard.'
"$probe" -q 2000 127.0.0.1::$port >"$work/probe" & client=$!
sleep 1
printf 'from the desktop' | xclip -i -selection clipboard
wait "$client"
grep -q 'clipboard: from the desktop' "$work/probe" || fail 'The client did not get the clipboard.'

# Use two monitors while a client is connected. Then make the screen smaller.
"$probe" -q 6000 127.0.0.1::$port >"$work/probe" & client=$!
sleep 1
xrandr --setmonitor left 400/100x600/150+0+0 screen
xrandr --setmonitor right 400/100x600/150+400+0 none
sleep 0.5
# The server reads the screen again only after a change.
xterm -geometry 10x5+500+300 -e sleep 60 & programs+=($!)
sleep 1.5
xrandr --delmonitor right
xrandr --delmonitor left
xrandr --newmode 640x480 25 640 656 752 800 480 490 492 525
xrandr --addmode screen 640x480
xrandr --output screen --off --fb 640x480
xrandr --output screen --mode 640x480
wait "$client"
cat "$work/probe"
grep -q 'size: 800x600, 2 screens' "$work/probe" || fail 'The client did not get two monitors.'
grep -q 'size: 640x480, 1 screens' "$work/probe" || fail 'The client did not get the new size.'

if PROBE_PASSWORD=wrong "$probe" 127.0.0.1::$port >"$work/probe"; then fail 'A wrong password works.'; fi
grep -q ' sign-in-failed ' "$work/log" || fail 'The log does not have the wrong password.'
if grep -qF "$SOLIDVNC_TEST_PASSWORD" "$work/log"; then fail 'The log has the password.'; fi
[ "$(stat -c %a "$work/settings/server.key")" = 600 ] || fail 'Other users can read the key.'

kill -TERM "$server"
wait "$server" || fail 'The server did not stop correctly.'
grep -q ' stopped' "$work/log" || fail 'The server did not write its stop to the log.'
cat "$work/log"
echo 'PASSED'
