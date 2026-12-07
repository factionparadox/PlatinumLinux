# Stages 1-3: the computer doing the build, the sources, and the LFS
# toolchain (chapters 5-7) up to a chroot that can build packages.

# ---------------------------------------------------------------- host
# What LFS needs on the computer doing the build. On Arch-based systems
# (Dream OS) the build offers to install what's missing with pacman.
stage_host() {
	local missing=() t
	for t in bash ld bison chown diff find gawk gcc g++ grep gzip m4 make patch perl python3 sed tar makeinfo xz curl git; do
		command -v "$t" >/dev/null 2>&1 || missing+=("$t")
	done
	if [ ${#missing[@]} -gt 0 ]; then
		warn "this computer is missing: ${missing[*]}"
		if command -v pacman >/dev/null; then
			ask "Install them now with pacman (base-devel texinfo python curl git)?" || die "the build needs them"
			pacman -S --needed --noconfirm base-devel texinfo python curl git || die "pacman couldn't install them"
		else
			die "install those with your package manager, then run sudo ./build again"
		fi
	fi
	# the chroot stages run programs built for x86-64-v3
	grep -qw avx2 /proc/cpuinfo || die "this computer's CPU has no AVX2 (x86-64-v3), which the build needs"
	local free
	mkdir -p "$WORK"
	free=$(df -Pk "$WORK" | awk 'NR == 2 { print int($4 / 1048576) }')
	[ "$free" -ge 40 ] || warn "only $free GB free where the build happens ($WORK); it needs about 40"
	info "$(nproc) cores; $free GB free"
}

# ---------------------------------------------------------------- sources
# Everything LFS needs, checked against LFS's own checksums. The ports'
# sources are fetched by the ports stages.
stage_sources() {
	mkdir -p "$WORK/sources"
	local url sum
	while read -r url sum; do
		case $url in ''|'#'*) continue ;; esac
		fetch "$url"
		[ -e "$WORK/sources/.ok-${url##*/}" ] && continue
		check_sum "$WORK/sources/${url##*/}" "$sum"
		touch "$WORK/sources/.ok-${url##*/}"
	done < "$REPO/lfs/sources"
}

# ---------------------------------------------------------------- toolchain
# LFS chapters 5 and 6, as an ordinary user: the owner of this folder, or
# 'nobody' if that's root.
TOOLCHAIN_STEPS=(layout binutils-pass1 gcc-pass1 linux-headers glibc libstdcxx
	m4 ncurses bash coreutils diffutils file findutils gawk grep gzip make
	patch sed tar xz binutils-pass2 gcc-pass2)

build_user() {
	local u
	u=$(stat -c %U "$REPO")
	[ "$u" != root ] && [ "$u" != UNKNOWN ] && { echo "$u"; return; }
	echo nobody
}

stage_toolchain() {
	local u s
	u=$(build_user)
	mkdir -p "$ROOTFS" "$WORK/tbuild"
	chown "$u" "$ROOTFS" "$WORK/tbuild"
	# a fresh image belongs to the build user until chapter 7 hands it to root
	[ -e "$WORK/.steps/toolchain-owned" ] || {
		chown -R "$u" "$ROOTFS"
		step_done toolchain-owned
	}
	for s in "${TOOLCHAIN_STEPS[@]}"; do
		step_is_done "toolchain-$s" && continue
		msg "toolchain: $s"
		run_logged "toolchain-$s" setpriv --reuid="$u" --regid="$(id -g "$u")" --clear-groups \
			env -i HOME="$WORK/tbuild" LFS="$ROOTFS" LFS_SRC="$WORK/sources" \
			LFS_BUILD="$WORK/tbuild" MAKEFLAGS="-j$(nproc)" TERM="${TERM:-linux}" \
			bash "$REPO/lfs/toolchain.sh" "$s"
		step_done "toolchain-$s"
	done
	chown -R root:root "$ROOTFS"
	rm -rf "$WORK/tbuild"
}

# ---------------------------------------------------------------- temptools
# LFS chapter 7 inside the image, then the packaging tools.
TEMPTOOLS_STEPS=(dirs files gettext bison perl zlib mpdecimal python texinfo
	util-linux cleanup libarchive pkgutils pkgmk)

stage_temptools() {
	local s
	chown -R root:root "$ROOTFS"
	mkdir -p "$ROOTFS"/{dev,proc,sys,run}
	mount_chroot "$ROOTFS"
	for s in "${TEMPTOOLS_STEPS[@]}"; do
		step_is_done "temptools-$s" && continue
		msg "temporary tools: $s"
		run_logged "temptools-$s" in_chroot "bash /platinum/lfs/temptools.sh $s"
		step_done "temptools-$s"
	done
	write_pkgmk_conf
	umount_chroot "$ROOTFS"
}

# pkgmk's settings and the USE flags inside the image
write_pkgmk_conf() {
	cat > "$ROOTFS/etc/pkgmk.conf" <<-EOF
	# /etc/pkgmk.conf: how Platinum compiles (written by ./build)
	CFLAGS="$PLATINUM_CFLAGS"
	CXXFLAGS="$PLATINUM_CFLAGS"
	LDFLAGS="$PLATINUM_LDFLAGS"
	MAKEFLAGS="\${MAKEFLAGS:--j\$(nproc)}"
	PKGMK_SOURCE_DIR=/var/cache/platinum/sources
	PKGMK_SUMS_DIR=/var/lib/platinum/sums
	PKGMK_WORK_DIR=/var/tmp/pkgmk
	EOF
	mkdir -p "$ROOTFS/etc/platinum/use.d"
	if [ ! -f "$ROOTFS/etc/platinum/use" ]; then
		cat > "$ROOTFS/etc/platinum/use" <<-EOF
		# /etc/platinum/use: USE flags for every program. A word turns a feature
		# on, -word turns it off. One program's own flags go in
		# /etc/platinum/use.d/<program>. After changing them: platinum update
		USE="$PLATINUM_USE"
		EOF
	fi
	# per-program flags shipped with Platinum
	if [ -d "$REPO/system/etc/platinum/use.d" ]; then
		cp -n "$REPO"/system/etc/platinum/use.d/* "$ROOTFS/etc/platinum/use.d/" 2>/dev/null || true
	fi
}
