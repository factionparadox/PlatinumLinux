# Last fixes and checks on a system image tree before it's sealed. Used by
# stages/image.sh and tools/fix-root. Sourced; needs say/warn/die.
# shellcheck shell=bash

# finish_root <tree> [normal]   (normal: a writable install, no sealed image)
finish_root() {
	local r="$1" kind="${2:-image}" d s lvl user missing=""

	# merged /usr, as on every 23.0 Gentoo: /bin, /sbin and /usr/sbin are
	# links to /usr/bin. baselayout only makes the links for stage tarballs,
	# so an image assembled from packages got real folders the login PATH
	# (/usr/bin only) never searches: grep, mount and the rest "not found".
	local d e
	for d in bin sbin usr/sbin; do
		[ -d "$r/$d" ] && [ ! -L "$r/$d" ] || continue
		for e in "$r/$d"/* "$r/$d"/.[!.]*; do
			[ -e "$e" ] || [ -L "$e" ] || continue
			if [ -e "$r/usr/bin/${e##*/}" ] || [ -L "$r/usr/bin/${e##*/}" ]; then
				cmp -s "$e" "$r/usr/bin/${e##*/}" || die "/$d/${e##*/} and /usr/bin/${e##*/} differ"
				rm -f "$e"
			else
				mv "$e" "$r/usr/bin/"
			fi
		done
		rmdir "$r/$d"
	done
	[ -e "$r/bin" ] || ln -s usr/bin "$r/bin"
	[ -e "$r/sbin" ] || ln -s usr/bin "$r/sbin"
	[ -e "$r/usr/sbin" ] || ln -s bin "$r/usr/sbin"

	# top-level folders: baselayout only makes them for stage tarballs
	mkdir -p "$r"/{proc,sys,dev,run,tmp,home,mnt,root,data,media/usb,var/tmp}
	chmod 1777 "$r/tmp" "$r/var/tmp"; chmod 700 "$r/root"

	user="$(sed -n 's/^PLATINUM_USER="\(.*\)"$/\1/p' "$r/etc/platinum.conf" 2>/dev/null)"
	[ -n "$user" ] || die "no PLATINUM_USER in /etc/platinum.conf"

	# sysvinit starts the consoles from inittab (conf.d/agetty.* is only for
	# openrc-init): log straight in on tty1, keep tty2 for emergencies
	[ -f "$r/etc/inittab" ] || die "no /etc/inittab in the image"
	sed -i -E \
		-e "s|^c1:.*|c1:12345:respawn:/sbin/agetty --autologin $user --noclear 38400 tty1 linux|" \
		-e 's|^(c[3-6]:)|#\1|' \
		-e 's|^(x:a:once:)|#\1|' "$r/etc/inittab"
	grep -q -- "--autologin $user" "$r/etc/inittab" || die "couldn't set up autologin in inittab"

	# OpenRC runlevels: make sure the basics are there whatever postinst did
	for lvl in "sysinit:cgroups devfs dmesg kmod-static-nodes sysfs systemd-tmpfiles-setup-dev udev udev-trigger" \
	           "boot:bootmisc fsck hostname hwclock keymaps localmount loopback modules mtab procfs root seedrng swap sysctl termencoding" \
	           "default:dbus wpa_supplicant dhcpcd acpid local" \
	           "shutdown:killprocs mount-ro"; do
		mkdir -p "$r/etc/runlevels/${lvl%%:*}"
		for s in ${lvl#*:}; do
			[ -e "$r/etc/init.d/$s" ] || continue
			ln -sfn "/etc/init.d/$s" "$r/etc/runlevels/${lvl%%:*}/$s"
		done
	done
	# only tty1 is used; drop any agetty services openrc might start too.
	# savecache writes to /lib, which is read-only here
	rm -f "$r"/etc/runlevels/*/agetty.tty[2-6] "$r/etc/runlevels/shutdown/savecache"
	# systemd-tmpfiles-setup tries to create /srv and friends on the
	# read-only root and fails every boot; bootmisc covers /var and /run
	rm -f "$r"/etc/runlevels/*/systemd-tmpfiles-setup

	# OpenRC's per-user services (pam_openrc) aren't used and fail at login
	sed -i '/pam_openrc\.so/d' "$r"/etc/pam.d/* 2>/dev/null || true

	# system files writable by group or others (copies made under a
	# group-writable umask): nothing under these should be
	local top
	for top in usr etc bin sbin lib lib64 opt; do
		[ -d "$r/$top" ] && find "$r/$top" -xdev ! -type l -perm /022 -exec chmod go-w {} +
	done
	# doas refuses a doas.conf anyone but root can write
	[ -f "$r/etc/doas.conf" ] && chown 0:0 "$r/etc/doas.conf" && chmod 0400 "$r/etc/doas.conf"

	# things the system can't start without
	local need="sbin/init sbin/openrc etc/init.d/devfs etc/init.d/udev usr/bin/startx
	            usr/bin/platinum-wm usr/bin/st usr/bin/tmux usr/bin/mc usr/bin/doas
	            usr/share/platinum/skel/.xinitrc usr/share/platinum/skel/.bash_profile"
	[ "$kind" = normal ] || need="$need sbin/platinum-init"
	for f in $need; do
		[ -e "$r/$f" ] || [ -L "$r/$f" ] || missing="$missing /$f"
	done
	[ -e "$r/usr/bin/Xorg" ] || [ -e "$r/usr/libexec/Xorg" ] || [ -e "$r/usr/bin/X" ] || missing="$missing Xorg"
	grep -q "^$user:" "$r/etc/passwd" || missing="$missing user:$user"
	grep -q "^$user:[^!*:]" "$r/etc/shadow" || missing="$missing password:$user"
	ls -d "$r"/lib/modules/* >/dev/null 2>&1 || missing="$missing kernel-modules"
	[ -z "$missing" ] || die "the image is missing:$missing"

	# everything Platinum's own scripts call; missing ones break a feature,
	# not the boot, so list them rather than stop
	local opt="" c
	for c in file wpa_cli wpctl maim xclip xss-lock dbus-launch xauth xrdb xset \
	         setxkbmap gentoo-pipewire-launcher platinummenu platinum-lock fastfetch \
	         firefox-bin mpv mcedit efibootmgr lsblk blkid fprintd-enroll acpid dhcpcd \
	         wpa_supplicant cryptsetup su stat find sed awk; do
		[ -e "$r/usr/bin/$c" ] || [ -e "$r/usr/sbin/$c" ] || [ -e "$r/bin/$c" ] || \
			[ -e "$r/sbin/$c" ] || [ -e "$r/usr/libexec/$c" ] || opt="$opt $c"
	done
	[ -z "$opt" ] && say "Every program Platinum's scripts use is installed" \
		|| warn "missing (these features won't work until installed):$opt"
	say "Image checked: init, services, autologin for $user, X, platinum-wm, st, tmux, mc"
}
