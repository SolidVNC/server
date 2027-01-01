#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Install the service on macOS, and connect to it on the desktop.
#
# Usage: service-macos.sh BUILD_DIRECTORY PICTURE
#
# The script changes the computer and its privacy settings, thus use it only on
# a test machine. A user must be logged on, and the script uses sudo.
# SOLIDVNC_TEST_USER and SOLIDVNC_TEST_PASSWORD give the account.
set -euo pipefail

build=$1
picture=$2
port=5997
program=/usr/local/sbin/solidvnc-server
settings='/Library/Application Support/SolidVNC'
export PROBE_USER=$SOLIDVNC_TEST_USER PROBE_PASSWORD=$SOLIDVNC_TEST_PASSWORD

# Stop with a message and the logs.
#   $1  The message.
fail() {
  echo "FAILED: $1"
  sudo cat "$settings/activity.log" || true
  sudo launchctl print system/com.solidvnc.server | head -40 || true
  launchctl print "gui/$(id -u)/com.solidvnc.server.helper" | head -40 || true
  exit 1
}

sudo mkdir -p /usr/local/sbin
sudo install -m 755 "$build/solidvnc-server" "$program"

# A person gives these permissions in System Settings. The build machine has
# them for its own programs, thus copy the entries.
for permission in kTCCServiceScreenCapture kTCCServiceAccessibility kTCCServicePostEvent \
  kTCCServiceSystemPolicyDownloadsFolder; do
  sudo sqlite3 '/Library/Application Support/com.apple.TCC/TCC.db' "
    CREATE TEMP TABLE entry AS SELECT * FROM access WHERE auth_value = 2 AND client_type = 1 LIMIT 1;
    UPDATE entry SET service = '$permission', client = '$program', csreq = NULL;
    INSERT OR REPLACE INTO access SELECT * FROM entry;"
done

sudo "$program" --install
printf 'port = 5901\npermissions = %s:normal\n' "$PROBE_USER" | sudo tee "$settings/server.conf" >/dev/null
# A device management service makes this file from its profile. It replaces the port.
policy='/Library/Managed Preferences/com.solidvnc.server.plist'
sudo mkdir -p "$(dirname "$policy")"
sudo plutil -create xml1 "$policy"
sudo plutil -insert port -integer $port "$policy"
sudo plutil -insert notify -bool false "$policy"
sudo "$program" --install
[ "$(sudo stat -f '%Su %Lp' "$settings")" = 'root 700' ] || fail 'Other users can read the secret key.'

for _ in {1..50}; do pgrep -u "$(id -u)" -f 'solidvnc-server --helper' >/dev/null && break; sleep 0.2; done
pgrep -u "$(id -u)" -f 'solidvnc-server --helper' >/dev/null || fail 'There is no helper with the account of the user.'
sleep 2
"$build/vncprobe" -b 256 -m 100,100 -o "$picture" 127.0.0.1::$port || fail 'The client cannot connect.'
[ "$(tail -c +20 "$picture" | xxd -p -c 3 | sort -u | wc -l)" -gt 1 ] || fail 'The picture has only one color.'
"$build/sendkeys" 127.0.0.1::$port move=300,300 wait=1000 pointer || fail 'The client cannot move the pointer.'
file=solidvnc-test-$RANDOM.bin
head -c 3000000 /dev/urandom >"/tmp/$file"
"$build/sendkeys" 127.0.0.1::$port send="/tmp/$file" files=1
cmp "/tmp/$file" "$HOME/Downloads/$file" || fail 'The user does not have the file.'

# Print on the printer of the client, as a PDF file and as pictures.
python3 "$(dirname "$0")/pages.py" /tmp/solidvnc-pages.pdf
for format in pdf images; do
  "$build/sendkeys" 127.0.0.1::$port printer=$format files=1 >/tmp/solidvnc-print 2>&1 & client=$!
  for _ in {1..100}; do lpstat -p SolidVNC >/dev/null 2>&1 && break; sleep 0.2; done
  lp -d SolidVNC -t 'The title' /tmp/solidvnc-pages.pdf || fail 'The user does not add a printer.'
  wait $client || true
  cat /tmp/solidvnc-print
  grep -q "^print The title: $format, 1 copies" /tmp/solidvnc-print || fail "The client did not get the document ($format). $(lpstat -t)"
  # The server removes the printer after the client left.
  for _ in {1..100}; do lpstat -p SolidVNC >/dev/null 2>&1 || break; sleep 0.2; done
  if lpstat -p SolidVNC 2>/dev/null; then fail 'The printer stays after the user left.'; fi
done
[ "$(grep -c '^page .* not empty' /tmp/solidvnc-print)" = 3 ] || fail 'The page images are wrong.'

sudo cat "$settings/activity.log"
sudo "$program" --state | grep -qx "port = $port" || fail 'The server does not use the policy.'
if sudo "$program" --change --notify=on; then fail 'The administrator of the computer changed a locked setting.'; fi
sudo rm "$policy"
sudo "$program" --uninstall
sleep 1
if pgrep -f 'solidvnc-server --'; then fail 'A program of the service still operates.'; fi
echo 'PASSED'
