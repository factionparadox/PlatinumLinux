#!/usr/bin/env bash
#
# live-init.sh IN OUT: Platinum's live-USB /init, made from NuTyX's.
#
# NuTyX's initramfs init (LGPL-2.1-or-later, by Gerard Beekmans and
# Thierry Nuttens) already finds the USB stick, mounts the squashfs and
# lays a RAM layer over it. Platinum changes only what it must:
#   - PID 1 is platinum-init, not systemd
#   - the stick is labelled PLATINUM and the image is boot/platinum.sfs
#   - it goes straight to the system, without NuTyX's text installer
# Each change is checked, so a change upstream stops the build loudly
# rather than making a USB stick that can't start.

set -euo pipefail
in=$1 out=$2
cp "$in" "$out"

change() {   # change 'sed expression' 'what must now be there'
	sed -i "$1" "$out"
	grep -qF -- "$2" "$out" || { echo "live-init: couldn't change: $2" >&2; exit 1; }
}

change 's|^init=/usr/lib/systemd/systemd$|init=/usr/bin/platinum-init|' 'init=/usr/bin/platinum-init'
change 's|^ISOLABEL="nutyxcd"$|ISOLABEL="PLATINUM"|' 'ISOLABEL="PLATINUM"'
change 's|NuTyX\.squashfs|platinum.sfs|g' '$SQFS/platinum.sfs'
change 's|^\tSETUP_INIT_FILE=$(which setup-nutyx)$|\t[ "$live" == "yes" ] \&\& do_start_live\n\tSETUP_INIT_FILE=$(which setup-nutyx)|' \
	'[ "$live" == "yes" ] && do_start_live'
change 's|^live=$|live="yes"|; s|^device=$|device=\nlive="yes"|' 'live="yes"'
chmod 755 "$out"
