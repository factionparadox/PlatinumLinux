# Stage: compile the system and the Platinum package set from source.
# Big binaries come prebuilt: firefox-bin and rust-bin. LLVM/Clang aren't needed.
# shellcheck shell=bash

# Build st's config.h from the real source, so it always matches the version.
make_st_config() {
	local best ebuild pv cfg work
	best="$(in_chroot "portageq best_visible / x11-terms/st")"
	[ -n "$best" ] || die "no visible x11-terms/st"
	pv="${best#x11-terms/}"
	ebuild="/var/db/repos/gentoo/x11-terms/st/$pv.ebuild"
	say "Generating the Platinum config for $pv"
	in_chroot "ebuild $ebuild clean unpack >/dev/null"
	work="$(echo "$ROOT"/var/tmp/portage/x11-terms/"$pv"/work/*/config.def.h)"
	[ -f "$work" ] || die "could not unpack st source"
	cfg="$ROOT/etc/portage/savedconfig/x11-terms/$pv"
	mkdir -p "$(dirname "$cfg")"
	"$REPO/theme/st-platinum.sh" "$work" > "$cfg"
	in_chroot "ebuild $ebuild clean >/dev/null"
}

# Every installed package needs a binary package, so the image can be
# assembled from them without compiling anything twice.
fill_binpkgs() {
	local p cat pv
	say "Making binary packages for anything that doesn't have one yet"
	for p in "$ROOT"/var/db/pkg/*/*; do
		[ -d "$p" ] || continue
		cat="$(basename "$(dirname "$p")")"
		pv="$(basename "$p")"
		# gpkg layout is binpkgs/<cat>/<name>/<pv>-<build>.gpkg.tar
		if ! compgen -G "$ROOT/var/cache/binpkgs/$cat/*/$pv-[0-9]*.gpkg.tar" >/dev/null \
		   && ! compgen -G "$ROOT/var/cache/binpkgs/$cat/$pv.tbz2" >/dev/null; then
			in_chroot "quickpkg --include-config=y =$cat/$pv >/dev/null" \
				|| warn "quickpkg failed for $cat/$pv"
		fi
	done
}

stage_world() {
	mount_chroot "$ROOT"
	resolve_march

	# compile in RAM: faster, and spares the SSD (32 GB RAM leaves plenty)
	mkdir -p "$ROOT/var/tmp/portage"
	mountpoint -q "$ROOT/var/tmp/portage" \
		|| mount -t tmpfs -o size=16G,uid=250,gid=250,mode=775 tmpfs "$ROOT/var/tmp/portage"

	# Mesa's Intel driver needs LLVM and Clang to build its shader compiler.
	# They're huge, so take Gentoo's signed prebuilt packages for them.
	say "Fetching prebuilt LLVM and Clang (Gentoo binary packages)"
	in_chroot "emerge --oneshot --getbinpkg=y --usepkg=y llvm-core/llvm:22 llvm-core/clang:22 llvm-runtimes/libclc" \
		|| warn "couldn't fetch them all prebuilt; Portage will compile what's missing"

	say "Rebuilding the base system with Platinum's settings"
	in_chroot "emerge --update --deep --newuse --keep-going @world"

	make_st_config

	say "Building the Platinum package set (this is the long one)"
	in_chroot "emerge --update --deep --newuse --keep-going @platinum"

	say "Cleaning out anything no longer needed"
	in_chroot "emerge --depclean -q" || warn "depclean reported problems; carrying on"

	fill_binpkgs
	umount "$ROOT/var/tmp/portage" 2>/dev/null || true
}
