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
#   star stop [--install]  Time Stop: recompile everything from scratch (kernel
#                          too), make a new image, record it and commit the record
#                          to the repo. --install also puts it on the laptop.
#   star records           list the before/after records Time Stop has made
#   star backup            upload the current image to your private backups repo
#
# Packages can be short names ("htop") or full ones ("sys-process/htop").
set -euo pipefail
cd "$(dirname "$(readlink -f "$0")")"

# Platinum uses doas; on other Linux systems (like the one you build on) fall back to sudo
if [ "$(id -u)" -ne 0 ]; then
	if command -v doas >/dev/null; then exec doas "$0" "$@"; else exec sudo "$0" "$@"; fi
fi
CALLER="${DOAS_USER:-${SUDO_USER:-}}"
. lib/common.sh

SET="$REPO/portage/sets/platinum"

help() { sed -n '2,22p' "$0" | sed 's/^# \{0,1\}//'; }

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

RECORDS="$WORK/records"

# Snapshot of the build: every package and version, Platinum's list, the
# repo commit, the kernel config and the image version.
record() {
	local dir="$RECORDS/$1"
	mkdir -p "$dir"
	(cd "$ROOT/var/db/pkg" && ls -d */* 2>/dev/null) > "$dir/packages.txt"
	cp "$SET" "$dir/platinum-set.txt"
	cp "$REPO/build.conf" "$dir/build.conf"
	git -C "$REPO" rev-parse --short HEAD > "$dir/commit.txt" 2>/dev/null || true
	cp "$OUT/kernel.config" "$dir/kernel.config" 2>/dev/null || true
	cp "$OUT/VERSION" "$dir/image-version.txt" 2>/dev/null || true
	echo "$dir"
}

refresh_packages() {
	say "Refreshing the package tree"
	# explicit returns: errexit is off when this runs inside "if ! ..."
	in_chroot "emerge-webrsync -q" || return 1
	say "Rebuilding whatever changed"
	in_chroot "emerge --update --deep --newuse @world @platinum" || return 1
	in_chroot "emerge --depclean -q" || warn "depclean reported problems; carrying on"
	. "$REPO/stages/world.sh"
	fill_binpkgs
}

update() {
	need_built
	refresh_packages
	umount_chroot "$ROOT"; trap - EXIT
	remake_image
}

# run git as the person who called doas/sudo, so the repo doesn't fill with root files
as_user() {
	if [ -n "$CALLER" ]; then runuser -u "$CALLER" -- "$@"; else "$@"; fi
}

recompile_everything() {
	say "Refreshing the package tree"
	in_chroot "emerge-webrsync -q" || return 1
	say "Recompiling every package from source (this takes hours)"
	in_chroot "emerge --emptytree --usepkg=n @world @platinum" || return 1
	in_chroot "emerge --depclean -q" || warn "depclean reported problems; carrying on"
	. "$REPO/stages/world.sh"
	fill_binpkgs
}

time_stop() {
	local stamp pre post install=no
	[ "${1:-}" = "--install" ] && install=yes
	need_built
	stamp="$(date +%Y%m%d-%H%M%S)"

	printf '\033[1;33m'
	echo "ZA WARUDO!  Toki wo tomare!"
	printf '\033[0m'
	say "Time has stopped. Recording the world as it is."
	pre="$(record "$stamp-before")"

	if ! recompile_everything; then
		umount_chroot "$ROOT"; trap - EXIT
		warn "The update failed. Time resumes; your image and laptop are untouched."
		warn "The before-record is in $pre"
		exit 1
	fi
	umount_chroot "$ROOT"; trap - EXIT
	say "Recompiling the kernel"
	"$REPO/build.sh" kernel
	remake_image
	post="$(record "$stamp-after")"

	# commit the new build's record to the repo, so every image has a history
	local dest="$REPO/records/$stamp"
	mkdir -p "$dest"
	cp "$post"/* "$dest/"
	diff "$pre/packages.txt" "$post/packages.txt" > "$dest/changes.diff" || true
	[ -n "$CALLER" ] && chown -R "$CALLER:" "$REPO/records"
	local ident=()
	as_user git -C "$REPO" config user.name >/dev/null || ident=(-c user.name=star -c user.email=star@platinum.local)
	as_user git -C "$REPO" add records
	as_user git -C "$REPO" "${ident[@]}" commit -q -m "Time Stop $stamp: image $(cat "$OUT/VERSION")" \
		&& say "Committed the build record: records/$stamp (push when you like)" \
		|| warn "Couldn't commit the record; it's saved in records/$stamp"

	say "What changed while time was stopped:"
	diff "$pre/packages.txt" "$post/packages.txt" \
		| sed -n 's/^< /  - /p; s/^> /  + /p' || true
	[ -n "$(diff "$pre/packages.txt" "$post/packages.txt")" ] || echo "  nothing; already up to date"

	if [ "$install" = yes ]; then
		"$REPO/install.sh"
	else
		say "Put it on the laptop with: star install"
	fi
	printf '\033[1;33m'
	echo "Toki wa ugoki dasu. Time moves again."
	printf '\033[0m'
}

backup() {
	local version tag dir notes files
	[ -s "$OUT/platinum-root.erofs" ] && [ -s "$OUT/platinum.efi" ] || die "no image yet; run: star build"
	command -v gh >/dev/null || die "needs the GitHub CLI: sudo apt install gh, then: gh auth login"
	command -v zstd >/dev/null || die "needs zstd: sudo apt install zstd"
	[ -n "$CALLER" ] || die "run star as your normal user (it asks for root itself)"
	as_user gh auth status >/dev/null 2>&1 || die "log in to GitHub first: gh auth login"

	# never upload to a public repo: the image holds your password hash
	if [ "$(as_user gh api "repos/$BACKUP_REPO" --jq .private 2>/dev/null)" != "true" ]; then
		die "$BACKUP_REPO doesn't exist or isn't private. Create it on GitHub as Private, tick 'Add a README', then retry."
	fi

	version="$(cat "$OUT/VERSION" 2>/dev/null || date -u +%Y-%m-%dT%H:%MZ)"
	tag="platinum-$(echo "$version" | tr -d ':' )"
	dir="$WORK/backup/$tag"
	rm -rf "$dir"; mkdir -p "$dir"

	say "Packing $tag"
	cp "$OUT/platinum.efi" "$OUT/kernel.config" "$OUT/VERSION" "$dir/" 2>/dev/null || true
	# GitHub release files max out at 2 GB, so split anything bigger
	split -b 1900M -d -a 2 "$OUT/platinum-root.erofs" "$dir/platinum-root.erofs.part"
	if [ -s "$OUT/platinum-live.img" ]; then
		zstd -q -T0 -10 "$OUT/platinum-live.img" -o "$dir/platinum-live.img.zst"
		split -b 1900M -d -a 2 "$dir/platinum-live.img.zst" "$dir/platinum-live.img.zst.part"
		rm "$dir/platinum-live.img.zst"
	fi
	(cd "$dir" && sha256sum ./* > SHA256SUMS)
	chown -R "$CALLER:" "$dir"

	notes="$dir/NOTES.md"
	cat > "$notes" <<-EOF
		Platinum Linux image backup, built $version from commit $(git -C "$REPO" rev-parse --short HEAD 2>/dev/null).

		Private: this image contains your account and password hash.
		Compiled for the Framework 13 Pro's CPU only.

		Restore:
		    cat platinum-root.erofs.part* > platinum-root.erofs
		    cat platinum-live.img.zst.part* | zstd -d > platinum-live.img
		    sha256sum -c SHA256SUMS   (checks the parts)
	EOF
	chown "$CALLER:" "$notes"

	say "Uploading to $BACKUP_REPO (this takes a while)"
	mapfile -t files < <(find "$dir" -type f ! -name NOTES.md | sort)
	as_user gh release create "$tag" --repo "$BACKUP_REPO" --title "Platinum $version" \
		--notes-file "$notes" "${files[@]}"
	say "Backed up: https://github.com/$BACKUP_REPO/releases/tag/$tag"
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
	stop|time-stop|za-warudo|the-world)
		time_stop "$@" ;;
	backup)
		backup ;;
	records)
		ls -1 "$RECORDS" 2>/dev/null || echo "No records yet; they're made by: star stop" ;;
	help|-h|--help)
		help ;;
	*)
		warn "star doesn't know '$cmd'"; help; exit 1 ;;
esac
