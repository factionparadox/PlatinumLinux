#!/bin/sh
# Platinum Linux desktop session.
. /etc/platinum.conf
XDG_RUNTIME_DIR="/tmp/runtime-$(id -u)"
export XDG_RUNTIME_DIR
mkdir -m 700 "$XDG_RUNTIME_DIR" 2>/dev/null
mkdir -p "$HOME/.cache"

# join the App Nap cgroup, so platinum-wm can throttle hidden cards
doas -n /usr/bin/platinum-adopt $$ 2>/dev/null

xrdb -merge "$HOME/.Xresources"
setxkbmap "$PLATINUM_XKB_LAYOUT"
xset s 300 300 dpms 600 900 1200
xss-lock -- platinum-lock &

eval "$(dbus-launch --sh-syntax --exit-with-session)"
# sound: PipeWire, its session manager and the PulseAudio bridge Firefox uses
if command -v pipewire >/dev/null; then
	pipewire &
	(sleep 1; wireplumber & command -v pipewire-pulse >/dev/null && pipewire-pulse &) &
fi
platinum-index &

st -c platinum-home -t Home -e platinum-home &
exec platinum-wm
