#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Install the server from the disk image, start its window and its service, and
# install it again as an update. The script changes the system and uses sudo,
# thus use it only on a computer that you do not need.
#
# Usage: macos.sh IMAGE.dmg PICTURES
#   PICTURES  The directory for the screenshots.
set -euo pipefail
pictures=$2
mkdir -p "$pictures"
volume='/Volumes/SolidVNC Server'
application='/Applications/SolidVNC Server.app'
server=/Library/SolidVNC/solidvnc-server

# Stop with a message.
# $1  The message.
fail() {
  echo "FAILED: $1"
  tail -n 50 /var/log/install.log
  exit 1
}

# Take a screenshot, and also write it in the log.
# $1  The name of the picture.
take_picture() {
  screencapture -x "$pictures/$1.png"
  sips -Z 1400 "$pictures/$1.png" >/dev/null
  echo "::group::$1.png"
  base64 -i "$pictures/$1.png"
  echo "::endgroup::"
}

# Show the number of the process of the service, or nothing.
service_process() { pgrep -f "^$server --service" || true; }

hdiutil attach -quiet -readonly "$1"
[ -s "$volume/.DS_Store" ] && [ -s "$volume/.background.tiff" ] || fail 'The window of the image has no picture.'
open "$volume"
sleep 8
take_picture image
cp "$volume/Install SolidVNC Server.pkg" server.pkg
open "$volume/Install SolidVNC Server.pkg"
sleep 8
take_picture installer
killall Installer || true
hdiutil detach -quiet -force "$volume"

sudo installer -pkg server.pkg -target / || fail 'The installation failed.'
[ -z "$(service_process)" ] || fail 'The installer started the service.'
[ "$(stat -f '%Su %Lp' /Library/SolidVNC "$server" | sort -u)" = 'root 755' ] || fail 'Other users can change the server.'
[ -f /etc/pam.d/solidvnc ] || fail 'There is no file for the sign-in.'
codesign --verify --strict --verbose=2 "$server"
codesign --verify --deep --strict --verbose=2 "$application"
plutil -lint "$application/Contents/Info.plist"
for program in "$server" "$application/Contents/MacOS/solidvnc-server-window"; do
  lipo "$program" -verify_arch arm64 x86_64
done
"$server" --help >/dev/null

open "$application"
sleep 8
take_picture window
pkill -f 'MacOS/solidvnc-server-window' || fail 'The window ended.'

sudo "$server" --install
sleep 2
first=$(service_process)
[ -n "$first" ] || fail 'The service does not operate.'
sudo installer -pkg server.pkg -target / || fail 'The update failed.'
sleep 2
second=$(service_process)
[ -n "$second" ] && [ "$second" != "$first" ] || fail 'The update did not start the service again.'
sudo "$server" --uninstall
echo 'PASSED'
