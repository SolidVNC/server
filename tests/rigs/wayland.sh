#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Start a Wayland desktop that has no monitor, and do a command in it.
#
# Usage: wayland.sh DESKTOP COMMAND [ARGUMENT...]
#   DESKTOP  gnome, kde or sway
#
# RIG_SECOND_MONITOR gives the size of a second monitor, for example 640x480 (GNOME only).
# The logs go to the directory LOGS, or to /tmp/solidvnc-rig.
set -u
desktop=$1
shift

# The desktop needs its own D-Bus session.
if [ -z "${SOLIDVNC_RIG:-}" ]; then
  export SOLIDVNC_RIG=$desktop LOGS=${LOGS:-/tmp/solidvnc-rig}
  mkdir -p "$LOGS"
  # The desktop services write to the error output of D-Bus. Keep it out of the results.
  exec 3>&2
  exec dbus-run-session -- bash "$0" "$desktop" "$@" 2>"$LOGS/$desktop-services.log"
fi
exec 2>&3 3>&-

# Wait until a file exists, for a maximum of 20 seconds.
#   $1  The path.
wait_for() {
  for _ in $(seq 100); do [ -e "$1" ] && return; sleep 0.2; done
  echo "No $1. Refer to $LOGS." >&2
  exit 1
}

# Start a program in the background, with a log.
#   $1  The name of the log.
#   $@  The command.
start() {
  local name=$1
  shift
  "$@" >"$LOGS/$desktop-$name.log" 2>&1 &
  processes+=($!)
}

processes=()
runtime=$(mktemp -d)
trap 'kill "${processes[@]}" 2>/dev/null; sleep 0.5; fusermount3 -uq "$runtime/doc"; rm -rf "$runtime"' EXIT
export XDG_RUNTIME_DIR=$runtime XDG_SESSION_TYPE=wayland LIBGL_ALWAYS_SOFTWARE=1
unset DISPLAY

start pipewire pipewire
wait_for "$runtime/pipewire-0"
start wireplumber wireplumber

case $desktop in
  gnome)
    export XDG_CURRENT_DESKTOP=GNOME display=wayland-9 GSETTINGS_BACKEND=${GSETTINGS_BACKEND:-memory}
    start desktop gnome-shell --headless --wayland --no-x11 --virtual-monitor 1280x720 \
      ${RIG_SECOND_MONITOR:+--virtual-monitor "$RIG_SECOND_MONITOR"} --wayland-display $display
    ;;
  kde)
    export XDG_CURRENT_DESKTOP=KDE KDE_FULL_SESSION=true KDE_SESSION_VERSION=${KDE_VERSION:-5} display=wayland-9
    # The option for the permission lets the rig press the button of the prompt.
    KWIN_WAYLAND_NO_PERMISSION_CHECKS=${RIG_FULL_ACCESS:-0} \
      QT_QPA_PLATFORMTHEME=generic start desktop kwin_wayland --virtual --width 1280 --height 720 --socket $display --no-lockscreen
    ;;
  sway)
    export XDG_CURRENT_DESKTOP=sway display=wayland-1
    printf 'output HEADLESS-1 resolution 1280x720\nfocus_on_window_activation focus\nexec swaynag -m SolidVNC\n' >"$runtime/sway.conf"
    WLR_BACKENDS=headless WLR_LIBINPUT_NO_DEVICES=1 WLR_RENDERER=pixman \
      start desktop sway --config "$runtime/sway.conf"
    ;;
esac
wait_for "$runtime/$display"
export WAYLAND_DISPLAY=$display
dbus-update-activation-environment WAYLAND_DISPLAY XDG_CURRENT_DESKTOP XDG_RUNTIME_DIR \
  XDG_SESSION_TYPE KDE_FULL_SESSION KDE_SESSION_VERSION GSETTINGS_BACKEND LIBGL_ALWAYS_SOFTWARE 2>/dev/null
sleep 2
# KDE starts the portal before programs can open a window. Start it again.
portal=$(gdbus call --session --dest org.freedesktop.DBus --object-path /org/freedesktop/DBus \
  --method org.freedesktop.DBus.GetConnectionUnixProcessID org.freedesktop.portal.Desktop 2>/dev/null |
  sed 's/.* \([0-9]*\),.*/\1/')
[ -z "$portal" ] || kill "$portal"
if [ "$desktop" = gnome ]; then
  # GNOME starts with the overview, which keeps the keyboard and the pointer.
  gdbus call --session --dest org.gnome.Shell --object-path /org/gnome/Shell \
    --method org.freedesktop.DBus.Properties.Set org.gnome.Shell OverviewActive '<false>' >/dev/null
  sleep 1
fi
"$@"
