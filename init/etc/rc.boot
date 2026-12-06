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
# the links every Unix program expects in /dev
ln -sfn /proc/self/fd /dev/fd
ln -sfn /proc/self/fd/0 /dev/stdin
ln -sfn /proc/self/fd/1 /dev/stdout
ln -sfn /proc/self/fd/2 /dev/stderr
ln -sfn /proc/kcore /dev/core
# crashes leave nothing behind (there's no systemd-coredump to take them)
echo core > /proc/sys/kernel/core_pattern

step "Devices"
for u in /usr/lib/systemd/systemd-udevd /usr/bin/udevd /usr/lib/udev/udevd; do
	[ -x "$u" ] && { "$u" --daemon; break; }
done
udevadm trigger --type=subsystems --action=add
udevadm trigger --type=devices --action=add
udevadm settle --timeout=10

step "Disks"
# the kernel left / read-only so it can be checked first (the live USB
# runs from memory, so there's nothing to check)
rootdev="$(findmnt -no SOURCE /)"
if [ ! -e /fastboot ] && [ -b "$rootdev" ]; then
	fsck -T -a / ; rc=$?
	if [ "$rc" -ge 4 ]; then
		echo "The system disk has errors fsck couldn't fix. Fix them, then type exit."
		sulogin || sh
	fi
fi
rm -f /fastboot
mount -o remount,rw / 2>/dev/null
mount -a -t nonfs,noproc,nosysfs,nodevtmpfs,nodevpts,notmpfs,nocgroup2,noefivarfs
mnt tmpfs /tmp mode=1777,nosuid,nodev
swapon -a 2>/dev/null
# the users, groups, folders and links NuTyX's packages ask for
have systemd-sysusers && systemd-sysusers 2>/dev/null
have systemd-tmpfiles && systemd-tmpfiles --create --remove --boot 2>/dev/null
[ -s /etc/machine-id ] || { have systemd-machine-id-setup && systemd-machine-id-setup >/dev/null 2>&1; }

step "Clock, name, keyboard"
hwclock --hctosys --utc 2>/dev/null
hostname "${PLATINUM_HOSTNAME:-platinum}"
ip link set lo up
[ -n "$PLATINUM_KEYMAP" ] && have loadkeys && loadkeys -q "$PLATINUM_KEYMAP" 2>/dev/null
[ -f /var/lib/platinum/random-seed ] && cat /var/lib/platinum/random-seed > /dev/urandom
have sysctl && sysctl -q --system 2>/dev/null
: > /run/utmp

step "Services"
# a small system log, so daemons' messages go to /var/log/messages and
# not across the screen
have busybox && busybox syslogd -S -s 1024 -b 2
# each one only if it is installed; none is restarted if it stops
if have dbus-daemon; then
	mkdir -p /run/dbus
	dbus-daemon --system
fi
have acpid && acpid >/dev/null 2>&1
if have wpa_supplicant && [ -d /sys/class/net/wlan0 ]; then
	wpa_supplicant -B -i wlan0 -c /etc/wpa_supplicant/wpa_supplicant.conf >/dev/null
fi
have dhcpcd && dhcpcd -q -b

[ -x /etc/platinum/rc.local ] && /etc/platinum/rc.local

# Rescue: with platinum.rescue on the kernel's command line (press e in
# the boot menu, or add it to the boot entry), a root shell waits on the
# second console (Ctrl+Alt+F2) and on the serial port. Anyone who can
# change the command line could equally boot with init=/bin/sh.
if grep -qw platinum.rescue /proc/cmdline; then
	for t in tty2 ttyS0; do
		[ -e /dev/$t ] || continue
		(while :; do setsid /usr/bin/agetty --autologin root --noclear $t 115200 linux; sleep 1; done) &
	done
fi
exit 0
