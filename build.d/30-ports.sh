# Stage 3: Platinum's own ports, compiled with pkgmk inside the image for
# this machine's family of CPU, and installed. Finished packages are kept
# in $PORTS_OUT, so a rebuild only compiles ports whose recipe (or the
# Platinum source it's built from) changed.

ports_list() { grep -v '^\s*#' "$REPO/ports/ORDER" | grep -v '^\s*$'; }

# a hash of everything a port is built from: its folder, plus the folders
# of this repo named in its FROM file
port_stamp() {
	local p=$1 dirs=("$REPO/ports/$1") d
	if [ -f "$REPO/ports/$p/FROM" ]; then
		while read -r d; do [ -n "$d" ] && dirs+=("$REPO/$d"); done < "$REPO/ports/$p/FROM"
	fi
	find "${dirs[@]}" -type f -print0 | LC_ALL=C sort -z | xargs -0 cat | sha256sum | cut -c1-16
}

stage_ports() {
	mount_chroot "$ROOTFS"
	mkdir -p "$PORTS_OUT" "$WORK/sources"
	info "the compiler and build tools"
	in_chroot "cards install cards.devel python pkgconf make patch meson ninja cmake"
	# compile for the laptop's CPU (see PLATINUM_MARCH), on every core
	in_chroot "sed -i 's/^export CFLAGS=.*/export CFLAGS=\"-O2 -march=$PLATINUM_MARCH -pipe\"/; s/^export CXXFLAGS=.*/export CXXFLAGS=\"\$CFLAGS\"/' /etc/pkgmk.conf"
	export MAKEFLAGS="-j$(nproc)"

	local port stamp ports=("$@")
	[ ${#ports[@]} -gt 0 ] || mapfile -t ports < <(ports_list)
	for port in "${ports[@]}"; do
		[ -f "$REPO/ports/$port/Pkgfile" ] || die "no port called $port in ports/"
		stamp=$(port_stamp "$port")
		if [ -f "$PORTS_OUT/$port/.stamp" ] && [ "$(cat "$PORTS_OUT/$port/.stamp")" = "$stamp" ]; then
			info "$port is up to date"
			port_install "$port"
			continue
		fi
		msg "compiling $port"
		local deps
		deps=$(bash -c '. "$1"; echo "${makedepends[*]:-} ${run[*]:-}"' _ "$REPO/ports/$port/Pkgfile")
		if [ -n "$(words "$deps")" ]; then
			in_chroot "
				todo=''
				for d in $deps; do [ -d /var/lib/pkg/DB/\$d ] || todo=\"\$todo \$d\"; done
				[ -z \"\$todo\" ] || cards install \$todo
			"
		fi
		install_halves lib devel
		rm -rf "${ROOTFS:?}/var/tmp/ports/${port:?}"
		mkdir -p "$ROOTFS/var/tmp/ports"
		cp -a "$REPO/ports/$port" "$ROOTFS/var/tmp/ports/$port"
		port_sources "$port"
		in_chroot "set -e; cd /var/tmp/ports/$port; pkgmk -d -if -cf /etc/pkgmk.conf"
		# keep the downloaded sources for next time
		find "$ROOTFS/var/tmp/ports/$port" -maxdepth 1 -type f \( -name '*.tar.*' -o -name '*.zip' -o -name '*.tgz' \) \
			-exec cp -n {} "$WORK/sources/" \;
		rm -rf "${PORTS_OUT:?}/${port:?}"
		mkdir -p "$PORTS_OUT/$port"
		cp "$ROOTFS"/var/tmp/ports/"$port"/*.cards-* "$PORTS_OUT/$port/"
		echo "$stamp" > "$PORTS_OUT/$port/.stamp"
		rm -rf "${ROOTFS:?}/var/tmp/ports/${port:?}"
		port_install "$port"
	done
	umount_chroot "$ROOTFS"
}

# sources already in $WORK/sources are used instead of downloading them
port_sources() {
	local port=$1 url
	while read -r url; do
		[ -n "$url" ] || continue
		[ -f "$WORK/sources/${url##*/}" ] && cp "$WORK/sources/${url##*/}" "$ROOTFS/var/tmp/ports/$port/"
	done < <(bash -c '. "$1"; printf "%s\n" "${source[@]}"' _ "$REPO/ports/$port/Pkgfile")
	return 0
}

port_install() {
	local port=$1 f name
	mkdir -p "$ROOTFS/var/tmp/port-packages"
	for f in "$PORTS_OUT/$port"/*.cards-*; do
		[ -f "$f" ] || continue
		name=$(basename "$f")
		cp "$f" "$ROOTFS/var/tmp/port-packages/"
		in_chroot "
			cd /var/tmp/port-packages
			n=\$(bsdtar -xOf '$name' .META 2>/dev/null | sed -n 's/^N//p' | head -1)
			[ -n \"\$n\" ] || n=$port
			if [ -d /var/lib/pkg/DB/\$n ]; then pkgadd -u '$name'; else pkgadd '$name'; fi
		"
		# a port named like a NuTyX package (systemd) is kept in the image
		# so 'platinum update' can put it back after NuTyX replaces it
		if [ -e "$REPO/ports/$port/HELD" ]; then
			case $name in *.devel.cards-*|*.doc.cards-*|*.man.cards-*) ;; *)
				mkdir -p "$ROOTFS/usr/share/platinum/held"
				rm -f "$ROOTFS/usr/share/platinum/held/${name%%.cards-*}".cards-*
				cp "$f" "$ROOTFS/usr/share/platinum/held/" ;;
			esac
		fi
	done
	rm -rf "$ROOTFS/var/tmp/port-packages"
}
