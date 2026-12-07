# Stage 9: the ISO. UEFI only (the Framework 13 Pro has no other kind of
# firmware), with a GRUB menu in the Platinum look. Every tool used here
# comes from the image itself.

stage_iso() {
	[ -f "$ISO_STAGE/boot/platinum.sfs" ] || die "run the live stage first"
	local s="$ISO_STAGE" t="$ISO_STAGE/boot/grub/themes/platinum"
	mkdir -p "$t" "$s/EFI/BOOT"

	# The theme: Platinum grey, black type in the Chicago face, a bevelled
	# box like an OS 9 dialog. Drawn by GRUB itself, so no picture files.
	cat > "$t/theme.txt" <<-'EOF'
	title-text: "Platinum Linux"
	title-font: "ChicagoFLF Regular 32"
	title-color: "#000000"
	desktop-color: "#DDDDDD"
	message-font: "ChicagoFLF Regular 24"
	message-color: "#000000"
	+ boot_menu {
		left = 15%
		top = 30%
		width = 70%
		height = 40%
		item_font = "ChicagoFLF Regular 24"
		item_color = "#000000"
		selected_item_font = "ChicagoFLF Regular 24"
		selected_item_color = "#FFFFFF"
		selected_item_pixmap_style = "highlight_*.png"
		item_height = 48
		item_spacing = 8
		item_padding = 16
	}
	+ label {
		left = 15%
		top = 75%
		width = 70%
		align = "center"
		id = "__timeout__"
		text = "Starting in %d seconds"
		font = "ChicagoFLF Regular 24"
		color = "#555555"
	}
	EOF

	cat > "$s/boot/grub/grub.cfg" <<-EOF
	# Platinum Linux live USB
	set default=0
	set timeout=5
	insmod all_video
	insmod gfxterm
	insmod png
	set gfxmode=auto
	terminal_output gfxterm
	loadfont /boot/grub/themes/platinum/chicago-24.pf2
	loadfont /boot/grub/themes/platinum/chicago-32.pf2
	set theme=/boot/grub/themes/platinum/theme.txt

	menuentry "Platinum Linux $PLATINUM_VERSION" {
	    linux /boot/vmlinuz-platinum init=/usr/bin/platinum-init quiet loglevel=3
	    initrd /boot/initrd-platinum
	}
	menuentry "Platinum without graphics drivers (if the screen stays black)" {
	    linux /boot/vmlinuz-platinum init=/usr/bin/platinum-init nomodeset quiet loglevel=3
	    initrd /boot/initrd-platinum
	}
	menuentry "Platinum with a rescue shell" {
	    linux /boot/vmlinuz-platinum init=/usr/bin/platinum-init platinum.rescue console=tty0 console=ttyS0,115200
	    initrd /boot/initrd-platinum
	}
	menuentry "Firmware settings" { fwsetup }
	EOF

	mount_chroot "$ROOTFS"
	mkdir -p "$ROOTFS/tmp/iso"
	mount --bind "$s" "$ROOTFS/tmp/iso"
	local name="Platinum-$PLATINUM_VERSION-$(date +%Y%m%d).iso"
	in_chroot "
		set -e
		cd /tmp/iso
		t=boot/grub/themes/platinum
		f=\$(ls /usr/share/fonts/TTF/ChicagoFLF*.ttf /usr/share/fonts/TTF/chicago*.ttf 2>/dev/null | head -1)
		[ -n \"\$f\" ] || { echo 'no Chicago font in the image (fonts-platinum)'; exit 1; }
		grub-mkfont -s 24 -o \$t/chicago-24.pf2 \"\$f\"
		grub-mkfont -s 32 -o \$t/chicago-32.pf2 \"\$f\"
		# the highlight behind the chosen line: plain black, one pixel
		python3 - \$t <<'PY'
import struct, sys, zlib
def png(path, rgb):
    raw = b'\\x00' + bytes(rgb)
    def chunk(t, d):
        c = t + d
        return struct.pack('>I', len(d)) + c + struct.pack('>I', zlib.crc32(c) & 0xffffffff)
    data = b'\\x89PNG\\r\\n\\x1a\\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', 1, 1, 8, 2, 0, 0, 0)) \\
        + chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b'')
    open(path, 'wb').write(data)
for part in ('c', 'n', 's', 'e', 'w', 'ne', 'nw', 'se', 'sw'):
    png(f'{sys.argv[1]}/highlight_{part}.png', (0, 0, 0))
PY
		cat > /tmp/grub-early.cfg <<'EOG'
search --no-floppy --set=root --file /boot/platinum.sfs
set prefix=(\$root)/boot/grub
configfile \$prefix/grub.cfg
EOG
		grub-mkimage -O x86_64-efi -o EFI/BOOT/BOOTX64.EFI -c /tmp/grub-early.cfg -p /boot/grub \
			iso9660 part_gpt part_msdos fat normal search search_fs_file configfile linux \
			all_video efi_gop gfxterm gfxmenu png font echo test true loadenv reboot halt
		# the EFI partition a USB stick boots from, holding GRUB
		rm -f /tmp/efiboot.img
		mkfs.vfat -C -n PLATINUMEFI /tmp/efiboot.img 4096 >/dev/null
		mmd -i /tmp/efiboot.img ::/EFI ::/EFI/BOOT
		mcopy -i /tmp/efiboot.img EFI/BOOT/BOOTX64.EFI ::/EFI/BOOT/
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
