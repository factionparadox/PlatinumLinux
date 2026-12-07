# build.d/lib.sh: helpers shared by the build stages.

if [ -t 1 ]; then BOLD=$'\033[1m'; RED=$'\033[31m'; DIM=$'\033[2m'; OFF=$'\033[0m'
else BOLD=""; RED=""; DIM=""; OFF=""; fi

msg()  { printf '%s==>%s %s\n' "$BOLD" "$OFF" "$*"; }
info() { printf '    %s%s%s\n' "$DIM" "$*" "$OFF"; }
warn() { printf '%s!!%s  %s\n' "$RED" "$OFF" "$*" >&2; }
die()  { warn "$*"; exit 1; }

# ask "question": one keypress, y or n, no Return
ask() {
	local k
	while :; do
		printf '%s [y/n] ' "$1"
		read -r -n1 -s k
		case $k in
			y|Y) echo y; return 0 ;;
			n|N) echo n; return 1 ;;
		esac
	done
}

need() {
	local t missing=()
	for t in "$@"; do command -v "$t" >/dev/null 2>&1 || missing+=("$t"); done
	[ ${#missing[@]} -eq 0 ] || die "this computer is missing: ${missing[*]}"
}

words() { echo $1; }

stage_done()    { touch "$WORK/.stage-$1"; }
stage_is_done() { [ -e "$WORK/.stage-$1" ]; }

# ---------------------------------------------------------------- chroot
mount_chroot() {
	local r=$1
	mkdir -p "$r"/{dev,proc,sys,run,tmp,platinum}
	mountpoint -q "$r/dev"      || mount --bind /dev "$r/dev"
	mountpoint -q "$r/dev/pts"  || mount -t devpts devpts "$r/dev/pts" -o gid=5,mode=620
	mountpoint -q "$r/proc"     || mount -t proc proc "$r/proc"
	mountpoint -q "$r/sys"      || mount -t sysfs sysfs "$r/sys"
	mountpoint -q "$r/run"      || mount -t tmpfs tmpfs "$r/run"
	mountpoint -q "$r/platinum" || mount --bind "$REPO" "$r/platinum"
	cp -L /etc/resolv.conf "$r/etc/resolv.conf" 2>/dev/null || true
}

umount_chroot() {
	local r=$1 m
	for m in platinum run sys proc dev/pts dev; do
		mountpoint -q "$r/$m" && umount -l "$r/$m"
	done
	return 0
}

# in_chroot "commands": a bash snippet inside the image
in_chroot() {
	local env=() v
	for v in http_proxy https_proxy no_proxy HTTP_PROXY HTTPS_PROXY NO_PROXY MAKEFLAGS; do
		[ -n "${!v:-}" ] && env+=("$v=${!v}")
	done
	chroot "$ROOTFS" env -i HOME=/root TERM="${TERM:-linux}" \
		PATH=/usr/bin:/usr/sbin LANG=C LC_ALL=C PLATINUM=/platinum "${env[@]}" \
		/usr/bin/bash -c "$1"
}

# install_halves SUFFIX...: NuTyX splits some packages (gtk3 is the
# programs, gtk3.lib the library, gtk3.devel the headers) and one half
# doesn't always ask for the other. Installs the named halves of
# everything already installed, until nothing new turns up.
install_halves() {
	in_chroot '
		while :; do
			todo=""
			for d in /var/lib/pkg/DB/*; do
				n=${d##*/}
				case $n in *.*) continue ;; esac
				for h in '"$*"'; do
					[ -d "$d.$h" ] && continue
					grep -qs "^@$n\.$h\.cards-" /var/lib/pkg/depot/*/.REPO && todo="$todo $n.$h"
				done
			done
			[ -n "$todo" ] || break
			cards install $todo || exit 1
		done
	'
}

# NuTyX's server sometimes publishes a new package list (.REPO) without
# refreshing the compressed copy (.REPO.zst) that cards downloads, and then
# cards asks for package files that are already gone. After a cards sync,
# take the plain list for any collection where it's the newer of the two.
fresh_index() {
	local d c base plain packed
	for d in "$ROOTFS"/var/lib/pkg/depot/*/; do
		c=$(basename "$d")
		[ -f "$d.REPO" ] || continue
		base="$NUTYX_URL/nutyx/x86_64/$c"
		plain=$(curl -fsSI "$base/.REPO" 2>/dev/null | sed -n 's/^[Ll]ast-[Mm]odified: *//p' | tr -d '\r')
		packed=$(curl -fsSI "$base/.REPO.zst" 2>/dev/null | sed -n 's/^[Ll]ast-[Mm]odified: *//p' | tr -d '\r')
		[ -n "$plain" ] && [ -n "$packed" ] || continue
		plain=$(date -d "$plain" +%s 2>/dev/null) || continue
		packed=$(date -d "$packed" +%s 2>/dev/null) || continue
		[ "$plain" -gt $((packed + 300)) ] || continue
		curl -fsSL "$base/.REPO" -o "$d.REPO.new" || { rm -f "$d.REPO.new"; continue; }
		# every package in a finished list carries a signature line (I...)
		if awk '/^@/ { if (p && !s) bad++; p = 1; s = 0 } /^I/ { s = 1 }
		        END { if (p && !s) bad++; exit bad ? 1 : 0 }' "$d.REPO.new"; then
			info "NuTyX's $c package list is newer than its compressed copy; using it"
			mv "$d.REPO.new" "$d.REPO"
		else
			rm -f "$d.REPO.new"
			die "NuTyX is part-way through publishing an update to its '$c' packages (new ones aren't signed yet), so some downloads would fail. Nothing is wrong here: wait a few hours and run sudo ./build again; it carries on from this step."
		fi
	done
}
