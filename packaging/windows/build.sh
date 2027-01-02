#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Make the installer for one version of Windows. This needs the packages wixl,
# msitools and gir1.2-libmsi-1.0 of Ubuntu. Refer to docs/mass-installation.md.
#
# Usage: build.sh TARGET FILES OUTPUT.msi
#   TARGET  The target of clang-retro: winxp, win7-x64 or win10-arm64.
#   FILES   The directory with the programs and the license texts.
#
# Environment:
#   BUILD_NUMBER  The last part of the version, from 0 to 65535. Windows puts
#                 a newer build in the place of an older one.
set -euo pipefail
source=$(cd "$(dirname "$0")/../.." && pwd)
target=$1 files=$(cd "$2" && pwd) output=$3
version=$(sed -n 's/^project(.* VERSION \([0-9]*\.[0-9]*\).*/\1/p' "$source/CMakeLists.txt").${BUILD_NUMBER:-0}

case $target in
  winxp) processor=x86 directory=ProgramFilesFolder ;;
  # wixl does not know ARM. The two 64-bit installers have only a different name for the processor.
  win7-x64 | win10-arm64) processor=x64 directory=ProgramFiles64Folder ;;
  *) echo "There is no installer for $target." >&2; exit 2 ;;
esac
logon=no
if [ -f "$files/solidvnc-logon.dll" ]; then logon=yes; fi

# Windows uses the upgrade code to find the older versions. Never change it.
wixl --arch $processor --output "$output" -D "Version=$version" -D UpgradeCode=6B0A5E43-6C2B-4B5A-9B0E-2E1F4C7D9A31 \
  -D "ProgramFiles=$directory" -D "Source=$source" -D "Files=$files" -D "Logon=$logon" \
  "$source/packaging/windows/installer.wxs"
# The user can give these properties, also if Windows starts the installation with more rights.
msibuild "$output" -q "UPDATE Property SET Value = 'INSTALLDIR;SERVICE;WIX_DOWNGRADE_DETECTED;WIX_SAME_VERSION_UPGRADE_DETECTED;WIX_UPGRADE_DETECTED' WHERE Property = 'SecureCustomProperties'"
if [ "$target" = win10-arm64 ]; then "$source/packaging/windows/set_arm64.py" "$output"; fi
