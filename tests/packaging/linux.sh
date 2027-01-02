#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Install the package on Ubuntu, start the service, install an update and remove
# the package. The caller must be root, and the computer must use systemd. Use
# the script only on a computer that you do not need.
#
# Usage: linux.sh PACKAGE.deb UPDATE.deb
#   UPDATE.deb  The same package with a higher version.
set -euo pipefail
export DEBIAN_FRONTEND=noninteractive
unit=/etc/systemd/system/solidvnc-server.service

# Stop with a message.
# $1  The message.
fail() {
  echo "FAILED: $1"
  journalctl -n 50 --no-pager
  exit 1
}

# Show the number of the process of the service, or 0.
service_process() { systemctl show -P MainPID solidvnc-server; }

apt-get install -y -qq "$(realpath "$1")" || fail 'The installation failed.'
[ ! -e $unit ] || fail 'The package started the service.'
solidvnc-server --help >/dev/null
if ldd /usr/bin/solidvnc-server-window | grep 'not found'; then fail 'The window needs more packages.'; fi

solidvnc-server --install
first=$(service_process)
[ "$first" != 0 ] || fail 'The service does not operate.'

apt-get install -y -qq "$(realpath "$2")" || fail 'The update failed.'
second=$(service_process)
[ "$second" != 0 ] && [ "$second" != "$first" ] || fail 'The service did not start again after the update.'
[ "$(readlink "/proc/$second/exe")" = /usr/lib/solidvnc-server/solidvnc-server ] || fail 'The service uses an old program.'

apt-get remove -y -qq solidvnc-server || fail 'The package stays.'
[ "$(service_process)" = 0 ] && [ ! -e $unit ] && [ ! -e /usr/lib/solidvnc-server ] || fail 'The package left the service.'
[ -s /etc/solidvnc/server.key ] || fail 'The package removed the identity of the computer.'
echo PASSED
