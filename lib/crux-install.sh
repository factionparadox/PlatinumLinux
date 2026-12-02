# Putting CRUX and Platinum's ports onto a mounted root. Used by
# tools/install-crux and the VM test, so both run the same code. Sourced;
# needs say/die from lib/common.sh.
# shellcheck shell=bash

CRUX_ISO_URL="https://ftp.spline.inf.fu-berlin.de/pub/crux/crux-3.8/iso/crux-3.8.iso"
CRUX_ISO_SHA256="8eebf2a58114def46b78fe4fb2afb3175d9becd583699ed2b5e9e2660521e31f"

# What gets compiled on top of CRUX's ready-built packages. prt-get works
# out the order and pulls in whatever each one needs.
CRUX_BUILD="platinum-base platinum-busybox linux-cachyos platinum-theme
	pipewire wireplumber alsa-utils alsa-ucm-conf sof-bin mpv fastfetch
	intel-media-driver"
# Ready-built packages from the CD that are too old for this laptop, rebuilt
# from today's ports (the rest can follow later with "platinum update")
CRUX_REFRESH="linux-firmware firefox-bin"
# CRUX's own init and its boot scripts: platinum-init takes their place
CRUX_SKIP="sysvinit rc"

# crux_fetch_iso <cache-dir>: download (resuming) and check the CRUX CD
crux_fetch_iso() {
	local iso="$1/crux-3.8.iso"
	if [ -f "$iso" ] && echo "$CRUX_ISO_SHA256  $iso" | sha256sum -c --quiet 2>/dev/null; then return 0; fi
	say "Downloading CRUX 3.8 (1.7 GB)"
	curl -fL -C - --retry 5 --progress-bar -o "$iso" "$CRUX_ISO_URL" || die "the download failed; run this again to carry on"
	echo "$CRUX_ISO_SHA256  $iso" | sha256sum -c --quiet || { rm -f "$iso"; die "the CRUX download was damaged; run this again"; }
}

# crux_install_base <root> <iso>: every ready-built package on the CD
crux_install_base() {
	local r="$1" iso="$2" t p name n=0 total
	t="$(mktemp -d)"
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
		case " $CRUX_SKIP " in *" $name "*) continue ;; esac
		grep -qx "$name" "$r/var/lib/pkg/db" && continue
		printf '\r    %d of %d  %-40s' "$n" "$total" "$name"
		"$t/pkgutils/usr/bin/pkgadd" -r "$r" "$p" || die "couldn't install $name"
	done
	printf '\r    %d packages installed%-40s\n' "$total" ""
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
		${PLATINUM_CA:+CURL_CA_BUNDLE="$PLATINUM_CA" SSL_CERT_FILE="$PLATINUM_CA"} \
		"$@"
}

# crux_build <root> <package-cache>: fetch the ports and compile Platinum.
# Finished packages are kept in the cache, so running it again (or
# reinstalling later) only builds what's missing.
crux_build() {
	local r="$1" keep="$2" p d
	if [ -z "${PLATINUM_NO_PORTS_SYNC:-}" ]; then
		say "Fetching CRUX's ports"
		in_crux "$r" ports -u >/dev/null || die "couldn't fetch the ports (is the network up?); run this again"
	fi
	# packages built last time go back beside their ports
	for p in "$keep"/*.pkg.tar.*; do
		[ -f "$p" ] || continue
		name="$(basename "$p")"; name="${name%%#*}"
		for d in "$r"/usr/ports/*/"$name"; do
			[ -d "$d" ] && cp "$p" "$d/" && touch "$d/$(basename "$p")"
		done
	done
	say "Compiling the kernel, the desktop and the rest (the long part; leave it running)"
	local log="$r/var/log/platinum-install.log" ok=yes todo=""
	: > "$log"
	for p in $CRUX_BUILD; do
		in_crux "$r" prt-get isinst "$p" >/dev/null 2>&1 || todo="$todo $p"
	done
	# shellcheck disable=SC2086
	[ -z "$todo" ] || in_crux "$r" prt-get depinst $todo 2>&1 | crux_progress "$log" || true
	for p in $CRUX_REFRESH; do
		in_crux "$r" prt-get diff 2>/dev/null | grep -q "^$p " || continue
		in_crux "$r" prt-get update "$p" 2>&1 | crux_progress "$log" || true
		in_crux "$r" prt-get diff 2>/dev/null | grep -q "^$p " && { ok=no; warn "$p didn't build"; }
	done
	# keep what was built, whether or not all of it worked
	find "$r/usr/ports" -name '*.pkg.tar.*' -newer "$r/etc/platinum.conf" -exec cp {} "$keep/" \; 2>/dev/null || true
	for p in $CRUX_BUILD; do
		in_crux "$r" prt-get isinst "$p" >/dev/null 2>&1 || { ok=no; warn "$p didn't build"; }
	done
	[ "$ok" = yes ] || die "some programs didn't build; the details are at the end of $log. Run this again to retry."
}

# crux_graphics <root> <package-cache>: Intel's 3D driver. The CD's is too
# old for this chip and the new one needs a newer LLVM, so this is the
# longest build of all. It comes last, and failing here still leaves a
# system that starts and works (drawing on the CPU) until it's run again.
crux_graphics() {
	local r="$1" keep="$2" log="$1/var/log/platinum-install.log"
	say "Compiling Intel's graphics driver (the longest single job)"
	if in_crux "$r" platinum graphics 2>&1 | crux_progress "$log" && [ -e "$r/usr/lib/dri/iris_dri.so" ]; then
		find "$r/usr/ports" -name '*.pkg.tar.*' -newer "$r/etc/platinum.conf" -exec cp -u {} "$keep/" \; 2>/dev/null || true
		return 0
	fi
	find "$r/usr/ports" -name '*.pkg.tar.*' -newer "$r/etc/platinum.conf" -exec cp -u {} "$keep/" \; 2>/dev/null || true
	warn "The graphics driver didn't finish building (details at the end of $log)."
	warn "Platinum will still start; on Platinum, 'platinum graphics' carries on with it."
	return 1
}

# show one line per package instead of the compiler's output
crux_progress() {
	local log="$1" line
	while IFS= read -r line; do
		printf '%s\n' "$line" >> "$log"
		case "$line" in
			"=======> Building '"*) line="${line#*\'}"; line="${line%\'*}"; line="${line##*/}"
				printf '    building %s\n' "${line%%#*}" ;;
			"=======> ERROR"*|"prt-get: "*) printf '    %s\n' "$line" ;;
		esac
	done
}
