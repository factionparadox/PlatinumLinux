#!/usr/bin/env bash
# Install the built image into the spare A/B slot and add it to the firmware's
# boot menu. Run on the Framework:  ./star install
#
# Needs these GPT partitions (see README, "Disk layout"):
#   platinum-a, platinum-b   system slots, 20 GB each
#   platinum-swap            32 GB, for hibernation    (encrypted)
#   platinum-data            system settings and logs   (encrypted)
#   platinum-home            your files                 (encrypted)
#   the EFI system partition you already have
set -euo pipefail
. "$(dirname "$0")/lib/common.sh"
. "$(dirname "$0")/lib/luks.sh"
need_root

IMG="$OUT/platinum-root.erofs"
KERNEL="$OUT/platinum.efi"
[ -s "$IMG" ] && [ -s "$KERNEL" ] || die "nothing to install yet; run: ./star build"
for t in blkid lsblk efibootmgr dd cryptsetup; do command -v "$t" >/dev/null || die "missing $t"; done

bylabel() { blkid -c /dev/null -t "PARTLABEL=$1" -o device 2>/dev/null | head -n1; }
A="$(bylabel platinum-a)"; B="$(bylabel platinum-b)"; DATA="$(bylabel platinum-data)"
HOMEP="$(bylabel platinum-home)"; SWAP="$(bylabel platinum-swap)"
# the EFI partition on the same disk as the Platinum slots (not a USB stick's)
ESP=""
[ -n "$A" ] && ESP="$(lsblk -rpno NAME,PARTTYPE "/dev/$(lsblk -no PKNAME "$A")" | awk 'tolower($2) == "c12a7328-f81f-11d2-ba4b-00a0c93ec93b" {print $1; exit}')"
missing=""
[ -n "$A" ] || missing="$missing platinum-a"
[ -n "$B" ] || missing="$missing platinum-b"
[ -n "$DATA" ] || missing="$missing platinum-data"
[ -n "$HOMEP" ] || missing="$missing platinum-home"
[ -n "$SWAP" ] || missing="$missing platinum-swap"
[ -n "$ESP" ] || missing="$missing EFI-system-partition"
[ -z "$missing" ] || die "missing partitions:$missing (see README, 'Disk layout')"

# Pick the slot we are NOT running from
current="$(tr ' ' '\n' < /proc/cmdline | sed -n 's/^platinum.slot=//p')"
if [ "$current" = a ]; then slot=b; dev="$B"; else slot=a; dev="$A"; fi
SLOT="$(echo "$slot" | tr a-z A-Z)"
say "Installing $(cat "$OUT/VERSION" 2>/dev/null || echo build) into slot $SLOT ($dev)"

# Encrypt and format swap, data and home only if they're still empty, on a typed yes
fresh=""
for p in "$DATA" "$HOMEP" "$SWAP"; do
	[ -z "$(blkid -c /dev/null -s TYPE -o value "$p")" ] && fresh="$fresh $p"
done
if [ -n "$fresh" ]; then
	warn "These partitions are empty and will be encrypted and formatted:$fresh"
	while read -rsn1 -t 0.05 _; do :; done; read -rsn1 -p "Encrypt and format them? [y/N] " ok; echo
	case "$ok" in y|Y) ;; *) die "stopped" ;; esac
	ask_passphrase
	case " $fresh " in *" $SWAP "*) luks_make "$SWAP" swap swap ;; esac
	case " $fresh " in *" $DATA "*) luks_make "$DATA" data ext4 ;; esac
	case " $fresh " in *" $HOMEP "*) luks_make "$HOMEP" home ext4 ;; esac
	PASS=""
fi

size_img=$(stat -c %s "$IMG")
size_part=$(blockdev --getsize64 "$dev")
[ "$size_img" -le "$size_part" ] || die "image ($size_img bytes) is bigger than $dev ($size_part bytes)"
grep -q "^$dev " /proc/mounts && die "$dev is mounted"

say "Writing the image"
dd if="$IMG" of="$dev" bs=4M conv=fsync status=progress

say "Copying the kernel to the EFI partition"
espmnt="$(lsblk -no MOUNTPOINT "$ESP" | head -n1)"
tmpmnt=""
if [ -z "$espmnt" ]; then
	tmpmnt="$(mktemp -d)"; mount "$ESP" "$tmpmnt"; espmnt="$tmpmnt"
fi
mkdir -p "$espmnt/EFI/Platinum"
cp "$KERNEL" "$espmnt/EFI/Platinum/platinum-$slot.efi"
sync
[ -n "$tmpmnt" ] && umount "$tmpmnt" && rmdir "$tmpmnt"

say "Boot menu entry"
disk="/dev/$(lsblk -no PKNAME "$ESP")"
partnum="$(cat "/sys/class/block/$(basename "$ESP")/partition")"
partuuid="$(blkid -c /dev/null -s PARTUUID -o value "$dev")"
# the built-in initramfs finds partitions by name, unlocks them and resumes
cmdline="root=PARTUUID=$partuuid ro platinum.slot=$slot net.ifnames=0 quiet"

oldorder="$(efibootmgr | sed -n 's/^BootOrder: //p')"
# replace any old entry for this slot
for n in $(efibootmgr | sed -n "s/^Boot\([0-9A-F]\{4\}\)\* Platinum $SLOT\b.*/\1/p"); do
	efibootmgr -q -b "$n" -B
done
efibootmgr -q -c -d "$disk" -p "$partnum" -L "Platinum $SLOT" \
	-l "\\EFI\\Platinum\\platinum-$slot.efi" -u "$cmdline"
num="$(efibootmgr | sed -n "s/^Boot\([0-9A-F]\{4\}\)\* Platinum $SLOT\b.*/\1/p" | head -n1)"

if [ -n "$current" ] || [ -n "${PLATINUM_TRY_ONCE:-}" ]; then
	# Running Platinum already: try the new slot once. If it boots, it
	# confirms itself as the default; if not, a restart goes back to this one.
	oldorder="$(echo "$oldorder" | tr ',' '\n' | grep -v "^$num$" | paste -sd,)"
	efibootmgr -q -o "$oldorder"
	efibootmgr -q -n "$num"
	say "Done. Restart to try Platinum $SLOT; it becomes the default once it boots."
	[ -n "$current" ] || say "If it doesn't boot, restarting again brings back your other system."
else
	say "Done. Platinum $SLOT is now first in the boot order. Restart to boot it."
	say "Your old system stays in the firmware boot menu (F12 at power-on)."
fi
