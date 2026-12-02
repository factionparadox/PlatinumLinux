# Putting CRUX and Platinum's ports onto a mounted root. Used by
# tools/install-crux and the VM test, so both run the same code. Sourced;
# needs say/die from lib/common.sh.
# shellcheck shell=bash

# CRUX 3.8 with its ready-built packages kept current (rebuilt every few
# days by a CRUX developer and linked from crux.nu's download page), so the
# compiler, LLVM, the graphics stack and Firefox don't have to be compiled.
CRUX_ISO_URL="https://crux.ninja/updated-iso/crux-3.8-updated"

# What gets compiled first: enough for Platinum to start
CRUX_BUILD="platinum-base platinum-busybox linux-cachyos platinum-theme"
# CD packages left out. CRUX's init and boot scripts (platinum-init takes
# their place); X drivers that would grab the screen or touchpad ahead of
# the right ones, and the "xorg" bundle that asks for them; boot loaders,
# mail, dial-up, network filesystems and disk tools this laptop has no use for
CRUX_SKIP="sysvinit rc
	xorg xorg-xf86-video-intel xorg-xf86-video-ati xorg-xf86-video-nouveau
	xorg-xf86-video-neomagic xorg-xf86-video-vesa xorg-xf86-video-dummy
	xorg-xf86-input-synaptics xorg-xf86-input-evdev
	grub2 grub2-efi syslinux dracut exim mutt fetchmail ppp nfs-utils rpcbind
	rpcsvc-proto reiserfsprogs jfsutils xfsprogs f2fs-tools mdadm lvm2 cdrkit
	openbox xterm bindutils bin86 dcron mlocate rdate sysklogd
	xorg-x11perf xorg-rendercheck xorg-xcompmgr xorg-xfontsel"

# crux_fetch_iso <cache-dir>: download (or reuse) the CD and check it
crux_fetch_iso() {
	local iso="$1/crux.iso" sum="$1/crux.sha256" want
	curl -fsL --retry 3 -o "$sum.new" "$CRUX_ISO_URL.sha256" && mv "$sum.new" "$sum"
	[ -s "$sum" ] || die "couldn't reach crux.ninja (is the network up?)"
	want="$(cut -d' ' -f1 "$sum")"
	if [ -f "$iso" ] && [ "$(sha256sum "$iso" | cut -d' ' -f1)" = "$want" ]; then return 0; fi
	say "Downloading CRUX 3.8 (2.5 GB)"
	rm -f "$iso"
	curl -fL --retry 5 --progress-bar -o "$iso" "$CRUX_ISO_URL.iso" || die "the download failed; run this again"
	[ "$(sha256sum "$iso" | cut -d' ' -f1)" = "$want" ] || { rm -f "$iso"; die "the CRUX download was damaged; run this again"; }
}

# crux_install_base <root> <iso>: every ready-built package on the CD
crux_install_base() {
	local r="$1" iso="$2" t p name n=0 total skip
	# shellcheck disable=SC2086
	skip=" $(echo $CRUX_SKIP) "
	# onto the new disk, not /tmp: it's 2.5 GB and /tmp is often memory
	t="$r/.crux-cd"
	mkdir -p "$t"
	say "Unpacking CRUX"
	bsdtar -xf "$iso" -C "$t" crux/core crux/opt crux/xorg tools
	mkdir -p "$t/pkgutils" "$r/var/lib/pkg"
	bsdtar -xf "$t"/tools/pkgutils#*.pkg.tar.* -C "$t/pkgutils" usr/bin/pkgadd
	[ -f "$r/var/lib/pkg/db" ] || : > "$r/var/lib/pkg/db"
	total="$(find "$t/crux" -name '*.pkg.tar.*' | wc -l)"
	say "Installing CRUX's ready-built packages"
	# filesystem first: it makes the folders everything else goes into
	for p in "$t"/crux/core/filesystem#* $(find "$t/crux" -name '*.pkg.tar.*' ! -name 'filesystem#*' | sort); do
		name="$(basename "$p")"; name="${name%%#*}"
		n=$((n + 1))
		case "$skip" in *" $name "*) continue ;; esac
		grep -qx "$name" "$r/var/lib/pkg/db" && continue
		printf '\r    %d of %d  %-40s' "$n" "$total" "$name"
		"$t/pkgutils/usr/bin/pkgadd" -r "$r" "$p" || die "couldn't install $name"
	done
	printf '\r    %-60s\n' "CRUX is unpacked."
	rm -r "$t"
}

# crux_march <root>: this CPU's name as the installed compiler knows it.
# (-march=native itself breaks some builds on chips with two kinds of core.)
crux_march() {
	local m
	m="$(chroot "$1" /usr/bin/gcc -march=native -E -v - </dev/null 2>&1 \
		| grep -o -- '-march=[a-z0-9_-]*' | grep -v '=native' | head -n1)"
	m="${m#-march=}"
	echo "${PLATINUM_MARCH:-${m:-x86-64-v3}}"
}

