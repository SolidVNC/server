#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Show the approval question on macOS, and make sure that the server refuses
# the client if nobody answers. The picture of the question also goes to the
# log, as text.
#
# Usage: question-macos.sh BUILD_DIRECTORY PICTURE.png
#
# SOLIDVNC_TEST_USER and SOLIDVNC_TEST_PASSWORD give the account.
set -euo pipefail

build=$1
picture=$2
port=5994
export PROBE_USER=$SOLIDVNC_TEST_USER PROBE_PASSWORD=$SOLIDVNC_TEST_PASSWORD
work=$(mktemp -d)
export SOLIDVNC_CONFIG_DIR=$work
"$build/solidvnc-server" --port=$port --permissions="$PROBE_USER:normal" --approval=always --approval-seconds=8 >"$work/log" 2>&1 &
server=$!
trap 'kill $server 2>/dev/null || true; rm -rf "$work"' EXIT
for _ in {1..100}; do grep -qs ' started ' "$work/log" && break; sleep 0.1; done

"$build/vncprobe" 127.0.0.1::$port >"$work/probe" 2>&1 & client=$!
sleep 4
screencapture -x "$picture"
sips -Z 1000 "$picture" >/dev/null
echo "::group::question.png"
base64 -i "$picture"
echo "::endgroup::"
if wait $client; then
  echo 'FAILED: The client connected without an answer.'
  exit 1
fi
cat "$work/log"
echo 'PASSED'
