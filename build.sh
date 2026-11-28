#!/usr/bin/env bash
# Platinum Linux builder.
#
#   ./build.sh            run every stage that hasn't finished yet
#   ./build.sh <stage>    re-run one stage (and nothing else)
#   ./build.sh list       show the stages and which are done
# Run as root; ./star build does this for you.
#
# Stages: stage3 portage world kernel image live
set -euo pipefail
. "$(dirname "$0")/lib/common.sh"

STAGE_LIST="stage3 portage world kernel image live"

# Files each stage is built from. If git pull changes one, that stage and
# every stage after it run again on the next build.
watch() {
	case "$1" in
		kernel) echo "kernel initramfs stages/kernel.sh" ;;
		image)  echo "rootfs wm menu lock theme portage/sets stages/image.sh" ;;
		live)   echo "theme/boot stages/live.sh" ;;
	esac
}
stale() {
	local w
	w="$(watch "$1")"; [ -n "$w" ] || return 1
	# shellcheck disable=SC2086
	[ -n "$(cd "$REPO" && find $w -newer "$STAMPS/$1" -print -quit 2>/dev/null)" ]
}

usage() { sed -n '2,10p' "$0" | sed 's/^# \{0,1\}//'; exit 1; }

run_stage() {
	local s="$1"
	say "Stage: $s"
	# shellcheck source=/dev/null
	. "$REPO/stages/$s.sh"
	"stage_$s"
	mark_done "$s"
	say "Stage $s finished"
}

need_root
mkdir -p "$WORK" "$OUT"
trap 'umount_chroot "$ROOT"' EXIT

case "${1:-all}" in
	all)
		redo=no
		for s in $STAGE_LIST; do
			if done_stamp "$s" && [ "$redo" = no ] && ! stale "$s"; then
				say "Stage $s already done, skipping"
			else
				done_stamp "$s" && say "Stage $s has changes, building it again"
				run_stage "$s"; redo=yes
			fi
		done
		say "All done. Image and kernel are in $OUT. Install with: ./star install"
		;;
	list)
		for s in $STAGE_LIST; do
			if done_stamp "$s"; then echo "  [done] $s"; else echo "  [    ] $s"; fi
		done
		;;
	-h|--help|help) usage ;;
	*)
		case " $STAGE_LIST " in *" $1 "*) run_stage "$1" ;; *) usage ;; esac
		;;
esac
