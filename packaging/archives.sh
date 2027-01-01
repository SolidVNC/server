#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Make one archive for each system from the programs that CI built.
#
# Usage: archives.sh PROGRAMS OUTPUT
#   PROGRAMS  The directory with the artifacts of CI: sharetrial-TARGET from
#             clang-retro, and program-SYSTEM from Linux and macOS.
#   OUTPUT    The directory for the archives.
set -euo pipefail
source=$(cd "$(dirname "$0")/.." && pwd)
programs=$(cd "$1" && pwd)
mkdir -p "$2"
output=$(cd "$2" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# Make the directory for one archive, with the texts that each archive has.
# $1  The name of the archive.
# $2  The file with the license notices.
# $@  The programs.
prepare() {
  local directory=$work/$1 notices=$2
  shift 2
  mkdir "$directory"
  cp "$@" "$directory"
  chmod 755 "$directory"/*
  cp "$source/LICENSE" "$source/COPYRIGHT.md" "$notices" "$directory"
  # The archive does not have the other pages.
  sed -E 's,\]\(([a-z-]+\.md),](https://github.com/SolidVNC/server/blob/main/docs/\1,g' \
    "$source/docs/server.md" >"$directory/README.md"
}

# Make the archive for Windows.
# $1  The target of clang-retro.
windows() {
  local name=solidvnc-server-$1 from=$programs/sharetrial-$1
  local files=("$from/solidvnc-server.exe" "$from/solidvnc-server-window.exe")
  # Windows before Vista cannot load the library for the logon screen.
  if [ -f "$from/solidvnc-logon.dll" ]; then files+=("$from/solidvnc-logon.dll"); fi
  prepare "$name" "$from/notices/third-party.txt" "${files[@]}"
  (cd "$work" && zip -qr "$output/$name.zip" "$name")
}

# Make the archive for Linux or macOS.
# $1  The end of the archive name.
# $2  The artifact with the server.
# $3  The artifact with the window and the notices.
# $@  The PAM files.
unix() {
  local name=solidvnc-server-$1 server=$programs/$2 window=$programs/$3
  shift 3
  prepare "$name" "$window/notices/third-party.txt" "$server/solidvnc-server" "$window/solidvnc-server-window"
  mkdir "$work/$name/pam"
  cp "${@/#/$source/packaging/pam/}" "$work/$name/pam"
  tar -C "$work" --owner=0 --group=0 -czf "$output/$name.tar.gz" "$name"
}

for target in win95 winxp win7-x64 win10-arm64; do windows "$target"; done
unix macos11-arm64 program-macos-15 sharetrial-macos11-arm64 solidvnc.macos
unix macos11-x86_64 program-macos-15-intel sharetrial-macos11-x86_64 solidvnc.macos
unix linux-x86_64 program-linux-x86_64 program-linux-x86_64 solidvnc.debian solidvnc.fedora \
  solidvnc-desktop.debian solidvnc-desktop.fedora
ls -l "$output"
