# Shared helpers for Platinum Linux build scripts. Sourced, not run.
# shellcheck shell=bash

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# shellcheck source=../build.conf
. "$REPO/build.conf"

ROOT="$WORK/root"          # the Gentoo build system
OUT="$REPO/out"
STAMPS="$WORK/stamps"

say()  { printf '\033[1m==> %s\033[0m\n' "$*"; }
warn() { printf '\033[1;33m!!  %s\033[0m\n' "$*" >&2; }
die()  { printf '\033[1;31mxx  %s\033[0m\n' "$*" >&2; exit 1; }
# confirm "Question?": one keypress, y goes ahead, anything else doesn't
# (keys pressed before the question, like a Return after the last one, are dropped)
confirm() {
	local k
	while read -rsn1 -t 0.05 _; do :; done
	read -rsn1 -p "$1 [y/N] " k; echo
	[ "$k" = y ] || [ "$k" = Y ]
}

need_root() { [ "$(id -u)" -eq 0 ] || die "run this as root (or use ./star, which asks for you)"; }

done_stamp() { [ -e "$STAMPS/$1" ]; }
mark_done()  { mkdir -p "$STAMPS"; touch "$STAMPS/$1"; }

# Mount what a chroot needs. Safe to call more than once.
mount_chroot() {
	local r="$1"
	mountpoint -q "$r/proc" || mount -t proc proc "$r/proc"
	mountpoint -q "$r/sys"  || mount --rbind /sys "$r/sys"
	mountpoint -q "$r/sys"  && mount --make-rslave "$r/sys"
	mountpoint -q "$r/dev"  || mount --rbind /dev "$r/dev"
	mountpoint -q "$r/dev"  && mount --make-rslave "$r/dev"
	mountpoint -q "$r/run"  || mount --bind /run "$r/run"
	mkdir -p "$r/platinum"
	mountpoint -q "$r/platinum" || mount --bind "$REPO" "$r/platinum"
	cp -L /etc/resolv.conf "$r/etc/resolv.conf"
}

umount_chroot() {
	local r="$1" m
	for m in var/tmp/portage platinum run dev sys proc; do
		mountpoint -q "$r/$m" && umount -R "$r/$m" 2>/dev/null || true
	done
}

# Run a command inside the build chroot with a clean environment.
in_chroot() {
	chroot "$ROOT" /usr/bin/env -i HOME=/root TERM="${TERM:-linux}" \
		PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin \
		/bin/bash -c "source /etc/profile; $*"
}

# -march=native breaks GCC's own build on hybrid Intel chips (P-cores and
# E-cores report different cache sizes, gcc bug 111768). Resolve native to
# the CPU's real name, e.g. -march=pantherlake, which is the same code
# without the cache-size details.
resolve_march() {
	local march
	march="$(in_chroot "gcc -march=native -E -v - </dev/null 2>&1" \
		| grep -o -- '-march=[a-z0-9_-]*' | grep -v '=native' | head -n1)"
	if [ -n "$march" ]; then
		sed -i "s/-march=native/$march/" "$ROOT/etc/portage/make.conf"
		say "Compiling for this CPU as $march"
	else
		warn "couldn't resolve -march=native; leaving it as is"
	fi
}
