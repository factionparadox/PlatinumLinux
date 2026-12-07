# Stage 2: ready-built programs from NuTyX.

stage_packages() {
	mount_chroot "$ROOTFS"
	# NuTyX's stable 'os' collection, not os-testing
	sed -i 's/^RELEASE_TYPE=.*/RELEASE_TYPE=/' "$ROOTFS/etc/os-release"

	# keep systemd's PID-1 programs off the disk from now on ...
	local line
	while IFS= read -r line; do
		case $line in ''|'#'*) continue ;; esac
		grep -qxF -- "$line" "$ROOTFS/var/lib/pkg/pkgadd.conf" 2>/dev/null ||
			printf '%s\n' "$line" >> "$ROOTFS/var/lib/pkg/pkgadd.conf"
	done < "$REPO/system/etc/platinum/pkgadd.rules"
	# ... and take back the ones the base already put there
	in_chroot '
		for t in init halt poweroff reboot shutdown telinit runlevel; do
			if [ -L /usr/bin/$t ] && readlink /usr/bin/$t | grep -q "^systemctl$\|systemd"; then rm -f /usr/bin/$t; fi
		done
		true
	'
	in_chroot "cards sync"
	fresh_index

	local all
	all=$(words "$PKGS_SYSTEM $PKGS_FIRMWARE $PKGS_DESKTOP")
	info "installing $(echo "$all" | wc -w) programs and what they need"
	# NuTyX's server sometimes lists a new version a little before the file
	# itself is up (or the other way round): sync again and retry once
	in_chroot "cards install $all" || {
		warn "a download failed; fetching NuTyX's package list again and retrying"
		sleep 30
		in_chroot "cards sync"
		fresh_index
		in_chroot "cards install $all"
	}
	install_halves lib
	umount_chroot "$ROOTFS"
}
