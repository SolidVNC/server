#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Give two users own desktops at the same time, go back to a desktop after a
# new connection, print, and log off. The script needs xvfb, xterm,
# x11-xserver-utils, cups, cups-filters, poppler-utils, python3 and an Xsession
# program of the distribution.
#
# Usage: own_desktops.sh BUILD_DIRECTORY PICTURE_DIRECTORY
#
# SOLIDVNC_TEST_USER and SOLIDVNC_TEST_PASSWORD give the first account. The
# script adds a second one, and removes it. It must start as root.
set -euo pipefail

build=$(realpath "$1")
pictures=$(realpath -m "$2")
port=5993
host=127.0.0.1::$port
first=$SOLIDVNC_TEST_USER
second=svsecond
export PROBE_PASSWORD=$SOLIDVNC_TEST_PASSWORD
work=$(mktemp -d)
# The users start the helper, thus they must be able to open its directory.
chmod 711 "$work"
program=$work/solidvnc-server
settings=/etc/solidvnc/server.conf
server=
printing=
unit=solidvnc-own-desktops
install -d -m 755 "$pictures"
install -m 755 "$build/solidvnc-server" "$program"

# Tell if the computer has systemd. A container can operate without it.
has_systemd() { [ -d /run/systemd/system ]; }

# Start the service, with the options of its file for systemd.
start_server() {
  local command=("$program" --service)
  if has_systemd; then
    local options
    mapfile -t options < <(grep -E '^(KillMode|Protect.*)=' "$(dirname "$0")/../../packaging/systemd/solidvnc-server.service")
    command=(systemd-run --quiet --pipe --wait --collect "--unit=$unit" "${options[@]/#/--property=}" "${command[@]}")
  fi
  "${command[@]}" >"$work/server.log" 2>&1 & server=$!
}

# Stop the service, and give its result.
stop_server() {
  if has_systemd; then systemctl stop "$unit"; else kill -TERM "$server"; fi
  wait "$server"
}

# Stop the server, and remove the changes to the computer.
finish() {
  if [ -n "$server" ]; then stop_server || true; fi
  if [ -n "$printing" ]; then kill "$printing"; fi
  rm -f "$settings"
  if [ -f "$work/server.conf" ]; then cp "$work/server.conf" "$settings"; fi
  rm -rf "$work" "$(getent passwd "$first" | cut -d: -f6)"/{.xsession,typed}
  # A program in the background, for example an agent for keys, can continue after the log off.
  pkill -KILL -u "$second" || true
  userdel -r "$second" || true
}
trap finish EXIT

# Stop with a message and the logs.
#   $1  The message.
fail() {
  echo "FAILED: $1"
  cat "$work"/*.log
  tail -n 20 /home/*/.xsession-errors 2>/dev/null || true
  ps -ef | grep -E 'Xvfb|solidvnc|xterm' | grep -v grep || true
  exit 1
}

# Wait for a condition, at most 20 seconds.
#   $1  The message for a failure.
#   $@  The command.
wait_for() {
  local message=$1
  shift
  for _ in {1..100}; do
    if "$@" >/dev/null 2>&1; then return; fi
    sleep 0.2
  done
  fail "$message"
}

# Connect, save a picture, and examine the color of the last pixel.
#   $1  The user.
#   $2  The color, as six hexadecimal digits.
examine_color() {
  PROBE_USER=$1 "$build/vncprobe" -o "$pictures/$1.ppm" "$host" >"$work/probe-$1.log" 2>&1 || fail "The user $1 cannot connect."
  local color
  color=$(tail -c 3 "$pictures/$1.ppm" | xxd -p)
  [ "$color" = "$2" ] || fail "The desktop of $1 has the color $color, not $2."
}

# Count the starts of the server.
starts() { grep -c ' started ' "$work/server.log"; }

# Change settings, and wait until the service uses them.
#   $@  The settings, as options.
change() {
  local before
  before=$(starts)
  "$program" --change "$@"
  for _ in {1..100}; do
    if [ "$(starts)" -gt "$before" ]; then return; fi
    sleep 0.2
  done
  fail 'The service does not use the new settings.'
}

