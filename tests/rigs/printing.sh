#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Print on this computer, and get the document at a client. The print system is
# CUPS. The script needs cups, cups-filters, poppler-utils, python3, Xvfb and
# xterm.
#
# Usage: printing.sh BUILD_DIRECTORY
#
# SOLIDVNC_TEST_USER and SOLIDVNC_TEST_PASSWORD give the account. The script
# adds a printer to the computer, and removes it. The caller must be the
# administrator.
set -euo pipefail

build=$(realpath "$1")
export PROBE_USER=$SOLIDVNC_TEST_USER PROBE_PASSWORD=$SOLIDVNC_TEST_PASSWORD DISPLAY=:94
port=5994
queue=SolidVNC
work=$(mktemp -d)
programs=()
trap 'kill "${programs[@]}" 2>/dev/null || true; wait; rm -rf "$work"' EXIT

# Stop with a message and the logs.
#   $1  The message.
fail() {
  echo "FAILED: $1"
  lpstat -t || true
  tail -n 30 "$work"/log "$work"/client* /var/log/cups/error_log 2>/dev/null
  exit 1
}

# Wait for a condition, at most 30 seconds.
#   $1  The message for a failure.
#   $@  The command.
wait_for() {
  local message=$1
  shift
  for _ in {1..150}; do
    if "$@" >/dev/null 2>&1; then return; fi
    sleep 0.2
  done
  fail "$message"
}

if ! lpstat -r | grep -q 'is running'; then
  cupsd -f & programs+=($!)
fi
wait_for 'CUPS does not operate.' lpstat -e -r
Xvfb "$DISPLAY" -screen 0 640x480x24 -ac -noreset >/dev/null 2>&1 & programs+=($!)
wait_for 'There is no X server.' test -S /tmp/.X11-unix/X94
xterm -e sleep 100 & programs+=($!)
mkdir "$work/settings" "$work/temporary"
TMPDIR=$work/temporary SOLIDVNC_CONFIG_DIR=$work/settings "$build/solidvnc-server" --port=$port "--permissions=$PROBE_USER:normal" >"$work/log" 2>&1 & server=$!
programs+=($server)
wait_for 'The server did not start.' grep -q ' started ' "$work/log"
if lpstat -p $queue 2>/dev/null; then fail 'There is a printer before a user connects.'; fi

python3 "$(dirname "$0")/pages.py" "$work/document.pdf"

# Print the document while a client is connected.
#   $1  The format that the client accepts: pdf or images.
#   $@  The options of lp.
examine() {
  local format=$1
  shift
  mkdir "$work/$format"
  HOME=$work/$format "$build/sendkeys" 127.0.0.1::$port printer="$format" files=1 wait=1000 >"$work/client-$format" 2>&1 & local client=$!
  wait_for 'The user does not add a printer.' lpstat -p $queue
  [[ $(lpstat -l -p $queue) == *'Test Printer (SolidVNC)'* ]] || fail 'The printer has a wrong name.'
  lp -d $queue -t 'The title' "$@" "$work/document.pdf"
  wait "$client" || fail 'The client did not connect.'
  cat "$work/client-$format"
  grep -q 'file received The title: done' "$work/client-$format" || fail "The client did not get the document ($format)."
  document=$(sed -n 's/^print .*, \(\/.*\)$/\1/p' "$work/client-$format")
  for _ in {1..150}; do lpstat -p $queue >/dev/null 2>&1 || return 0; sleep 0.2; done
  fail 'The printer stays after the user left.'
}

examine pdf -n 2 -o sides=two-sided-long-edge
grep -q 'pdf, 2 copies, sides 1, color' "$work/client-pdf" || fail 'The settings are wrong.'
[ "$(pdftotext "$document" - | grep -c 'Page [123]$')" = 3 ] || fail 'The document is not complete.'

examine images -o print-color-mode=monochrome
grep -q 'images, 1 copies, sides 0, gray' "$work/client-images" || fail 'The settings are wrong.'
[ "$(grep -c 'page 2480 x 350[78], 300 dpi, not empty' "$work/client-images")" = 3 ] || fail 'The page images are wrong.'

[ "$(grep -c ' printed .*detail="The title"' "$work/log")" = 2 ] || fail 'The log does not have the print jobs.'
[ -z "$(find "$work/temporary" -type f)" ] || fail 'A document stays on the computer.'
kill -TERM $server
wait $server || fail 'The server did not stop correctly.'
[ -z "$(ls "$work/temporary")" ] || fail 'The directory of the documents stays.'
cat "$work/log"
echo PASSED
