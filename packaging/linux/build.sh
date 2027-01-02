#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Make the package for Debian and Ubuntu. The libraries that the programs use
# must be installed, because their packages become the dependencies.
#
# Usage: build.sh FILES OUTPUT.deb
#   FILES  The directory with the programs and the license texts.
#
# Environment:
#   BUILD_NUMBER  The last part of the version. A package with a higher number
#                 is newer.
set -euo pipefail
source=$(cd "$(dirname "$0")/../.." && pwd)
files=$(cd "$1" && pwd) output=$(realpath "$2")
version=$(sed -n 's/^project(.* VERSION \([0-9]*\.[0-9]*\).*/\1/p' "$source/CMakeLists.txt").${BUILD_NUMBER:-0}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
umask 022

# Put files in the package.
# $1  The mode of the files.
# $2  The directory in the package.
# $@  The files.
add() {
  local mode=$1 directory=$work/root$2
  shift 2
  mkdir -p "$directory"
  install -m "$mode" "$@" "$directory"
}

linux=$source/packaging/linux
add 755 /usr/lib/solidvnc-server "$files/solidvnc-server" "$files/solidvnc-server-window"
mkdir -p "$work/root/usr/bin"
ln -s ../lib/solidvnc-server/solidvnc-server{,-window} "$work/root/usr/bin"
add 644 /usr/share/applications "$linux/solidvnc-server.desktop"
add 644 /usr/share/icons/hicolor/scalable/apps "$linux/solidvnc-server.svg"
add 644 /usr/share/icons/hicolor/48x48/apps "$linux/solidvnc-server.png"
add 644 /usr/share/doc/solidvnc-server "$files/third-party.txt"
install -m 644 "$source/COPYRIGHT.md" "$work/root/usr/share/doc/solidvnc-server/copyright"
for service in solidvnc solidvnc-desktop; do
  install -D -m 644 "$source/packaging/pam/$service.debian" "$work/root/etc/pam.d/$service"
done

# The tool needs a source package to find the dependencies.
mkdir "$work/debian"
printf 'Source: solidvnc-server\n\nPackage: solidvnc-server\nArchitecture: any\n' >"$work/debian/control"
depends=$(cd "$work" && dpkg-shlibdeps -O root/usr/lib/solidvnc-server/*)

mkdir "$work/root/DEBIAN"
install -m 755 "$linux/postinst" "$linux/prerm" "$work/root/DEBIAN"
printf '/etc/pam.d/%s\n' solidvnc solidvnc-desktop >"$work/root/DEBIAN/conffiles"
cat >"$work/root/DEBIAN/control" <<END
Package: solidvnc-server
Version: $version
Architecture: $(dpkg --print-architecture)
Maintainer: SolidVNC <https://solidvnc.github.io>
Installed-Size: $(du -sk "$work/root/usr" | cut -f1)
Depends: ${depends#shlibs:Depends=}, libpam-modules
Recommends: gstreamer1.0-plugins-bad
Suggests: xvfb, cups
Section: net
Priority: optional
Homepage: https://solidvnc.github.io
Description: Share the desktop of this computer
 SolidVNC Server lets other persons see and control this computer from a
 different place. They sign in with an account of this computer, and the
 connection is encrypted.
END
dpkg-deb --root-owner-group --build "$work/root" "$output"
