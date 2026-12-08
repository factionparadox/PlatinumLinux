# Stage 7: make the image Platinum. Settings, the live USB's user, the
# installer at the door, and Platinum's recipes for 'platinum update'. The
# same image boots live and is what the installer copies to disk; it takes
# the live parts back out as it goes.

stage_configure() {
	mount_chroot "$ROOTFS"
	in_chroot "pkginfo -i | grep -q '^platinum-base '" || die "run the platinum stage first"

	# LFS's last step: the temporary cross-compiler from building the
	# toolchain (1.2 GB, owned by no package)
	info "clearing out the temporary toolchain"
	in_chroot "find /usr -depth -name 'x86_64-lfs-linux-gnu*' -exec rm -rf {} +; rm -rf /tools"

	info "settings"
	cat > "$ROOTFS/etc/platinum.conf" <<-EOF2
	# Platinum Linux settings (the installer writes your own)
	PLATINUM_USER="$LIVE_USER"
	PLATINUM_HOSTNAME="platinum"
	PLATINUM_KEYMAP="$PLATINUM_KEYMAP"
	PLATINUM_XKB_LAYOUT="$PLATINUM_XKB_LAYOUT"
	PLATINUM_LOCK_AT_START="no"
	PLATINUM_LIVE="yes"
	EOF2
	echo platinum > "$ROOTFS/etc/hostname"
	write_pkgmk_conf
	in_chroot "
		set -e
		ln -sf /usr/share/zoneinfo/$PLATINUM_TIMEZONE /etc/localtime
		echo 'LANG=$PLATINUM_LOCALE' > /etc/locale.conf
		echo 'KEYMAP=$PLATINUM_KEYMAP' > /etc/vconsole.conf
		[ -f /etc/fstab ] || : > /etc/fstab
		[ -f /etc/shadow ] || pwconv
		[ -f /etc/gshadow ] || grpconv
		mkdir -p /etc/skel
		# the live user: no password, doas without one (the installer
		# removes both)
		id $LIVE_USER >/dev/null 2>&1 || useradd -m -s /bin/bash -G wheel,video,audio,input,render $LIVE_USER
		passwd -d $LIVE_USER >/dev/null
		passwd -l root >/dev/null
		grep -q '^# live USB only' /etc/doas.conf ||
			printf '# live USB only (the installer removes this line and the next)\npermit nopass :wheel\n' >> /etc/doas.conf
		chmod 400 /etc/doas.conf
		ldconfig
		fc-cache -s >/dev/null 2>&1 || true
		# the manual's index, for man -k and apropos
		mandb -q >/dev/null 2>&1 || true
	"

	# Platinum's recipes, for 'platinum update' on the installed system
	info "Platinum's recipes (for platinum update)"
	rm -rf "$ROOTFS/usr/src/platinum"
	mkdir -p "$ROOTFS/usr/src"
	if [ -d "$REPO/.git" ]; then
		git clone -q "$REPO" "$ROOTFS/usr/src/platinum"
		git -C "$ROOTFS/usr/src/platinum" remote set-url origin https://github.com/factionparadox/PlatinumLinux
	else
		cp -a "$REPO" "$ROOTFS/usr/src/platinum"
		rm -rf "$ROOTFS/usr/src/platinum/work" "$ROOTFS/usr/src/platinum/out"
	fi
	# what each port was built with, so platinum update knows what changed
	mkdir -p "$ROOTFS/var/lib/platinum/stamps"
	local d
	for d in "$WORK"/packages/*/; do
		[ -f "$d.stamp" ] && cp "$d.stamp" "$ROOTFS/var/lib/platinum/stamps/$(basename "$d")"
	done
	umount_chroot "$ROOTFS"
}
