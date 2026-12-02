#!/bin/sh
# Platinum Linux boot: everything between the kernel and your login, top to
# bottom. platinum-init runs this once, then starts rc.console.
# Add your own steps to /etc/platinum/rc.local, which runs at the end.
PATH=/usr/bin:/usr/sbin:/bin:/sbin
. /etc/platinum.conf 2>/dev/null

step() { printf ' \033[1m*\033[0m %s\n' "$*"; }
have() { command -v "$1" >/dev/null 2>&1; }
mnt()  { mountpoint -q "$2" || { mkdir -p "$2"; mount -t "$1" -o "$3" "$1" "$2"; }; }

step "Kernel filesystems"
mnt proc     /proc    nosuid,noexec,nodev
mnt sysfs    /sys     nosuid,noexec,nodev
mnt devtmpfs /dev     mode=0755,nosuid
mnt tmpfs    /run     mode=0755,nosuid,nodev
mnt devpts   /dev/pts gid=5,mode=620
mnt tmpfs    /dev/shm mode=1777,nosuid,nodev
mnt cgroup2  /sys/fs/cgroup nosuid,noexec,nodev
[ -d /sys/firmware/efi/efivars ] && mnt efivarfs /sys/firmware/efi/efivars nosuid,noexec,nodev
mkdir -p /run/lock /run/user

step "Devices"
for u in /sbin/udevd /usr/sbin/udevd /usr/lib/udev/udevd /lib/udev/udevd; do
	[ -x "$u" ] && { "$u" --daemon; break; }
done
udevadm trigger --type=subsystems --action=add
udevadm trigger --type=devices --action=add
udevadm settle --timeout=10

step "Disks"
# the early boot left / read-only so it can be checked first
fsck -T -a / ; rc=$?
if [ "$rc" -ge 4 ]; then
	echo "The system disk has errors fsck couldn't fix. Fix them, then type exit."
	sulogin || sh
fi
mount -o remount,rw /
mount -a -t nonfs,noproc,nosysfs,nodevtmpfs,nodevpts,notmpfs,nocgroup2,noefivarfs
mnt tmpfs /tmp mode=1777,nosuid,nodev
swapon -a 2>/dev/null

step "Clock, name, keyboard"
hwclock --hctosys --utc 2>/dev/null
hostname "${PLATINUM_HOSTNAME:-platinum}"
ip link set lo up
[ -n "$PLATINUM_KEYMAP" ] && have loadkeys && loadkeys -q "$PLATINUM_KEYMAP" 2>/dev/null
[ -f /var/lib/platinum/random-seed ] && cat /var/lib/platinum/random-seed > /dev/urandom
have sysctl && sysctl -q --system 2>/dev/null
: > /run/utmp

step "Services"
# each one only if it is installed; none is restarted if it stops
if have dbus-daemon; then
	mkdir -p /run/dbus; have dbus-uuidgen && dbus-uuidgen --ensure
	dbus-daemon --system
fi
have acpid && acpid
if have wpa_supplicant && [ -d /sys/class/net/wlan0 ]; then
	wpa_supplicant -B -i wlan0 -c /etc/wpa_supplicant/wpa_supplicant.conf >/dev/null
fi
have dhcpcd && dhcpcd -q -b

[ -x /etc/platinum/rc.local ] && /etc/platinum/rc.local
exit 0
