#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Make the disk image with the installer, on macOS. The programs in it are for
# Apple and Intel processors. The Python package dmgbuild makes the window of
# the image, with its picture.
#
# Usage: build.sh PROGRAMS OUTPUT.dmg
#   PROGRAMS    The directory with these artifacts of CI: program-macos-15 and
#               program-macos-15-intel with the server, and
#               sharetrial-macos11-arm64 and sharetrial-macos11-x86_64 with the
#               window and the license notices.
#   OUTPUT.dmg  The path for the disk image.
#
# Environment:
#   SIGN_IDENTITY            The Developer ID Application certificate. Without
#                            it, the programs have only the signature that each
#                            program needs on an Apple processor.
#   SIGN_INSTALLER_IDENTITY  The Developer ID Installer certificate.
#   NOTARY_PROFILE           The notarytool profile. With it, Apple examines
#                            the image.
set -euo pipefail
source=$(cd "$(dirname "$0")/../.." && pwd)
programs=$1 output=$2
version=$(sed -n 's/^project(.* VERSION \([0-9.]*\).*/\1/p' "$source/CMakeLists.txt")
identifier=io.github.solidvnc.server
window=$programs/sharetrial-macos11
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
umask 022

# Sign a file or a bundle.
# $1  The path.
# $@  More options for codesign.
sign() {
  local path=$1
  shift
  if [ -n "${SIGN_IDENTITY:-}" ]; then
    codesign --force --options runtime --timestamp --sign "$SIGN_IDENTITY" "$@" "$path"
  else
    codesign --force --sign - "$@" "$path"
  fi
}

# Join the programs for the two processors.
# $1  The program for Apple processors.
# $2  The program for Intel processors.
# $3  The directory for the result.
join() {
  lipo -create "$1" "$2" -output "$3/$(basename "$1")"
  chmod 755 "$3/$(basename "$1")"
}

# Put the version in a file.
# $1  The file in packaging/macos.
# $2  The result.
add_version() { sed "s/@VERSION@/$version/" "$source/packaging/macos/$1" >"$2"; }

# The server. Its directory belongs to root, because the service operates as root.
library=$work/root/Library/SolidVNC
mkdir -p "$library"
join "$programs/program-macos-15/solidvnc-server" "$programs/program-macos-15-intel/solidvnc-server" "$library"
sign "$library/solidvnc-server" --identifier com.solidvnc.server
cp "$source/LICENSE" "$source/COPYRIGHT.md" "$source/packaging/pam/solidvnc.macos" \
  "$window-arm64/notices/third-party.txt" "$library"

# The window.
application="$work/root/Applications/SolidVNC Server.app"
mkdir -p "$application/Contents/"{MacOS,Resources}
join "$window"-{arm64,x86_64}/solidvnc-server-window "$application/Contents/MacOS"
add_version Info.plist.in "$application/Contents/Info.plist"
cp "$source/packaging/macos/solidvnc.icns" "$application/Contents/Resources"
sign "$application"

# If a copy of the application is in a different directory, macOS must not put the new one there.
pkgbuild --analyze --root "$work/root" "$work/components.plist"
plutil -replace 0.BundleIsRelocatable -bool NO "$work/components.plist"
pkgbuild --root "$work/root" --component-plist "$work/components.plist" --scripts "$source/packaging/macos/scripts" \
  --identifier "$identifier" --version "$version" --ownership recommended "$work/server.pkg"
add_version distribution.xml.in "$work/distribution.xml"
options=()
if [ -n "${SIGN_INSTALLER_IDENTITY:-}" ]; then options=(--sign "$SIGN_INSTALLER_IDENTITY" --timestamp); fi
package="$work/Install SolidVNC Server.pkg"
productbuild --distribution "$work/distribution.xml" --package-path "$work" \
  --resources "$source/packaging/macos/resources" ${options[@]+"${options[@]}"} "$package"

mkdir -p "$(dirname "$output")"
python3 -m dmgbuild -s "$source/packaging/macos/disk_image.py" \
  -D "package=$package" -D "source=$source/packaging/macos" 'SolidVNC Server' "$output"
if [ -n "${SIGN_IDENTITY:-}" ]; then sign "$output"; fi
if [ -n "${NOTARY_PROFILE:-}" ]; then
  xcrun notarytool submit "$output" --keychain-profile "$NOTARY_PROFILE" --wait
  xcrun stapler staple "$output"
fi
ls -l "$output"
