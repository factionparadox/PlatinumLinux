#!/bin/bash
# Build the gen_init_cpio list for the kernel's built-in initramfs.
# Run inside the build system. Copies busybox (static) and cryptsetup with
# the libraries it needs. Usage: build-initramfs.sh <output-dir>
set -euo pipefail
out="$1"
here="$(cd "$(dirname "$0")" && pwd)"
tree="$out/tree"
rm -rf "$tree"; mkdir -p "$tree"/{bin,lib64,proc,sys,dev,run,newroot,etc}

bb="$(command -v busybox)"
file -L "$bb" | grep -q 'statically linked' || { echo "busybox must be static (USE=static)" >&2; exit 1; }
cp "$bb" "$tree/bin/busybox"

# cryptsetup and every shared library it loads
cs="$(command -v cryptsetup)"
cp "$cs" "$tree/bin/cryptsetup"
ldd "$cs" | awk '/=>/ {print $3} /^\t\/lib|^\t\/usr/ {print $1}' | sort -u | while read -r lib; do
	[ -f "$lib" ] || continue
	mkdir -p "$tree$(dirname "$lib")"
	cp -L "$lib" "$tree$lib"
done
cp "$here/init" "$tree/init"

# gen_init_cpio list
{
	echo "dir /dev 0755 0 0"
	echo "nod /dev/console 0600 0 0 c 5 1"
	echo "nod /dev/null 0666 0 0 c 1 3"
	(cd "$tree" && find . -mindepth 1 | sort) | while read -r p; do
		p="${p#.}"
		[ "$p" = /dev ] && continue
		if [ -d "$tree$p" ]; then
			echo "dir $p 0755 0 0"
		else
			mode="$(stat -c %a "$tree$p")"
			echo "file $p $tree$p $mode 0 0"
		fi
	done
} > "$out/initramfs.list"
echo "$out/initramfs.list"
