# Stage: build a kernel for this one machine.
# It starts from the modules your Framework is using right now, so run this
# stage on the Framework itself (from any Linux that has its hardware working).
# shellcheck shell=bash

stage_kernel() {
	local hw="$WORK/hw" product
	mount_chroot "$ROOT"
	mkdir -p "$hw"

	product="$(cat /sys/class/dmi/id/product_name 2>/dev/null || echo unknown)"
	case "$product" in
		*Framework*|*Laptop\ 13*) say "Building for: $product" ;;
		*) warn "This doesn't look like the Framework ($product). The kernel is tailored to the machine it's built on." ;;
	esac
	# start from the running kernel's config, which already has every driver
	# this laptop needs, then trim it to the modules actually in use
	lsmod > "$hw/lsmod.txt"
	if [ -r "/boot/config-$(uname -r)" ]; then
		cp "/boot/config-$(uname -r)" "$hw/base.config"
	elif [ -r /proc/config.gz ]; then
		zcat /proc/config.gz > "$hw/base.config"
	else
		die "can't find the running kernel's config (/boot/config-$(uname -r) or /proc/config.gz)"
	fi
	mkdir -p "$ROOT/hw"
	cp "$hw/lsmod.txt" "$hw/base.config" "$ROOT/hw/"

	say "Fetching the newest Gentoo kernel sources"
	in_chroot "emerge --update --noreplace sys-kernel/gentoo-sources"
	in_chroot "eselect kernel set \$(eselect kernel list | awk '/linux-/{n=\$1} END{gsub(/[\\[\\]]/,\"\",n); print n}')"

	say "Building the early-boot initramfs (unlock and resume)"
	in_chroot "emerge --update --noreplace sys-apps/busybox sys-fs/cryptsetup sys-apps/file"
	in_chroot "/platinum/initramfs/build-initramfs.sh /var/tmp/platinum-initramfs >/dev/null"

	say "Configuring for this laptop only"
	in_chroot "cd /usr/src/linux && cp /hw/base.config .config \
		&& yes '' | make -s LSMOD=/hw/lsmod.txt localmodconfig >/dev/null \
		&& scripts/kconfig/merge_config.sh -m .config /platinum/kernel/platinum.config >/dev/null \
		&& make -s olddefconfig"

	say "Checking the options Platinum can't boot without"
	local missing="" opt
	for opt in EFI_STUB BLK_DEV_NVME EROFS_FS DM_CRYPT BLK_DEV_INITRD OVERLAY_FS USB_STORAGE BLK_DEV_SD \
	           EXT4_FS DEVTMPFS HIBERNATION KEYBOARD_ATKBD USB_HID DRM_SIMPLEDRM; do
		grep -q "^CONFIG_$opt=y" "$ROOT/usr/src/linux/.config" || missing="$missing $opt"
	done
	grep -q '^CONFIG_INITRAMFS_SOURCE="/var/tmp/platinum-initramfs/initramfs.list"' \
		"$ROOT/usr/src/linux/.config" || missing="$missing INITRAMFS_SOURCE"
	[ -z "$missing" ] || die "kernel config is missing:$missing"

	say "Compiling the kernel"
	in_chroot "cd /usr/src/linux && make -s -j\$(nproc) bzImage modules"

	cp "$ROOT/usr/src/linux/arch/x86/boot/bzImage" "$OUT/platinum.efi"
	cp "$ROOT/usr/src/linux/.config" "$OUT/kernel.config"
	say "Kernel written to $OUT/platinum.efi"
}
