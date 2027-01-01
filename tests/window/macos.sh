#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Start the settings window on macOS without a server, and take a picture.
#   $1  The window program.
#   $2  The directory for the screenshot.
set -euo pipefail
mkdir -p "$2"
chmod +x "$1"
"$1" &
window=$!
sleep 8
screencapture -x "$2/window.png"
sips -Z 1400 "$2/window.png" >/dev/null
echo "::group::window.png"
base64 -i "$2/window.png"
echo "::endgroup::"
if ! kill "$window"; then
  echo "FAILED: The window ended."
  exit 1
fi
echo "PASSED"
