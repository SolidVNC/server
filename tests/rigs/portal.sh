#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Examine the permission prompt of the desktop portal, and find how long the
# desktop remembers the answer.
#
# Usage: portal.sh DESKTOP BUILD KEYSYM...
#   DESKTOP  gnome or kde
#   BUILD    The directory with the programs sharetrial and press.
#   KEYSYM   The keys that answer the prompt, as X11 key symbols.
#
# If PICTURES has a value, it is the start of the file names for pictures of
# the prompt (GNOME only).
set -u
desktop=$1
build=$(realpath "$2")
shift 2
rig=$(dirname "$0")/wayland.sh
token=$(mktemp)
trap 'rm -f "$token"' EXIT
export SHARETRIAL_TOKEN_FILE=$token RIG_FULL_ACCESS=1

echo '== First start: press the keys in the prompt'
timeout 90 "$rig" "$desktop" bash -c "
  '$build/press' 5 '${PICTURES:--}' $* &
  timeout 25 '$build/sharetrial' --only portal
  echo '== Second start: nobody answers a prompt'
  timeout 25 '$build/sharetrial' --only portal | grep -v ^#"
echo '== After a restart of the desktop: nobody answers a prompt'
timeout 60 "$rig" "$desktop" timeout 25 "$build/sharetrial" --only portal | grep -v '^#'
exit 0
