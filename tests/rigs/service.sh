#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Install the service on a computer with systemd, connect to the logon screen,
# log on with the keyboard of the client, stay connected on the desktop of the
# user, send a file, and record the session.
#
# Usage: service.sh BUILD_DIRECTORY PICTURE_DIRECTORY
#
# The script changes the computer, thus use it only on a test machine. It must
# start as root. It needs lightdm, lightdm-gtk-greeter, openbox and the dummy
# driver of Xorg. SOLIDVNC_TEST_USER and SOLIDVNC_TEST_PASSWORD give the account.
set -euo pipefail

build=$(realpath "$1")
pictures=$(realpath -m "$2")
port=5997
host=127.0.0.1::$port
export PROBE_USER=$SOLIDVNC_TEST_USER PROBE_PASSWORD=$SOLIDVNC_TEST_PASSWORD
install -d -m 755 "$pictures"

# Stop with a message and the logs.
#   $1  The message.
fail() {
  echo "FAILED: $1"
  journalctl --no-pager -u solidvnc-server -u lightdm | tail -50
  tail -30 /var/log/lightdm/lightdm.log 2>/dev/null || true
  loginctl seat-status seat0 || true
  exit 1
}

# Wait until the helper has an account.
#   $1  The name of the user.
wait_helper() {
  for _ in {1..150}; do
    if pgrep -u "$1" -f 'solidvnc-server --helper' >/dev/null; then echo "The account of the helper: $1"; return; fi
    sleep 0.2
  done
  ps -ef | grep solidvnc-server || true
  fail "There is no helper with the account $1."
}

# Save a picture, and make sure that it is not empty.
#   $1  The name of the picture.
save_picture() {
  "$build/vncprobe" -b 256 -o "$pictures/$1.ppm" "$host" || fail "The client cannot connect ($1)."
  [ "$(tail -c +20 "$pictures/$1.ppm" | xxd -p -c 3 | sort -u | wc -l)" -gt 1 ] || fail "The picture has only one color ($1)."
}

install -d /etc/lightdm /etc/X11
cat >/etc/X11/xorg.conf <<'END'
Section "Device"
  Identifier "dummy"
  Driver "dummy"
  VideoRam 32768
EndSection
Section "Monitor"
  Identifier "monitor"
  HorizSync 5-200
  VertRefresh 5-200
EndSection
Section "Screen"
  Identifier "screen"
  Device "dummy"
  Monitor "monitor"
  DefaultDepth 24
  SubSection "Display"
    Depth 24
    Modes "1024x768"
  EndSubSection
EndSection
END
cat >/etc/lightdm/lightdm.conf <<'END'
[Seat:*]
greeter-session=lightdm-gtk-greeter
greeter-hide-users=true
greeter-show-manual-login=true
user-session=openbox
END

# The first start makes the directory. The service must read the settings after that.
install -m 755 "$build/solidvnc-server" /usr/local/sbin/solidvnc-server
/usr/local/sbin/solidvnc-server --install
printf 'port = 5901\npermissions = %s:normal\nnotify = off\n' "$PROBE_USER" >/etc/solidvnc/server.conf
# The policy of the organization replaces the port.
install -d -m 755 /etc/solidvnc/policy
echo "port = $port" >/etc/solidvnc/policy/server.conf
/usr/local/sbin/solidvnc-server --install
for file in server.conf server.key; do
  if runuser -u "$PROBE_USER" -- cat "/etc/solidvnc/$file" >/dev/null 2>&1; then fail "Other users can read $file."; fi
done
runuser -u "$PROBE_USER" -- cat /etc/solidvnc/policy/server.conf || fail 'The users cannot read the policy.'

systemctl restart lightdm || fail 'The logon screen does not start.'
wait_helper lightdm
sleep 2
save_picture logon-screen

"$build/sendkeys" "$host" "text=$PROBE_USER" ff0d wait=1500 "text=$PROBE_PASSWORD" ff0d wait=1000 || fail 'The client cannot send keys.'
wait_helper "$PROBE_USER"
xterm_environment=(env DISPLAY=:0 XAUTHORITY="/home/$PROBE_USER/.Xauthority")
runuser -u "$PROBE_USER" -- "${xterm_environment[@]}" xterm -e 'whoami; sleep 60' &
sleep 2
save_picture desktop

head -c 3000000 /dev/urandom >"$pictures/file.bin"
"$build/sendkeys" "$host" send="$pictures/file.bin" files=1
cmp "$pictures/file.bin" "/home/$PROBE_USER/Downloads/file.bin" || fail 'The user does not have the file.'
[ "$(stat -c %U "/home/$PROBE_USER/Downloads/file.bin")" = "$PROBE_USER" ] || fail 'A wrong user owns the file.'
rm "$pictures/file.bin"

"$build/sendkeys" "$host" wait=6000 & client=$!
sleep 3
/usr/local/sbin/solidvnc-server --start-recording
sleep 1
/usr/local/sbin/solidvnc-server --state | grep -qx 'recording = on' || fail 'The server does not record the session.'
wait "$client"
sleep 2
recording=$(find /var/lib/solidvnc -name '*.svr')
[ "$(tail -qc 8 "$recording")" = SVNCEND ] || fail 'The recording has no end.'
[ "$(stat -c '%U %a' "$recording")" = 'root 600' ] || fail 'Other users can read the recording.'

journalctl --no-pager -o cat -u solidvnc-server
/usr/local/sbin/solidvnc-server --uninstall
if systemctl is-active solidvnc-server; then fail 'The service still operates.'; fi
rm -r /etc/solidvnc/policy
echo 'PASSED'