# Get the process of the X server of a user.
#   $1  The user.
screen_of() { pgrep -u "$1" -x Xvfb; }

# Tell if the system has a session for the own desktop of a user. It has no seat,
# because no monitor shows it.
#   $1  The user.
has_session() {
  local session
  for session in $(loginctl list-sessions --no-legend | awk -v user="$1" '$3 == user { print $1 }'); do
    if [ "$(loginctl show-session "$session" -p Type -p Seat --value | xargs)" = x11 ]; then return; fi
  done
  return 1
}

# Tell if a user can open a desktop with the variables of its programs.
#   $1  The user.
#   $2  The owner of the desktop.
can_open() {
  local variables
  mapfile -t variables < <(tr '\0' '\n' <"/proc/$(pgrep -u "$2" -x tee)/environ" | grep -E '^(DISPLAY|XAUTHORITY)=')
  [ "${#variables[@]}" = 2 ] || fail 'The programs of the desktop do not have its address.'
  runuser -u "$1" -- env "${variables[@]}" xset q >/dev/null 2>&1
}

# Get the name of the printer for the own desktop of a user.
#   $1  The user.
queue_of() { echo "SolidVNC-desktop-$(id -u "$1")"; }

# Tell if a user can see a printer.
#   $1  The user.
#   $2  The printer.
sees_printer() { runuser -u "$1" -- lpstat -e | grep -qx "$2"; }

# Examine the document that a client got.
#   $1  The user of the client.
examine_document() {
  local document
  cat "$work/client-$1.log"
  [ "$(grep -c '^print ' "$work/client-$1.log")" = 1 ] || fail "The client of $1 did not get one document."
  grep -q "^print For $1: pdf, 1 copies" "$work/client-$1.log" || fail "The client of $1 got a wrong document."
  document=$(sed -n 's/^print .*, \(\/.*\)$/\1/p' "$work/client-$1.log")
  [ "$(pdftotext "$document" - | grep -c 'Page [123]$')" = 3 ] || fail 'The document is not complete.'
}

# Prepare the desktop of a user. The window is at the pointer, thus it gets the
# keys without a window manager. The desktop ends at the end of the text that
# the user types.
#   $1  The user.
#   $2  The color.
prepare() {
  local home
  home=$(getent passwd "$1" | cut -d: -f6)
  install -d -o "$1" "$home"
  printf 'xsetroot -solid "#%s"\nexec xterm -geometry 150x45+0+0 -e "tee typed"\n' "$2" >"$home/.xsession"
  chown "$1" "$home/.xsession"
}

useradd -m "$second"
echo "$second:$PROBE_PASSWORD" | chpasswd
prepare "$first" aa2200
prepare "$second" 0033cc

install -d -m 700 /etc/solidvnc
if [ -f "$settings" ]; then cp "$settings" "$work/server.conf"; fi
source=$(dirname "$0")/../../packaging/pam
for name in solidvnc solidvnc-desktop; do
  if [ ! -f /etc/pam.d/$name ]; then cp "$source/$name.debian" /etc/pam.d/$name; fi
done
printf 'port = %s\npermissions = %s:normal, %s:normal\nown-desktop = on\ndesktop-size = 1000x700\nnotify = off\n' \
  $port "$first" "$second" >"$settings"
start_server
wait_for 'The server did not start.' grep -q ' started ' "$work/server.log"
if pgrep -x Xvfb -u "$first"; then fail 'There is a desktop before the user connects.'; fi

echo '== Two users at the same time'
examine_color "$first" aa2200 & one=$!
examine_color "$second" 0033cc & two=$!
wait $one || exit 1
wait $two || exit 1
[ "$(head -c 15 "$pictures/$first.ppm" | sed -n 2p)" = '1000 700' ] || fail 'The size is wrong.'
can_open "$first" "$first" || fail 'A user cannot open the own desktop.'
if has_systemd; then
  loginctl list-sessions --no-legend
  for user in "$first" "$second"; do
    has_session "$user" || fail "The system has no session for $user."
  done
