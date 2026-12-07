# Stages 4-6: every program in Platinum, compiled from its port with pkgmk
# inside the image and installed with pkgadd. Three tiers, each built in
# the order of its ORDER file:
#
#   core      LFS chapter 8: the compiler, the C library and the basics
#   desktop   X, Mesa, sound, networking, disks, the programs you use
#   platinum  the kernel, platinum-init, the window manager and the look
#
# Finished packages are kept in $WORK/packages. A port is compiled again
# only when its recipe changes, or the USE flags it uses do.

ports_list() { grep -v '^\s*#' "$REPO/ports/$1/ORDER" | grep -v '^\s*$'; }

# a hash of everything a port is built from: its folder, the folders of
# this repo named in its FROM file, and its USE flags. "# Depends on:" lines
# are left out: who needs whom changes the order, not what's compiled.
port_stamp() {
	local tier=$1 p=$2 dirs=("$REPO/ports/$1/$2") d fl
	if [ -f "$REPO/ports/$tier/$p/FROM" ]; then
		while read -r d; do [ -n "$d" ] && dirs+=("$REPO/$d"); done < "$REPO/ports/$tier/$p/FROM"
	fi
	fl=$(in_chroot "pkgmk -F /platinum/ports/$tier/$p")
	{ find "${dirs[@]}" -type f -print0 | LC_ALL=C sort -z | xargs -0 cat | LC_ALL=C sed '/^# Depends on:/d'; echo "$fl"; } | sha256sum | cut -c1-16
}

# the port's sources, downloaded here (the image has no network tools
# until the desktop tier)
port_fetch() {
	local tier=$1 p=$2 file url
	while read -r file url; do
		[ -n "$url" ] && fetch "$url" "$file"
	done < <(in_chroot "pkgmk -S /platinum/ports/$tier/$p")
	return 0
}

port_install() {
	local tier=$1 p=$2 f force=
	f=$(ls "$WORK/packages/$p"/*.pkg.tar.* 2>/dev/null | head -1)
	[ -n "$f" ] || die "no package for $p"
	# the core tier replaces the temporary tools, which no package owns
	[ "$tier" = core ] && force=-f
	mkdir -p "$ROOTFS/var/tmp/pkgin"
	cp "$f" "$ROOTFS/var/tmp/pkgin/"
	run_logged "install-$p" in_chroot "
		set -e
		f=/var/tmp/pkgin/$(basename "$f")
		if pkginfo -i | grep -q '^$p '; then pkgadd -u $force \"\$f\"; else pkgadd $force \"\$f\"; fi
		rm -f \"\$f\"
		for s in /platinum/ports/$tier/$p/post-install /platinum/ports/$tier/$p/$p.post-install; do
			[ -f \"\$s\" ] && bash \"\$s\"
		done
		true
	"
}

# build_tier TIER [PORT...]
build_tier() {
	local tier=$1 p stamp ports
	shift
	mount_chroot "$ROOTFS"
	mkdir -p "$WORK/packages"
	# the newest pkgmk from this repository, even before its port is built
	install -m755 "$REPO/tools/pkgmk" "$ROOTFS/usr/bin/pkgmk"
	if [ $# -gt 0 ]; then ports=("$@"); else mapfile -t ports < <(ports_list "$tier"); fi
	for p in "${ports[@]}"; do
		[ -f "$REPO/ports/$tier/$p/Pkgfile" ] || die "no port called $p in ports/$tier"
		stamp=$(port_stamp "$tier" "$p")
		if [ -f "$WORK/packages/$p/.stamp" ] && [ "$(cat "$WORK/packages/$p/.stamp")" = "$stamp" ]; then
			# built already; just make sure it's installed
			in_chroot "pkginfo -i | grep -q '^$p '" || port_install "$tier" "$p"
			continue
		fi
		msg "$tier: $p"
		port_fetch "$tier" "$p"
		rm -rf "$WORK/packages/$p"
		mkdir -p "$WORK/packages/$p" "$ROOTFS/var/tmp/pkgout"
		run_logged "$p" in_chroot "rm -f /var/tmp/pkgout/*; pkgmk -o /var/tmp/pkgout /platinum/ports/$tier/$p"
		mv "$ROOTFS"/var/tmp/pkgout/*.pkg.tar.* "$WORK/packages/$p/"
		echo "$stamp" > "$WORK/packages/$p/.stamp"
		port_install "$tier" "$p"
	done
	umount_chroot "$ROOTFS"
}

stage_core()     { build_tier core "$@"; }
stage_desktop()  { build_tier desktop "$@"; }
stage_platinum() { build_tier platinum "$@"; }
