# Stage 1: the NuTyX base, laid down by NuTyX's own install-nutyx.

stage_bootstrap() {
	need git curl bsdtar chroot mount
	if [ -x "$ROOTFS/usr/bin/cards" ] && [ -d "$ROOTFS/usr/lib/modules" ]; then
		info "the NuTyX base is already in $ROOTFS"
		return 0
	fi
	local tools="$WORK/tools"
	mkdir -p "$tools" "$ROOTFS"
	[ -d "$tools/nutyx/.git" ] || git clone -q "$NUTYX_GIT" "$tools/nutyx"
	git -C "$tools/nutyx" fetch -q origin "$NUTYX_COMMIT" 2>/dev/null || true
	git -C "$tools/nutyx" checkout -q "$NUTYX_COMMIT"
	sed -e "s/#VERSION#/$PLATINUM_VERSION/" "$tools/nutyx/scripts/install-nutyx.in" > "$tools/install-nutyx"
	chmod 755 "$tools/install-nutyx"

	info "laying down the NuTyX base (core and its kernel) from $NUTYX_URL"
	# VERSION=stable picks the 'os' collection; the shell must exist inside
	env LFS="$ROOTFS" URL="$NUTYX_URL" VERSION=stable KERNEL=kernel QUIET=yes \
		SHELL=/usr/bin/bash "$tools/install-nutyx"
	[ -x "$ROOTFS/usr/bin/cards" ] || die "install-nutyx didn't leave cards in the image"
	umount_chroot "$ROOTFS"
}