fi
if can_open "$second" "$first"; then fail 'A user can open the desktop of a different user.'; fi

echo '== Each user prints on the own printer'
if ! lpstat -r | grep -q 'is running'; then cupsd -f & printing=$!; fi
wait_for 'CUPS does not operate.' lpstat -e -r
python3 "$(dirname "$0")/pages.py" "$work/document.pdf"
chmod 644 "$work/document.pdf"
clients=()
for user in "$first" "$second"; do
  mkdir "$work/home-$user"
  HOME=$work/home-$user PROBE_USER=$user "$build/sendkeys" "$host" printer=pdf files=1 wait=1000 >"$work/client-$user.log" 2>&1 & clients+=($!)
done
for user in "$first" "$second"; do wait_for "There is no printer for $user." sees_printer "$user" "$(queue_of "$user")"; done
if sees_printer "$second" "$(queue_of "$first")"; then fail 'A user can see the printer of a different user.'; fi
if runuser -u "$second" -- lp -d "$(queue_of "$first")" "$work/document.pdf"; then fail 'A user can print on the printer of a different user.'; fi
for user in "$first" "$second"; do runuser -u "$user" -- lp -d "$(queue_of "$user")" -t "For $user" "$work/document.pdf"; done
wait "${clients[@]}" || fail 'A client did not connect.'
for user in "$first" "$second"; do examine_document "$user"; done
wait_for 'A printer stays after its user left.' bash -c '! lpstat -e | grep SolidVNC-desktop'

echo '== The desktop continues after the connection'
before=$(screen_of "$first")
change --idle-minutes=60
PROBE_USER=$first "$build/sendkeys" "$host" text=hello ff0d wait=500 || fail 'The client cannot send keys.'
PROBE_USER=$first "$build/sendkeys" "$host" text=again ff0d wait=500 || fail 'The client cannot send keys.'
[ "$(cat "$(getent passwd "$first" | cut -d: -f6)/typed")" = $'hello\nagain' ] || fail 'The text is not in the desktop.'
[ "$(screen_of "$first")" = "$before" ] || fail 'The user has a different desktop.'

echo '== Log off'
PROBE_USER=$first "$build/sendkeys" "$host" ffe3+64 wait=8000 >"$work/log-off.log" 2>&1 & client=$!
wait_for 'The desktop stays after the log off.' bash -c "! pgrep -u $first -x Xvfb"
wait $client || true
[ -n "$(screen_of "$second")" ] || fail 'The desktop of the other user ended.'
examine_color "$first" aa2200

echo '== A different command'
change --last-user=log-off '--desktop-command=xsetroot -solid "#118811"; echo private; exec sleep 100'
PROBE_USER=$first "$build/sendkeys" "$host" wait=100 || fail 'The client cannot connect.'
wait_for 'The server does not log the last user off.' bash -c "! pgrep -u $first -x Xvfb"
examine_color "$first" 118811
if grep -q private "$work/server.log"; then fail 'The log has the messages of the programs of a user.'; fi
grep -qx private "$(getent passwd "$first" | cut -d: -f6)/.xsession-errors" || fail 'The user does not get the messages of the programs.'

echo '== A desktop that does not start'
wait_for 'The server does not log the last user off.' bash -c "! pgrep -u $first -x Xvfb"
change '--desktop-command=exit 1'
if PROBE_USER=$first timeout 30 "$build/vncprobe" "$host" >"$work/probe.log" 2>&1; then fail 'The client connects without a desktop.'; fi
grep -q 'user="'"$first"'" detail="The desktop ended.' "$work/server.log" || fail 'The log does not have the cause.'

stop_server || fail 'The server did not stop correctly.'
server=
if pgrep -x Xvfb -u "$first,$second"; then fail 'A desktop stays after the end of the server.'; fi
if compgen -G '/tmp/solidvnc-??????' || compgen -G '/run/user/*/solidvnc-??????'; then fail 'A directory of a desktop stays.'; fi
cat "$work/server.log"
echo PASSED
