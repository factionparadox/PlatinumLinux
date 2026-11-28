# Stage: fetch and verify the Gentoo OpenRC stage3, unpack the build system.
# shellcheck shell=bash

stage_stage3() {
	local base="$MIRROR/releases/amd64/autobuilds" latest tarball dl="$WORK/download"
	mkdir -p "$dl"

	for t in curl gpg xz tar sha512sum; do
		command -v "$t" >/dev/null || die "missing $t on this machine (install it and re-run)"
	done

	latest="$(curl -fsSL "$base/latest-stage3-amd64-openrc.txt" \
		| awk '/^[0-9].*stage3-amd64-openrc-.*\.tar\.xz/ {print $1; exit}')"
	[ -n "$latest" ] || die "could not find the latest stage3 name"
	tarball="$(basename "$latest")"

	if [ ! -s "$dl/$tarball" ]; then
		say "Downloading $tarball (about 280 MB)"
		curl -fL --retry 5 -C - -o "$dl/$tarball.part" "$base/$latest"
		mv "$dl/$tarball.part" "$dl/$tarball"
	fi
	curl -fsSL -o "$dl/$tarball.DIGESTS" "$base/$latest.DIGESTS"
	curl -fsSL -o "$dl/$tarball.asc" "$base/$latest.asc"

	say "Verifying the Gentoo release signature"
	export GNUPGHOME="$WORK/gnupg"
	mkdir -p "$GNUPGHOME"; chmod 700 "$GNUPGHOME"
	gpg -q --auto-key-locate=clear,nodefault,wkd --locate-key releng@gentoo.org >/dev/null
	gpg -q --verify "$dl/$tarball.asc" "$dl/$tarball" \
		|| die "stage3 signature check failed"
	(cd "$dl" && grep -A1 -i 'SHA512 HASH' "$tarball.DIGESTS" \
		| grep " $tarball\$" | sha512sum -c -) || die "stage3 checksum failed"

	say "Unpacking into $ROOT"
	umount_chroot "$ROOT"
	# never delete through a bind mount (that would reach the real /dev or this repo)
	if grep -q " $ROOT/" /proc/mounts; then
		die "something is still mounted under $ROOT; reboot or unmount it, then re-run"
	fi
	rm -rf "$ROOT"
	mkdir -p "$ROOT"
	tar xpf "$dl/$tarball" --xattrs-include='*.*' --numeric-owner -C "$ROOT"
}
