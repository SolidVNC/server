#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Make one archive for Linux, and for each version of Windows, from the programs
# that CI built. Also make the installers for Windows XP and later, and for
# Ubuntu. packaging/macos has the installer for macOS.
#
# Usage: archives.sh PROGRAMS OUTPUT
#   PROGRAMS  The directory with the artifacts of CI: sharetrial-TARGET from
#             clang-retro, and program-linux-x86_64.
#   OUTPUT    The directory for the archives and the installers.
#
# Environment:
#   BUILD_NUMBER  The last part of the version of the installers.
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
  # Windows 95 and NT 4 do not have Windows Installer.
  if [ "$1" != win95 ]; then "$source/packaging/windows/build.sh" "$1" "$work/$name" "$output/$name.msi"; fi
}

# Make the archive for Linux.
# $1  The processor.
linux() {
  local name=solidvnc-server-linux-$1 from=$programs/program-linux-$1
  prepare "$name" "$from/notices/third-party.txt" "$from/solidvnc-server" "$from/solidvnc-server-window"
  mkdir "$work/$name/pam"
  cp "$source"/packaging/pam/*.{debian,fedora} "$work/$name/pam"
  tar -C "$work" --owner=0 --group=0 -czf "$output/$name.tar.gz" "$name"
  "$source/packaging/linux/build.sh" "$work/$name" "$output/$name.deb"
}

for target in win95 winxp win7-x64 win10-arm64; do windows "$target"; done
linux x86_64
ls -l "$output"
