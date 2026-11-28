#!/usr/bin/env bash
# star - Platinum Linux's package manager (Portage underneath, easy words on top).
#
#   star build             build everything that isn't built yet
#   star update            refresh packages, rebuild what changed, remake the image
#   star ora               same as update, with feeling
#   star add <package>     add a package to Platinum and build it
#   star remove <package>  take a package out of Platinum
#   star search <word>     find packages
#   star info <package>    what a package is and which options it would build with
#   star list              packages Platinum adds on top of the base system
#   star image             remake the sealed image and live USB from what's built
#   star install           put the latest image on this laptop (spare A/B slot)
#   star clean             remove packages nothing needs any more
#   star status            which build stages are done
#
# Packages can be short names ("htop") or full ones ("sys-process/htop").
set -euo pipefail
cd "$(dirname "$(readlink -f "$0")")"

if [ "$(id -u)" -ne 0 ]; then exec sudo "$0" "$@"; fi
. lib/common.sh

SET="$REPO/portage/sets/platinum"

help() { sed -n '2,17p' "$0" | sed 's/^# \{0,1\}//'; }

need_built() {
	done_stamp world || die "nothing built yet; run: star build"
	mount_chroot "$ROOT"
	trap 'umount_chroot "$ROOT"' EXIT
}

# turn "htop" into "sys-process/htop" using the package tree
full_name() {
	local p="$1" hits
	case "$p" in */*) echo "$p"; return ;; esac
	hits="$(in_chroot "ls -d /var/db/repos/*/*/$p 2>/dev/null" | awk -F/ '{print $(NF-1)"/"$NF}' | sort -u)"
	case "$(echo "$hits" | grep -c .)" in
		0) die "no package called $p (try: star search $p)" ;;
		1) echo "$hits" ;;
		*) die "$p is ambiguous, pick one: $(echo "$hits" | paste -sd' ')" ;;
	esac
}

remake_image() {
	"$REPO/build.sh" image
	"$REPO/build.sh" live
	say "New image ready. Put it on the laptop with: star install"
}

update() {
	need_built
	say "Refreshing the package tree"
	in_chroot "emerge-webrsync -q"
	say "Rebuilding whatever changed"
	in_chroot "emerge --update --deep --newuse @world @platinum"
	in_chroot "emerge --depclean -q" || warn "depclean reported problems; carrying on"
	. "$REPO/stages/world.sh"
	fill_binpkgs
	umount_chroot "$ROOT"; trap - EXIT
	remake_image
}

cmd="${1:-help}"; shift || true
case "$cmd" in
	build)
		exec "$REPO/build.sh" ;;
	update|upgrade)
		update ;;
	ora)
		printf '\033[1;35m'
		echo "ORA ORA ORA ORA ORA ORA ORA ORA ORA ORA ORA ORA ORA ORA ORA ORA!"
		printf '\033[0m'
		update
		say "Yare yare daze."
		;;
	add)
		[ $# -ge 1 ] || die "usage: star add <package>"
		need_built
		for p in "$@"; do
			full="$(full_name "$p")"
			if grep -qx "$full" "$SET"; then
				say "$full is already in Platinum"
			else
				in_chroot "emerge --update $full"
				printf '%s\n' "$full" >> "$SET"
				say "Added $full"
			fi
		done
		umount_chroot "$ROOT"; trap - EXIT
		remake_image
		;;
	remove|rm)
		[ $# -ge 1 ] || die "usage: star remove <package>"
		need_built
		for p in "$@"; do
			full="$(full_name "$p")"
			grep -qx "$full" "$SET" || die "$full isn't one of Platinum's packages (see: star list)"
			sed -i "\\|^$full\$|d" "$SET"
			say "Removed $full"
		done
		in_chroot "emerge --depclean -q" || true
		umount_chroot "$ROOT"; trap - EXIT
		remake_image
		;;
	search|find)
		[ $# -ge 1 ] || die "usage: star search <word>"
		need_built
		in_chroot "emerge --search --quiet '$1'" ;;
	info)
		[ $# -ge 1 ] || die "usage: star info <package>"
		need_built
		full="$(full_name "$1")"
		in_chroot "emerge --search --quiet '%^$full\$' ; emerge --pretend --verbose --nodeps $full" ;;
	list)
		grep -v '^#' "$SET" | grep . | sort ;;
	image)
		remake_image ;;
	install)
		exec "$REPO/install.sh" ;;
	clean)
		need_built
		in_chroot "emerge --depclean" ;;
	status)
		exec "$REPO/build.sh" list ;;
	help|-h|--help)
		help ;;
	*)
		warn "star doesn't know '$cmd'"; help; exit 1 ;;
esac
