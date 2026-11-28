# Stage: configure Portage inside the build system and fetch the package tree.
# shellcheck shell=bash

stage_portage() {
	local jobs
	[ -d "$ROOT/etc/portage" ] || die "no build system yet; run: sudo ./build.sh stage3"
	mount_chroot "$ROOT"

	say "Installing Platinum's Portage configuration"
	jobs="$(nproc)"
	cp "$REPO/portage/make.conf" "$ROOT/etc/portage/make.conf"
	printf 'MAKEOPTS="-j%s -l%s"\n' "$jobs" "$jobs" >> "$ROOT/etc/portage/make.conf"
	for d in package.use package.accept_keywords package.mask package.license sets repos.conf; do
		mkdir -p "$ROOT/etc/portage/$d"
		cp "$REPO/portage/$d/"* "$ROOT/etc/portage/$d/"
	done
	# the stage3 ships a gentoo.conf in repos.conf; keep it, ours sits beside it
	[ -e "$ROOT/etc/portage/repos.conf/gentoo.conf" ] || \
		cp "$ROOT/usr/share/portage/config/repos.conf" "$ROOT/etc/portage/repos.conf/gentoo.conf"

	say "Fetching the Gentoo package tree (signed snapshot)"
	in_chroot "emerge-webrsync -q"

	say "Selecting the plain OpenRC profile"
	in_chroot "eselect profile set default/linux/amd64/23.0"

	say "Locale and timezone for the build system"
	echo "$LOCALE UTF-8" > "$ROOT/etc/locale.gen"
	echo "C.UTF-8 UTF-8" >> "$ROOT/etc/locale.gen"
	in_chroot "locale-gen -q && eselect locale set $LOCALE >/dev/null"
	ln -sf "/usr/share/zoneinfo/$TIMEZONE" "$ROOT/etc/localtime"
}
