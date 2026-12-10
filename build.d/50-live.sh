# Stage 8: the live system. The image squashed, the kernel, and a small
# start-up image (initramfs/init with a static busybox) that finds the USB
# stick and starts the squashed system with a layer in memory on top.

stage_live() {
	[ -f "$ROOTFS/boot/vmlinuz-platinum" ] || die "no kernel in the image (run the platinum stage)"
	[ -x "$ROOTFS/usr/lib/platinum/busybox" ] || die "no busybox in the image (run the desktop stage)"
	mkdir -p "$ISO_STAGE/boot"
	cp "$ROOTFS/boot/vmlinuz-platinum" "$ISO_STAGE/boot/vmlinuz-platinum"

	info "the start-up image"
	mount_chroot "$ROOTFS"
	rm -rf "$ROOTFS/tmp/initramfs"
	mkdir -p "$ROOTFS"/tmp/initramfs/{bin,dev,proc,sys,run,newroot}
	install -m755 "$REPO/initramfs/init" "$ROOTFS/tmp/initramfs/init"
	# the fault locator, for when the stick can't be found or opened
	install -m755 "$REPO/system/usr/bin/fault" "$ROOTFS/tmp/initramfs/bin/fault"
	in_chroot "
		set -e
		cd /tmp/initramfs
		cp /usr/lib/platinum/busybox bin/busybox
		bin/busybox --install -s /tmp/initramfs/bin
		# busybox makes absolute links; inside the start-up image they're relative
		for l in bin/*; do [ -L \"\$l\" ] && ln -sf busybox \"\$l\"; done
		find . | cpio -o -H newc --quiet | zstd -q -19 -T0 > /tmp/initrd-platinum
	"
	umount_chroot "$ROOTFS"
	mv "$ROOTFS/tmp/initrd-platinum" "$ISO_STAGE/boot/initrd-platinum"
	rm -rf "$ROOTFS/tmp/initramfs"

	info "squashing the image (zstd)"
	rm -f "$ISO_STAGE/boot/platinum.sfs"
	mount_chroot "$ROOTFS"
	mkdir -p "$ROOTFS/tmp/live-out"
	cat > "$ROOTFS/tmp/live-leave" <<-'EOL'
	var/tmp/*
	tmp/*
	var/cache/platinum/sources/*
	var/log/*
	root/.cache
	EOL
	in_chroot "
		set -e
		cd /
		dirs=''
		for d in boot opt bin etc lib lib64 root sbin usr var home srv mnt media; do [ -e /\$d ] && dirs=\"\$dirs \$d\"; done
		mksquashfs \$dirs /tmp/live-out/platinum.sfs -comp zstd -Xcompression-level 19 \\
			-noappend -no-progress -wildcards -ef /tmp/live-leave \\
			-p 'dev d 755 0 0' -p 'proc d 555 0 0' -p 'sys d 555 0 0' \\
			-p 'run d 755 0 0' -p 'tmp d 1777 0 0'
	"
	umount_chroot "$ROOTFS"
	rm -f "$ROOTFS/tmp/live-leave"
	mv "$ROOTFS/tmp/live-out/platinum.sfs" "$ISO_STAGE/boot/platinum.sfs"
	info "live image: $(du -h "$ISO_STAGE/boot/platinum.sfs" | cut -f1)"
}
