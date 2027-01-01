#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Examine the newest GNOME and KDE in a container with Ubuntu 26.04 or later.
# The container has no systemd, thus this script starts the necessary services.
#
# Usage: container.sh BUILD
#   BUILD  The build directory. The script makes it.
#
# KDE needs a graphics device, for example from the kernel module vgem.
set -eu
build=$1
source=$(realpath "$(dirname "$0")/../..")
export DEBIAN_FRONTEND=noninteractive LC_ALL=C.UTF-8 HOME=/root

apt-get update -qq
apt-get install -y -qq --no-install-recommends ca-certificates git g++ cmake ninja-build pkg-config dbus dbus-daemon \
  xxd zenity fuse3 fonts-dejavu-core libcap2-bin python3-dbusmock python3-gi wl-clipboard pipewire wireplumber \
  gnome-shell xdg-desktop-portal xdg-desktop-portal-gnome xdg-desktop-portal-gtk \
  kwin-wayland kwin-common xdg-desktop-portal-kde qt6-wayland breeze-icon-theme plasma-wayland-protocols \
  libpipewire-0.3-dev libglib2.0-dev libglib2.0-bin libwayland-dev wayland-protocols \
  libxkbcommon-dev libxtst-dev libxdamage-dev libxrandr-dev libxi-dev libxext-dev libpam0g-dev libsystemd-dev >/dev/null 2>&1
# A container cannot give this capability to a program.
setcap -r /usr/bin/kwin_wayland || true

cmake -S "$source" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DSOLIDVNC_RIGS=ON -DSOLIDVNC_TESTS=ON >/dev/null
cmake --build "$build" --target sharetrial press solidvnc-server vncprobe sendkeys >"$build/log" || { tail -n 60 "$build/log"; exit 1; }

export SOLIDVNC_TEST_USER=svtest SOLIDVNC_TEST_PASSWORD=Tr1al-pass-95
useradd -M "$SOLIDVNC_TEST_USER"
echo "$SOLIDVNC_TEST_USER:$SOLIDVNC_TEST_PASSWORD" | chpasswd
cp "$source/packaging/pam/solidvnc.debian" /etc/pam.d/solidvnc

# Connect to the server. A person answers the prompt at its start, and nobody answers when the client connects.
#   $1  The desktop.
#   $@  The keys that answer the prompt, as X11 key symbols.
connect() {
  local desktop=$1
  shift
  echo "== The server on $desktop"
  XDG_DATA_HOME=$(mktemp -d) RIG_FULL_ACCESS=1 timeout 120 "$source/tests/rigs/wayland.sh" "$desktop" bash -c "
    # A desktop without windows can have only one color. A window that opens later takes the keys from the prompt.
    zenity --info --text SolidVNC &
    sleep 3
    '$build/press' 5 - $* &
    cd '$(dirname "$build")' && '$source/tests/rigs/connect.sh' '$(basename "$build")' ||
      { echo Windows: \$(pgrep -c zenity); exit 1; }"
}

# Copy text between a client and the desktop. The parameters are the same as for connect.
clipboard() {
  local desktop=$1
  shift
  echo "== The clipboard on $desktop"
  XDG_DATA_HOME=$(mktemp -d) RIG_FULL_ACCESS=1 timeout 120 "$source/tests/rigs/wayland.sh" "$desktop" \
    "$source/tests/rigs/clipboard.sh" "$build" "$@"
}

# GNOME does not start without the login service of systemd.
mkdir -p /run/dbus /run/systemd/seats /run/systemd/sessions /run/systemd/users /run/systemd/machines
dbus-daemon --system --fork
python3 -m dbusmock --system --template logind >/dev/null 2>&1 &
sleep 1

# Set the remote input to on, go across the clipboard, the monitor and Cancel, then press Share.
one_monitor='0xff09 0x20 0xff09 0xff09 0xff09 0xff09 0xff0d'
gnome-shell --version
"$source/tests/rigs/portal.sh" gnome "$build" $one_monitor
echo '== Two monitors'
XDG_DATA_HOME=$(mktemp -d) RIG_FULL_ACCESS=1 RIG_SECOND_MONITOR=640x480 timeout 60 "$source/tests/rigs/wayland.sh" gnome bash -c "
  '$build/press' 5 - 0xff09 0x20 0xff09 0xff09 0x20 0xff09 0x20 0xff09 0xff09 0xff0d &
  timeout 25 '$build/sharetrial' --only portal" | grep -v '^#'
connect gnome $one_monitor
clipboard gnome $one_monitor
kwin_wayland --version 2>/dev/null
KDE_VERSION=6 "$source/tests/rigs/portal.sh" kde "$build" 0xff0d
KDE_VERSION=6 clipboard kde 0xff0d
KDE_VERSION=6 connect kde 0xff0d
