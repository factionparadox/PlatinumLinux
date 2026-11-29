# Stage: assemble the sealed system image from the binary packages.
# Nothing is compiled here except platinum-wm; everything else is reused.
# shellcheck shell=bash

stage_image() {
	local img="$ROOT/image" dl="$WORK/download" tarball shadow="$WORK/user.shadow"
	[ -e "$OUT/platinum.efi" ] || die "no kernel yet; run: sudo ./build.sh kernel"
	mount_chroot "$ROOT"

	say "Assembling the image from binary packages"
	rm -rf "$img"
	mkdir -p "$img"
	in_chroot "ROOT=/image emerge --usepkgonly --with-bdeps=n --quiet @system @platinum"

	say "Adding kernel modules, platinum-wm, platinummenu and platinum-lock"
	in_chroot "cd /usr/src/linux && make -s INSTALL_MOD_PATH=/image INSTALL_MOD_STRIP=1 modules_install"
	for prog in wm menu lock; do
		in_chroot "make -s -C /platinum/$prog clean install PREFIX=/usr DESTDIR=/image \
			CFLAGS='-march=native -O2 -pipe' && make -s -C /platinum/$prog clean"
	done

	say "Adding Platinum's files"
	(cd "$REPO/rootfs" && tar --owner=0 --group=0 -cf - .) | tar -xpf - -C "$img"
	# baselayout only makes these when building stage tarballs (USE=build)
	mkdir -p "$img"/{proc,sys,dev,run,tmp,home,mnt,root,data,media/usb,var/tmp}
	chmod 1777 "$img/tmp" "$img/var/tmp"; chmod 700 "$img/root"
	# the installer on the live USB copies this kernel to the new disk
	install -Dm644 "$OUT/platinum.efi" "$img/usr/share/platinum/platinum.efi"
	install -Dm644 "$REPO/lib/luks.sh" "$img/usr/share/platinum/luks.sh"
	install -Dm644 "$REPO/theme/jotaro/jotaro.ansi" "$img/usr/share/platinum/jotaro.ansi"
	rm -f "$img/etc/os-release"
	cat > "$img/etc/os-release" <<-EOF
		NAME="Platinum Linux"
		PRETTY_NAME="Platinum Linux"
		ID=platinum
		ID_LIKE=gentoo
		HOME_URL="https://github.com/factionparadox/PlatinumLinux"
		LOGO=platinum
	EOF
	printf 'Xft.dpi: %s\nXft.antialias: true\nXft.hinting: true\nXft.hintstyle: hintslight\nXft.rgba: rgb\nXcursor.size: %s\n' \
		"$DPI" "$(( DPI / 4 ))" > "$img/usr/share/platinum/skel/.Xresources"
	cat > "$img/etc/platinum.conf" <<-EOF
		PLATINUM_USER="$USERNAME"
		PLATINUM_XKB_LAYOUT="$XKB_LAYOUT"
		PLATINUM_BUILT="$(date -u +%Y-%m-%dT%H:%MZ)"
	EOF

	say "Platinum GTK theme and icons (linux-retroism, pinned)"
	mkdir -p "$dl"
	tarball="$dl/retroism-$RETROISM_COMMIT.tar.gz"
	[ -s "$tarball" ] || curl -fsSL -o "$tarball" \
		"https://codeload.github.com/diinki/linux-retroism/tar.gz/$RETROISM_COMMIT"
	mkdir -p "$img/usr/share/themes" "$img/usr/share/icons"
	tar -xzf "$tarball" -C "$img/usr/share/themes" --strip-components=2 \
		--wildcards "*/gtk_theme/ClassicPlatinumStreamlined"
	tar -xzf "$tarball" -C "$img/usr/share/icons" --strip-components=2 \
		--wildcards "*/icon_theme/RetroismIcons"

	say "System settings"
	echo "hostname=\"$HOSTNAME\"" > "$img/etc/conf.d/hostname"
	sed -i "s/^keymap=.*/keymap=\"$KEYMAP\"/" "$img/etc/conf.d/keymaps"
	ln -sf "/usr/share/zoneinfo/$TIMEZONE" "$img/etc/localtime"
	printf '%s UTF-8\nC.UTF-8 UTF-8\n' "$LOCALE" > "$img/etc/locale.gen"
	# locale-gen and env-update live in the build root, not the image
	in_chroot "locale-gen -q --prefix /image"
	printf 'LANG="%s"\nLC_COLLATE="C.UTF-8"\n' "$LOCALE" > "$img/etc/env.d/02locale"
	in_chroot "ROOT=/image env-update" >/dev/null
	echo "agetty_options=\"--autologin $USERNAME --noclear\"" > "$img/etc/conf.d/agetty.tty1"
	if grep -q 'rc_cgroup_mode=' "$img/etc/rc.conf"; then
		sed -i 's/^#*rc_cgroup_mode=.*/rc_cgroup_mode="unified"/' "$img/etc/rc.conf"
	else
		echo 'rc_cgroup_mode="unified"' >> "$img/etc/rc.conf"
	fi

	say "Services"
	for s in udev udev-trigger; do chroot "$img" rc-update -q add "$s" sysinit || true; done
	for s in dbus wpa_supplicant dhcpcd acpid local; do chroot "$img" rc-update -q add "$s" default || true; done
	for t in 2 3 4 5 6; do chroot "$img" rc-update -q del "agetty.tty$t" default 2>/dev/null || true; done

	for t in rc-update useradd passwd chpasswd; do
		chroot "$img" /bin/sh -c "command -v $t" >/dev/null || die "$t missing from the image"
	done

	say "Your user: $USERNAME"
	chroot "$img" useradd -M -u 1000 -U -G wheel,video,audio,input -s /bin/bash "$USERNAME"
	chroot "$img" passwd -l root >/dev/null
	if [ ! -s "$shadow" ]; then
		say "Choose a password for $USERNAME (used for unlocking and doas)"
		until chroot "$img" passwd "$USERNAME"; do :; done
		grep "^$USERNAME:" "$img/etc/shadow" | cut -d: -f2 > "$shadow"
		chmod 600 "$shadow"
	else
		echo "$USERNAME:$(cat "$shadow")" | chroot "$img" chpasswd -e
	fi

	say "Sealing the image (EROFS, lz4hc)"
	rm -f "$OUT/platinum-root.erofs"
	in_chroot "mkfs.erofs -zlz4hc,9 /platinum/out/platinum-root.erofs /image >/dev/null"
	date -u +%Y-%m-%dT%H:%MZ > "$OUT/VERSION"
	say "Image: $(du -h "$OUT/platinum-root.erofs" | cut -f1) in $OUT/platinum-root.erofs"
}
