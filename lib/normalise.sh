# Turn a Platinum system tree into a normal, writable Gentoo install, and
# repair one. Used by tools/make-normal, tools/fix-normal and the VM test,
# so all three run exactly the same code. Sourced; needs say/warn/die.
# shellcheck shell=bash

# normalise_root <tree> <repo>
normalise_root() {
	local r="$1" repo="$2" user
	# Platinum's own files, newest versions: scripts, and its /etc settings
	# except the ones that are yours (fstab is written below; saved Wi-Fi
	# networks are kept)
	(cd "$repo/rootfs" && tar --owner=0 --group=0 --mode=go-w \
		--exclude=./etc/fstab --exclude=./etc/wpa_supplicant/wpa_supplicant.conf -cf - .) \
		| tar --keep-directory-symlink -xpf - -C "$r"
	[ -f "$r/etc/wpa_supplicant/wpa_supplicant.conf" ] || \
		install -m600 "$repo/rootfs/etc/wpa_supplicant/wpa_supplicant.conf" "$r/etc/wpa_supplicant/wpa_supplicant.conf"
	chmod 600 "$r/etc/wpa_supplicant/wpa_supplicant.conf"
	# nothing Platinum shipped may be changed by anyone but root: earlier
	# copies made /usr, /etc, /usr/bin and doas.conf group-writable
	(cd "$repo/rootfs" && find . -type f -o -type d) | while read -r f; do
		[ -e "$r/$f" ] && chown 0:0 "$r/$f" && chmod go-w "$r/$f"
	done
	. "$repo/lib/finish-root.sh"
	finish_root "$r" normal
	# no more sealed image, A/B slots or settings overlay
	rm -f "$r/sbin/platinum-init" "$r/usr/bin/platinum-slot" "$r/usr/bin/platinum-install" \
		"$r/usr/share/applications/platinum-install.desktop"
	sed -i '/platinum-slot/d; /This boot worked/d' "$r/etc/local.d/platinum.start"
	rmdir "$r/data" 2>/dev/null || true
	cat > "$r/etc/fstab" <<-EOF
	# Platinum Linux, a normal install
	PARTLABEL=platinum-root        /      ext4  noatime                        0 1
	/dev/mapper/platinum-home      /home  ext4  noatime,nofail                 0 2
	/dev/mapper/platinum-swap      none   swap  sw,nofail                      0 0
	tmpfs                          /tmp   tmpfs mode=1777,nosuid,nodev         0 0
EOF
	# Portage: ready-built packages from Gentoo, the 23.0 OpenRC profile
	cp -a "$repo/normal/etc/portage/." "$r/etc/portage/"
	ln -sfn ../../var/db/repos/gentoo/profiles/default/linux/amd64/23.0 "$r/etc/portage/make.profile"
	mkdir -p "$r/var/db/repos/gentoo" "$r/var/cache/binpkgs" "$r/var/cache/distfiles"
	# Platinum's own small package repository (the Chicago font), so Portage
	# keeps managing it instead of treating it as an orphan to remove
	mkdir -p "$r/var/db/repos/platinum" "$r/etc/portage/repos.conf"
	cp -a "$repo/overlay/." "$r/var/db/repos/platinum/"
	printf '[platinum]\nlocation = /var/db/repos/platinum\nauto-sync = no\n' \
		> "$r/etc/portage/repos.conf/platinum.conf"
	# what you have installed: the build recorded it as a set whose file
	# only exists in the build tools, so list the programs themselves
	grep -v '^\s*#' "$repo/portage/sets/platinum" | awk 'NF {print $1}' \
		| grep -vx 'sys-fs/erofs-utils' | sort -u - "$r/var/lib/portage/world" 2>/dev/null \
		| awk NF > "$r/var/lib/portage/world.new"
	mv "$r/var/lib/portage/world.new" "$r/var/lib/portage/world"
	sed -i '/^@platinum$/d' "$r/var/lib/portage/world_sets" 2>/dev/null || true
	[ -x "$r/usr/bin/getuto" ] || sed -i 's/ binpkg-request-signature//' "$r/etc/portage/make.conf"
	[ -x "$r/usr/bin/emerge" ] || warn "emerge isn't in this system; updates will need it installed first"
	# platinum-init used to give the user a home; now a boot script does,
	# before the console logs in (and keeps ~/.cache for the session log)
	user="$(sed -n 's/^PLATINUM_USER="\(.*\)"$/\1/p' "$r/etc/platinum.conf")"
	cat > "$r/etc/local.d/platinum-home.start" <<-'EOF'
	#!/bin/sh
	. /etc/platinum.conf
	h="/home/$PLATINUM_USER"
	[ -n "$PLATINUM_USER" ] || exit 0
	if [ ! -d "$h" ]; then
		cp -a /usr/share/platinum/skel "$h"
		chown -R "$PLATINUM_USER:$PLATINUM_USER" "$h"; chmod 700 "$h"
	fi
	[ -d "$h/.cache" ] || { mkdir -p "$h/.cache"; chown "$PLATINUM_USER:$PLATINUM_USER" "$h/.cache"; }
EOF
	chmod 755 "$r/etc/local.d/platinum-home.start"

}
