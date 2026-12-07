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

words() { echo $1; }

stage_done()    { touch "$WORK/.stage-$1"; }
stage_is_done() { [ -e "$WORK/.stage-$1" ]; }

# steps inside a stage (one per program in the toolchain stages), so a
# stopped build carries on from the step it stopped at
step_done()    { mkdir -p "$WORK/.steps"; touch "$WORK/.steps/$1"; }
step_is_done() { [ -e "$WORK/.steps/$1" ]; }

# run_logged NAME command...: runs it with its output in $WORK/logs/NAME.log
# (and only the last lines on the screen if it fails)
run_logged() {
	local name=$1; shift
	mkdir -p "$WORK/logs"
	if "$@" > "$WORK/logs/$name.log" 2>&1; then
		return 0
	fi
	warn "$name failed. The end of its log ($WORK/logs/$name.log):"
	tail -n 30 "$WORK/logs/$name.log" >&2
	warn "Send me those lines. Running sudo ./build again carries on from $name."
	exit 1
}

# ---------------------------------------------------------------- chroot
mount_chroot() {
	local r=$1
	mkdir -p "$r"/{dev,proc,sys,run,tmp,platinum,var/cache/platinum/sources}
	mountpoint -q "$r/dev"      || mount --bind /dev "$r/dev"
	mountpoint -q "$r/dev/pts"  || mount -t devpts devpts "$r/dev/pts" -o gid=5,mode=620
	mountpoint -q "$r/proc"     || mount -t proc proc "$r/proc"
	mountpoint -q "$r/sys"      || mount -t sysfs sysfs "$r/sys"
	mountpoint -q "$r/run"      || mount -t tmpfs tmpfs "$r/run"
	if [ -h "$r/dev/shm" ]; then
		mkdir -p "$r$(realpath /dev/shm)"
	else
		mountpoint -q "$r/dev/shm" || mount -t tmpfs -o nosuid,nodev tmpfs "$r/dev/shm"
	fi
	mountpoint -q "$r/platinum" || mount --bind "$REPO" "$r/platinum"
	mountpoint -q "$r/var/cache/platinum/sources" || mount --bind "$WORK/sources" "$r/var/cache/platinum/sources"
	[ -d "$r/etc" ] && cp -L /etc/resolv.conf "$r/etc/resolv.conf" 2>/dev/null || true
}

umount_chroot() {
	local r=$1 m
	for m in var/cache/platinum/sources platinum run sys proc dev/shm dev/pts dev; do
		mountpoint -q "$r/$m" 2>/dev/null && umount -l "$r/$m"
	done
	return 0
}

# in_chroot "commands": a bash snippet inside the image
in_chroot() {
	local env=() v
	for v in http_proxy https_proxy no_proxy HTTP_PROXY HTTPS_PROXY NO_PROXY; do
		[ -n "${!v:-}" ] && env+=("$v=${!v}")
	done
	chroot "$ROOTFS" /usr/bin/env -i HOME=/root TERM="${TERM:-linux}" \
		PATH=/usr/bin:/usr/sbin LANG=C LC_ALL=C PLATINUM=/platinum \
		MAKEFLAGS="-j$(nproc)" TESTSUITEFLAGS="-j$(nproc)" "${env[@]}" \
		/bin/bash -c "$1"
}

# ---------------------------------------------------------------- sources
# fetch URL [NAME]: into $WORK/sources (kept between builds), unless it's
# there already
fetch() {
	local url=$1 name=${2:-${1##*/}} f
	f="$WORK/sources/$name"
	[ -s "$f" ] && return 0
	info "downloading $name"
	curl -fsSL --retry 3 --connect-timeout 30 -o "$f.part" "$url" || { rm -f "$f.part"; die "couldn't download $url"; }
	mv "$f.part" "$f"
}

# check_sum FILE SUM: md5 (32 hex) or sha256 (64 hex)
check_sum() {
	local f=$1 sum=$2 got
	case ${#sum} in
		32) got=$(md5sum "$f" | cut -d' ' -f1) ;;
		64) got=$(sha256sum "$f" | cut -d' ' -f1) ;;
		*)  die "bad checksum for $f: $sum" ;;
	esac
	[ "$got" = "$sum" ] && return 0
	rm -f "$f"
	die "$(basename "$f") didn't match its checksum (deleted it; run sudo ./build again to download it afresh)"
}
