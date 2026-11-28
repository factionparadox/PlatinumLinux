# Stage: configure Portage inside the build system and fetch the package tree.
# shellcheck shell=bash

stage_portage() {
	local jobs
	[ -d "$ROOT/etc/portage" ] || die "no build system yet; run: sudo ./build.sh stage3"
	mount_chroot "$ROOT"

	say "Installing Platinum's Portage configuration"
	# one compile job per thread, but no more than RAM allows (~2 GB a job)
	local ram_gb
	ram_gb=$(( $(awk '/MemTotal/ {print $2}' /proc/meminfo) / 1024 / 1024 ))
	jobs="$(nproc)"
	[ $(( ram_gb / 2 )) -lt "$jobs" ] && jobs=$(( ram_gb / 2 ))
	[ "$jobs" -ge 1 ] || jobs=1
	say "This machine: $(nproc) threads, ${ram_gb} GB RAM -> $jobs compile jobs"
	grep -q 'Ultra 5 325' /proc/cpuinfo \
		|| warn "Not the Core Ultra 5 325: -march=native will tune for $(sed -n 's/^model name\t: //p' /proc/cpuinfo | head -n1) instead"
	cp "$REPO/portage/make.conf" "$ROOT/etc/portage/make.conf"
	printf 'MAKEOPTS="-j%s -l%s"\n' "$jobs" "$jobs" >> "$ROOT/etc/portage/make.conf"
	for d in package.use package.accept_keywords package.mask package.license sets repos.conf; do
		mkdir -p "$ROOT/etc/portage/$d"
		cp "$REPO/portage/$d/"* "$ROOT/etc/portage/$d/"
	done
	# the stage3 ships a gentoo.conf in repos.conf; keep it, ours sits beside it
	[ -e "$ROOT/etc/portage/repos.conf/gentoo.conf" ] || \
		cp "$ROOT/usr/share/portage/config/repos.conf" "$ROOT/etc/portage/repos.conf/gentoo.conf"

	# Gentoo's official binary packages, built for x86-64-v3 (AVX2, which this
	# CPU has). Only used for LLVM and Clang, which Mesa's Intel driver needs.
	mkdir -p "$ROOT/etc/portage/binrepos.conf"
	cat > "$ROOT/etc/portage/binrepos.conf/gentoobinhost.conf" <<-EOF
		[gentoobinhost]
		priority = 1
		sync-uri = https://distfiles.gentoo.org/releases/amd64/binpackages/23.0/x86-64-v3/
	EOF

	resolve_march

	say "Fetching the Gentoo package tree (signed snapshot)"
	in_chroot "emerge-webrsync -q"

	say "Selecting the plain OpenRC profile"
	in_chroot "eselect profile set default/linux/amd64/23.0"

	say "Locale and timezone for the build system"
	echo "$LOCALE UTF-8" > "$ROOT/etc/locale.gen"
	echo "C.UTF-8 UTF-8" >> "$ROOT/etc/locale.gen"
	in_chroot "locale-gen -q && eselect locale set $LOCALE >/dev/null"
	ln -sf "/usr/share/zoneinfo/$TIMEZONE" "$ROOT/etc/localtime"

	say "Detecting this CPU's instruction sets"
	in_chroot "emerge --oneshot --noreplace app-portage/cpuid2cpuflags"
	local flags
	flags="$(in_chroot cpuid2cpuflags)"
	flags="${flags#\*/\* }"   # newer versions print the */* prefix themselves
	echo "*/* $flags" > "$ROOT/etc/portage/package.use/00cpu-flags"
	cat "$ROOT/etc/portage/package.use/00cpu-flags"

	say "Checking the whole package plan before compiling anything"
	if ! in_chroot "emerge --pretend --update --deep --newuse @world @platinum >/tmp/plan.txt 2>&1"; then
		cat "$ROOT/tmp/plan.txt"
		die "Portage can't resolve the package plan (see above). Send this to be fixed, then re-run: ./star build"
	fi
	say "$(grep -c '^\[' "$ROOT/tmp/plan.txt" || true) packages to build"
}
