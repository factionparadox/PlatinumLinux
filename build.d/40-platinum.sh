# Stage 4: make the image Platinum. Settings, the live USB's user, the
# installer at the door. The same image boots live and is what the
# installer copies to disk; it takes the live parts back out as it goes.

stage_platinum() {
	mount_chroot "$ROOTFS"
	[ -d "$ROOTFS/var/lib/pkg/DB/platinum-base" ] || die "run the ports stage first"

	info "settings"
	cat > "$ROOTFS/etc/platinum.conf" <<-EOF
	# Platinum Linux settings (the installer writes your own)
	PLATINUM_USER="$LIVE_USER"
	PLATINUM_HOSTNAME="platinum"
	PLATINUM_KEYMAP="$PLATINUM_KEYMAP"
	PLATINUM_XKB_LAYOUT="$PLATINUM_XKB_LAYOUT"
	PLATINUM_LOCK_AT_START="no"
	PLATINUM_LIVE="yes"
	EOF
	echo platinum > "$ROOTFS/etc/hostname"
	in_chroot "
		set -e
		ln -sf /usr/share/zoneinfo/$PLATINUM_TIMEZONE /etc/localtime
		echo 'LANG=$PLATINUM_LOCALE' > /etc/locale.conf
		localedef -i ${PLATINUM_LOCALE%.*} -f UTF-8 $PLATINUM_LOCALE 2>/dev/null || true
		echo 'KEYMAP=$PLATINUM_KEYMAP' > /etc/vconsole.conf
		: > /etc/fstab
		# passwords in /etc/shadow, readable by root only
		[ -f /etc/shadow ] || pwconv
		# the live user: no password, doas without one (the installer
		# removes both)
		id $LIVE_USER >/dev/null 2>&1 || useradd -m -s /bin/bash -G wheel,video,audio,input $LIVE_USER
		passwd -d $LIVE_USER >/dev/null
		passwd -l root >/dev/null
		grep -q '^# live USB only' /etc/doas.conf ||
			printf '# live USB only (the installer removes this line and the next)\npermit nopass :wheel\n' >> /etc/doas.conf
		chmod 400 /etc/doas.conf
	"

	# Whatever comes before the session, the live USB says so: no
	# password at start, and the installer opens beside the Home card
	umount_chroot "$ROOTFS"
}