crux_mount() {
	local r="$1"
	mountpoint -q "$r/proc" || mount -t proc proc "$r/proc"
	mountpoint -q "$r/sys"  || mount --rbind /sys "$r/sys"
	mountpoint -q "$r/sys"  && mount --make-rslave "$r/sys"
	mountpoint -q "$r/dev"  || mount --rbind /dev "$r/dev"
	mountpoint -q "$r/dev"  && mount --make-rslave "$r/dev"
	cp -L /etc/resolv.conf "$r/etc/resolv.conf"
}

crux_umount() {
	local r="$1" m
	for m in dev sys proc; do
		mountpoint -q "$r/$m" && umount -R "$r/$m" 2>/dev/null
	done
	return 0
}

# in_crux <root> <command...>: run inside the new system
in_crux() {
	local r="$1"; shift
	chroot "$r" /usr/bin/env -i HOME=/root TERM="${TERM:-linux}" \
		PATH=/sbin:/usr/sbin:/bin:/usr/bin \
		${https_proxy:+https_proxy="$https_proxy" http_proxy="$https_proxy" HTTPS_PROXY="$https_proxy"} \
		${PLATINUM_CA:+CURL_CA_BUNDLE="$PLATINUM_CA" SSL_CERT_FILE="$PLATINUM_CA" GIT_SSL_CAINFO="$PLATINUM_CA"} \
		"$@"
}

# crux_build <root> <package-cache>: fetch the ports and compile what
# Platinum needs to start. Finished packages are kept in the cache, so
# running it again (or reinstalling later) only builds what's missing.
crux_build() {
	local r="$1" keep="$2" p d name todo=""
	if [ -z "${PLATINUM_NO_PORTS_SYNC:-}" ]; then
		say "Fetching CRUX's ports"
		in_crux "$r" ports -u >/dev/null || die "couldn't fetch the ports (is the network up?); run this again"
	fi
	crux_cache_in "$r" "$keep"
	say "Compiling the kernel and the desktop"
	for p in $CRUX_BUILD; do
		in_crux "$r" prt-get isinst "$p" >/dev/null 2>&1 || todo="$todo $p"
	done
	# shellcheck disable=SC2086
	[ -z "$todo" ] || in_crux "$r" prt-get depinst $todo 2>&1 | crux_progress "$r/var/log/platinum-install.log" || true
	crux_cache_out "$r" "$keep"
	for p in $CRUX_BUILD; do
		in_crux "$r" prt-get isinst "$p" >/dev/null 2>&1 \
			|| die "$p didn't build; the details are at the end of $r/var/log/platinum-install.log"
	done
}

# crux_finish <root> <package-cache>: sound, video and Intel's 3D driver.
# Platinum starts without them, so a failure here is reported, not fatal.
crux_finish() {
	local r="$1" keep="$2" ok=yes
	say "Compiling sound, video and the graphics driver (the long part; leave it running)"
	crux_cache_in "$r" "$keep"
	in_crux "$r" platinum finish 2>&1 | crux_progress "$r/var/log/platinum-install.log" || ok=no
	crux_cache_out "$r" "$keep"
	[ "$ok" = yes ]
}

# Packages built last time go back beside their ports, marked as current.
# Only CRUX's own ports are kept: a new version there means a new file
# name, while Platinum's ports change without one and are always rebuilt.
crux_cache_in() {
	local r="$1" keep="$2" p d name
	for p in "$keep"/*.pkg.tar.*; do
		[ -f "$p" ] || continue
		name="$(basename "$p")"; name="${name%%#*}"
		for d in "$r"/usr/ports/core/"$name" "$r"/usr/ports/opt/"$name" "$r"/usr/ports/xorg/"$name" "$r"/usr/ports/contrib/"$name"; do
			[ -d "$d" ] && [ ! -e "$d/$(basename "$p")" ] && cp "$p" "$d/" && touch "$d/$(basename "$p")"
		done
	done
	return 0
}

crux_cache_out() {
	local c
	for c in core opt xorg contrib; do
		find "$1/usr/ports/$c" -name '*.pkg.tar.*' -exec cp -u {} "$2/" \; 2>/dev/null || true
	done
}

# show one line per package instead of the compiler's output
crux_progress() {
	local log="$1" line
	while IFS= read -r line; do
		printf '%s\n' "$line" >> "$log"
		case "$line" in
			"=======> Building '"*"succeeded.") ;;
			"=======> Building '"*) line="${line#*\'}"; line="${line%\'*}"; line="${line##*/}"
				printf '    building %s\n' "${line%%#*}" ;;
			"=======> ERROR: Building"*) line="${line#*\'}"; line="${line%\'*}"; line="${line##*/}"
				printf '    FAILED   %s\n' "${line%%#*}" ;;
			"Still to do:"*|"Everything is built."*) printf '    %s\n' "$line" ;;
		esac
	done
}
