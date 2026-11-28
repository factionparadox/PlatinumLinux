# Stage: build the live USB image, out/platinum-live.img.
#
# It's a GPT disk image rather than a classic ISO: an EFI partition with the
# Limine boot menu and the kernel, plus the sealed system image as its own
# partition. The kernel's built-in initramfs finds the platinum-live partition by name.
# Flash it with:  sudo dd if=out/platinum-live.img of=/dev/sdX bs=4M conv=fsync
# shellcheck shell=bash

stage_live() {
	local erofs="$OUT/platinum-root.erofs" img="$OUT/platinum-live.img"
	local tmp="$WORK/live" mib=1048576 esp_mib=128 root_mib total_mib
	local rootuuid espuuid limine

	[ -s "$erofs" ] || die "no system image yet; run: sudo ./build.sh image"
	command -v sfdisk >/dev/null || die "missing sfdisk on this machine (util-linux)"
	mount_chroot "$ROOT"

	say "Tools for the USB image (build system only, not in the OS)"
	in_chroot "emerge --update --noreplace sys-boot/limine sys-fs/mtools sys-fs/dosfstools"
	limine="$ROOT/usr/share/limine/BOOTX64.EFI"
	[ -s "$limine" ] || die "Limine's BOOTX64.EFI not found at $limine"

	rm -rf "$tmp"; mkdir -p "$tmp"
	rootuuid="$(cat /proc/sys/kernel/random/uuid)"
	espuuid="$(cat /proc/sys/kernel/random/uuid)"
	# the built-in initramfs mounts the "platinum-live" partition and skips unlocking
	local cmdline="root=PARTUUID=$rootuuid ro platinum.live=1 net.ifnames=0 quiet"

	cat > "$tmp/limine.conf" <<-EOF
		timeout: 3
		interface_branding: Platinum Linux
		interface_branding_colour: 4B3F9E
		interface_help_hidden: yes
		wallpaper: boot():/platinum-boot.png
		wallpaper_style: stretched
		term_background: FF000000
		term_foreground: 222222
		term_background_bright: E4E4E4
		term_foreground_bright: 000000
		term_palette: 222222;B22222;2E7D32;8B5A00;4B3F9E;6A3FA0;00707F;5A5A5A
		term_palette_bright: 8A8A8A;D04040;3FA046;C89B00;8787FF;9A6FD0;30A0B0;FFFFFF
		term_margin: 96
		term_margin_gradient: 0

		/Platinum Linux
		    protocol: linux
		    path: boot():/platinum.efi
		    cmdline: $cmdline

		/Platinum Linux (safe graphics)
		    protocol: linux
		    path: boot():/platinum.efi
		    cmdline: $cmdline nomodeset
	EOF

	say "EFI partition (${esp_mib} MiB)"
	in_chroot "cd /platinum/out && rm -f /tmp/esp.img \
		&& mkfs.vfat -n PLATINUM -C /tmp/esp.img $(( esp_mib * 1024 )) >/dev/null \
		&& mmd -i /tmp/esp.img ::/EFI ::/EFI/BOOT \
		&& mcopy -i /tmp/esp.img /usr/share/limine/BOOTX64.EFI ::/EFI/BOOT/BOOTX64.EFI \
		&& mcopy -i /tmp/esp.img platinum.efi ::/platinum.efi"
	cp "$tmp/limine.conf" "$ROOT/tmp/limine.conf"
	cp "$REPO/theme/boot/limine-wallpaper.png" "$ROOT/tmp/platinum-boot.png"
	in_chroot "mcopy -i /tmp/esp.img /tmp/limine.conf ::/limine.conf \
		&& mcopy -i /tmp/esp.img /tmp/limine.conf ::/EFI/BOOT/limine.conf \
		&& mcopy -i /tmp/esp.img /tmp/platinum-boot.png ::/platinum-boot.png"

	say "Laying out the disk image"
	root_mib=$(( ( $(stat -c %s "$erofs") + mib - 1 ) / mib + 16 ))
	total_mib=$(( 1 + esp_mib + root_mib + 1 ))
	rm -f "$img"
	truncate -s "${total_mib}M" "$img"
	sfdisk -q "$img" <<-EOF
		label: gpt
		start=2048, size=$(( esp_mib * 2048 )), type=C12A7328-F81F-11D2-BA4B-00A0C93EC93B, name="PLATINUM-ESP", uuid=$espuuid
		size=$(( root_mib * 2048 )), type=0FC63DAF-8483-4772-8E79-3D69D8477DE4, name="platinum-live", uuid=$rootuuid
	EOF
	dd if="$ROOT/tmp/esp.img" of="$img" bs=1M seek=1 conv=notrunc status=none
	dd if="$erofs" of="$img" bs=1M seek=$(( 1 + esp_mib )) conv=notrunc status=none
	rm -f "$ROOT/tmp/esp.img" "$ROOT/tmp/limine.conf" "$ROOT/tmp/platinum-boot.png"

	say "Live USB image: $img ($(du -h "$img" | cut -f1))"
	say "Flash it with: sudo dd if=$img of=/dev/sdX bs=4M conv=fsync status=progress"
}
