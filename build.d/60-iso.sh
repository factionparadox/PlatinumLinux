# Stage 9: the ISO. UEFI only (the Framework 13 Pro has no other kind of
# firmware). The EFI partition on it holds Startup, Platinum's own boot
# loader, with the kernel and initrd beside it: Startup only reads the disk
# it was started from. Every tool used here comes from the image itself.

stage_iso() {
	[ -f "$ISO_STAGE/boot/platinum.sfs" ] || die "run the live stage first"
	[ -f "$ROOTFS/usr/lib/platinum/startup.efi" ] || die "Startup isn't in the image (the startup port)"
	local s="$ISO_STAGE"
	rm -rf "$s/boot/grub" "$s/EFI"
	mkdir -p "$s/EFI/BOOT" "$s/EFI/platinum"
	cp "$ROOTFS/usr/lib/platinum/startup.efi" "$s/EFI/BOOT/BOOTX64.EFI"
	cp "$s/boot/vmlinuz-platinum" "$s/EFI/platinum/vmlinuz.efi"
	cp "$s/boot/initrd-platinum" "$s/EFI/platinum/initrd.img"
	local live='initrd=\EFI\platinum\initrd.img init=/usr/bin/platinum-init'
	cat > "$s/EFI/platinum/startup.conf" <<-EOF
	# Platinum Linux $PLATINUM_VERSION, live USB
	timeout 5
	default 1
	entry Platinum Linux $PLATINUM_VERSION | \\EFI\\platinum\\vmlinuz.efi | $live quiet loglevel=3
	entry Platinum without graphics drivers (if the screen stays black) | \\EFI\\platinum\\vmlinuz.efi | $live nomodeset quiet loglevel=3
	entry Platinum fault locator (check everything, then start) | \\EFI\\platinum\\vmlinuz.efi | $live platinum.fault loglevel=3
	entry Platinum with a rescue shell | \\EFI\\platinum\\vmlinuz.efi | $live platinum.rescue console=tty0 console=ttyS0,115200
	firmware Firmware settings
	EOF

	mount_chroot "$ROOTFS"
	mkdir -p "$ROOTFS/tmp/iso"
	mount --bind "$s" "$ROOTFS/tmp/iso"
	local name="Platinum-$PLATINUM_VERSION-$(date +%Y%m%d).iso"
	in_chroot "
		set -e
		cd /tmp/iso
		# the EFI partition a USB stick boots from: Startup, its list, the
		# kernel and the initrd, with 8 MB to spare
		kb=\$(du -sk EFI | cut -f1)
		rm -f /tmp/efiboot.img
		mkfs.vfat -C -n PLATINUMEFI /tmp/efiboot.img \$((kb + 8192)) >/dev/null
		mcopy -s -i /tmp/efiboot.img EFI ::/
		xorriso -as mkisofs -iso-level 3 -full-iso9660-filenames -R -J \
			-volid '$ISO_LABEL' -appid 'Platinum Linux $PLATINUM_VERSION' \
			-publisher 'Platinum Linux' -preparer 'build' \
			-partition_offset 16 \
			-append_partition 2 C12A7328-F81F-11D2-BA4B-00A0C93EC93B /tmp/efiboot.img \
			-appended_part_as_gpt \
			-e --interval:appended_partition_2:all:: -no-emul-boot \
			-o /tmp/$name /tmp/iso
	"
	umount "$ROOTFS/tmp/iso"
	umount_chroot "$ROOTFS"
	mv "$ROOTFS/tmp/$name" "$OUT/$name"
	(cd "$OUT" && sha256sum "$name" > "$name.sha256")
	msg "ISO: $OUT/$name ($(du -h "$OUT/$name" | cut -f1))"
}
