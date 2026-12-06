# Stage 5: the live system. The image squashed, and a live initramfs for
# each of the two kernels: Platinum's own (CachyOS with BORE) and NuTyX's,
# kept as a fallback in case Platinum's misses a driver.

stage_live() {
	mount_chroot "$ROOTFS"
	local pv nv
	# PLATINUM_TEST_KERNEL=nutyx (build.local) makes an ISO without
	# compiling Platinum's kernel, by using NuTyX's in its place: for
	# trying the rest out quickly
	if [ "${PLATINUM_TEST_KERNEL:-}" = nutyx ]; then
		cp "$ROOTFS/boot/kernel-stable" "$ROOTFS/boot/vmlinuz-platinum"
		pv=$(basename "$(ls -d "$ROOTFS"/usr/lib/modules/*-nutyx | head -1)")
	else
		pv=$(basename "$(ls -d "$ROOTFS"/usr/lib/modules/*-platinum 2>/dev/null | head -1)")
	fi
	nv=$(basename "$(ls -d "$ROOTFS"/usr/lib/modules/*-nutyx | head -1)")
	[ -f "$ROOTFS/boot/vmlinuz-platinum" ] && [ -n "$pv" ] || die "no Platinum kernel in the image (run the ports stage)"
	[ -f "$ROOTFS/boot/kernel-stable" ] && [ -n "$nv" ] || die "no NuTyX kernel in the image"
	info "kernels: $pv, and $nv as the fallback"

	# NuTyX's mkinitramfs, pointed at the live init
	local d=/usr/share/platinum/initramfs
	mkdir -p "$ROOTFS$d"
	"$REPO/initramfs/live-init.sh" "$ROOTFS/usr/share/nutyx/init.in" "$ROOTFS$d/init.in"
	sed "s|^SHAREDIR=/usr/share/nutyx\$|SHAREDIR=$d|" "$ROOTFS/usr/bin/mkinitramfs" > "$ROOTFS$d/mkinitramfs-live"
	grep -q "SHAREDIR=$d" "$ROOTFS$d/mkinitramfs-live" || die "couldn't point mkinitramfs at the live init"
	in_chroot "
		set -e
		for v in $pv $nv; do
			depmod \$v
			bash $d/mkinitramfs-live \$v >/dev/null
			mv /boot/initrd-\$v /tmp/initrd-live-\$v
		done
	"
	umount_chroot "$ROOTFS"

	mkdir -p "$ISO_STAGE/boot"
	cp "$ROOTFS/boot/vmlinuz-platinum" "$ISO_STAGE/boot/vmlinuz-platinum"
	cp "$ROOTFS/boot/kernel-stable" "$ISO_STAGE/boot/vmlinuz-nutyx"
	cp "$ROOTFS/tmp/initrd-live-$pv" "$ISO_STAGE/boot/initrd-platinum"
	cp "$ROOTFS/tmp/initrd-live-$nv" "$ISO_STAGE/boot/initrd-nutyx"
	rm -f "$ROOTFS"/tmp/initrd-live-*

	info "squashing the image (zstd)"
	rm -f "$ISO_STAGE/boot/platinum.sfs"
	# Left out: the packages cards downloaded (installed already), the
	# .devel halves and static libraries the ports were compiled against
	# ('cards install NAME.devel' brings one back), the ports' build trees
	local leave="$ROOTFS/tmp/live-leave" db="$ROOTFS/var/lib/pkg/DB"
	{
		printf '%s\n' 'var/tmp/*' 'var/lib/pkg/depot/*/*.cards-*' '... *.a' \
			'usr/share/gir-1.0' 'usr/share/backgrounds/nutyx'
		for d in "$db"/*.devel; do
			[ -d "$d" ] || continue
			echo "var/lib/pkg/DB/${d##*/}"
			{ grep -v '/$' "$d/files" || true; } | sed 's/[][*?\\]/\\&/g'
		done
	} > "$leave"
	mount_chroot "$ROOTFS"
	mkdir -p "$ROOTFS/tmp/live-out"
	in_chroot "
		set -e
		cd /
		dirs=''
		for d in boot opt bin etc lib lib64 root run sbin usr var home srv; do [ -e /\$d ] && dirs=\"\$dirs \$d\"; done
		mksquashfs \$dirs /tmp/live-out/platinum.sfs -comp zstd -Xcompression-level 15 \\
			-noappend -no-progress -wildcards -ef /tmp/live-leave
	"
	umount_chroot "$ROOTFS"
	rm -f "$leave"
	mv "$ROOTFS/tmp/live-out/platinum.sfs" "$ISO_STAGE/boot/platinum.sfs"
	info "live image: $(du -h "$ISO_STAGE/boot/platinum.sfs" | cut -f1)"
}
