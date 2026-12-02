# Make a freshly installed CRUX root into this machine's Platinum Linux:
# user, names, clock, language, disks, and the ports settings. Used by the
# installer and the VM test, so both run the same code. Sourced; needs
# say/die from lib/common.sh.
# shellcheck shell=bash

# crux_setup_root <root> <user> <password-hash> [march]
#   hostname, keymap and so on come from build.conf's variables
crux_setup_root() {
	local r="$1" user="$2" hash="$3" march="${4:-x86-64-v3}"

	cat > "$r/etc/platinum.conf" <<-EOF
		PLATINUM_USER="$user"
		PLATINUM_HOSTNAME="${HOSTNAME:-platinum}"
		PLATINUM_KEYMAP="${KEYMAP:-uk}"
		PLATINUM_XKB_LAYOUT="${XKB_LAYOUT:-gb}"
	EOF
	cat > "$r/etc/fstab" <<-EOF
		# Platinum Linux
		PARTLABEL=platinum-root        /      ext4  noatime          0 1
		/dev/mapper/platinum-home      /home  ext4  noatime,nofail   0 2
		/dev/mapper/platinum-swap      none   swap  sw,nofail        0 0
	EOF
	printf '127.0.0.1 localhost %s\n::1       localhost\n' "${HOSTNAME:-platinum}" > "$r/etc/hosts"
	ln -sfn "/usr/share/zoneinfo/${TIMEZONE:-Europe/London}" "$r/etc/localtime"

	local loc="${LOCALE:-en_GB.UTF-8}"
	chroot "$r" localedef -i "${loc%%.*}" -f UTF-8 "$loc" 2>/dev/null || true
	grep -q '^export LANG=' "$r/etc/profile" || \
		sed -i "s|^umask 022|export LANG=$loc\n\numask 022|" "$r/etc/profile"

	if ! grep -q "^$user:" "$r/etc/passwd"; then
		chroot "$r" /usr/bin/env PATH=/sbin:/usr/sbin:/bin:/usr/bin useradd -M -u 1000 -U -G wheel,video,audio,input -s /bin/bash "$user"
	fi
	[ -n "$hash" ] && chroot "$r" /usr/bin/env PATH=/sbin:/usr/sbin:/bin:/usr/bin usermod -p "$hash" "$user"
	chroot "$r" /usr/bin/env PATH=/sbin:/usr/sbin:/bin:/usr/bin passwd -l root >/dev/null

	# ports: Platinum's own collection and contrib on, builds use every core
	# and this CPU, and files a port didn't list aren't an error
	sed -i 's|^# *prtdir /usr/ports/contrib|prtdir /usr/ports/contrib|' "$r/etc/prt-get.conf"
	grep -q '/usr/ports/platinum' "$r/etc/prt-get.conf" || \
		sed -i '0,/^prtdir/s||prtdir /usr/ports/platinum\n&|' "$r/etc/prt-get.conf"
	# let ports run their own after-install steps
	sed -i 's|^# *runscripts .*|runscripts yes|; s|^runscripts .*|runscripts yes|' "$r/etc/prt-get.conf"
	[ -f "$r/etc/ports/contrib.rsync.inactive" ] && \
		mv "$r/etc/ports/contrib.rsync.inactive" "$r/etc/ports/contrib.rsync"
	sed -i -e "s|^export CFLAGS=.*|export CFLAGS=\"-O2 -march=$march -pipe\"|" \
	       -e 's|^# *export JOBS=.*|export JOBS=$(nproc)|' \
	       -e 's|^# *export MAKEFLAGS=.*|export MAKEFLAGS="-j $JOBS"|' \
	       -e 's|^# *PKGMK_IGNORE_NEW=.*|PKGMK_IGNORE_NEW="yes"|' "$r/etc/pkgmk.conf"
}
