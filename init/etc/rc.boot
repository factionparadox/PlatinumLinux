#!/bin/sh
# Platinum Linux boot: everything between the kernel and your login, top to
# bottom. platinum-init runs this once, then starts rc.console.
# Add your own steps to /etc/platinum/rc.local, which runs at the end.
PATH=/usr/bin:/usr/sbin:/bin:/sbin
. /etc/platinum.conf 2>/dev/null

# each step is also written down, so the fault locator can say where a
# boot that never finished stopped
step() { printf ' \033[1m*\033[0m %s\n' "$*"; echo "$*" > /run/platinum/boot-step 2>/dev/null; }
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
mkdir -p /run/lock /run/user /run/platinum
echo "Kernel filesystems" > /run/platinum/boot-step
# the links every Unix program expects in /dev
ln -sfn /proc/self/fd /dev/fd
ln -sfn /proc/self/fd/0 /dev/stdin
ln -sfn /proc/self/fd/1 /dev/stdout
ln -sfn /proc/self/fd/2 /dev/stderr
ln -sfn /proc/kcore /dev/core
# crashes leave a core file in the program's folder, nothing more
echo core > /proc/sys/kernel/core_pattern

step "Devices"
/usr/sbin/udevd --daemon
udevadm trigger --type=subsystems --action=add
udevadm trigger --type=devices --action=add
udevadm settle --timeout=10
# drivers that no device asks for (uinput, for Steam's controllers): one
# name per line in /etc/modules-load.d/*.conf
for f in /etc/modules-load.d/*.conf; do
	[ -f "$f" ] && grep -v '^[[:space:]]*[#;]' "$f" | xargs -r modprobe -a 2>/dev/null
done

step "Disks"
# the kernel left / read-only so it can be checked first (the live USB
# runs from memory, so there's nothing to check)
rootdev="$(findmnt -no SOURCE /)"
if [ ! -e /fastboot ] && [ -b "$rootdev" ]; then
	fsck -T -a / ; rc=$?
	if [ "$rc" -ge 4 ]; then
		echo "The system disk has errors fsck couldn't fix. Fix them, then type exit."
		have fault && fault -s
		sulogin || sh
	fi
fi
rm -f /fastboot
mount -o remount,rw / 2>/dev/null
mount -a -t nonfs,noproc,nosysfs,nodevtmpfs,nodevpts,notmpfs,nocgroup2,noefivarfs
mnt tmpfs /tmp mode=1777,nosuid,nodev
# X runs as you, so it can't make its socket folders root's itself
mkdir -p -m 1777 /tmp/.X11-unix /tmp/.ICE-unix
# where platinum-mount puts USB sticks
mkdir -p /media/usb
swapon -a 2>/dev/null
# compressed swap in memory first; the disk's swap (for hibernating) after it
if [ -e /sys/block/zram0 ] || modprobe zram 2>/dev/null; then
	if [ -w /sys/block/zram0/disksize ] && ! grep -q zram0 /proc/swaps; then
		echo zstd > /sys/block/zram0/comp_algorithm 2>/dev/null
		echo $(( $(awk '/MemTotal/ { print $2 }' /proc/meminfo) / 2 ))K > /sys/block/zram0/disksize
		mkswap /dev/zram0 >/dev/null && swapon -p 100 /dev/zram0
	fi
fi
# this computer's identity for D-Bus, made once
[ -s /etc/machine-id ] || dbus-uuidgen --ensure=/etc/machine-id
mkdir -p /var/log /var/lib/dbus /run/dbus

step "Clock, name, keyboard"
hwclock --hctosys --utc 2>/dev/null
hostname "${PLATINUM_HOSTNAME:-platinum}"
ip link set lo up
[ -n "$PLATINUM_KEYMAP" ] && have loadkeys && loadkeys -q "$PLATINUM_KEYMAP" 2>/dev/null
[ -f /var/lib/platinum/random-seed ] && cat /var/lib/platinum/random-seed > /dev/urandom
have sysctl && sysctl -q --system 2>/dev/null
: > /run/utmp

step "Power"
# The battery settings: the CPU leans towards saving power, and every
# device that can sleep when idle does (PCI, USB except keyboards and mice,
# SATA links, the sound card). Change them in rc.local if you need to.
for f in /sys/devices/system/cpu/cpu*/cpufreq/energy_performance_preference; do
	[ -w "$f" ] && echo balance_power > "$f"
done
for f in /sys/bus/pci/devices/*/power/control; do
	[ -w "$f" ] && echo auto > "$f"
done
for d in /sys/bus/usb/devices/*; do
	[ -w "$d/power/control" ] || continue
	# input devices (class 03) stay awake, so keys and clicks aren't missed
	grep -qs '^03$' "$d"/*/bInterfaceClass && continue
	echo auto > "$d/power/control"
done
for f in /sys/class/scsi_host/*/link_power_management_policy; do
	[ -w "$f" ] && echo med_power_with_dipm > "$f"
done
[ -w /sys/module/snd_hda_intel/parameters/power_save ] && echo 1 > /sys/module/snd_hda_intel/parameters/power_save
echo 1500 > /proc/sys/vm/dirty_writeback_centisecs
echo 5 > /proc/sys/vm/laptop_mode
echo 0 > /proc/sys/kernel/nmi_watchdog 2>/dev/null

step "Services"
# the system log, so daemons' messages go to /var/log and not across the
# screen
have syslogd && syslogd
# each one only if it is installed; none is restarted if it stops
if have dbus-daemon; then
	mkdir -p /run/dbus
	dbus-daemon --system
fi
have acpid && acpid >/dev/null 2>&1
# the Wi-Fi card, whatever udev named it (wlp0s20f3 and the like, not
# wlan0). Its driver loads its firmware after udev has settled, so give it
# up to 5 seconds to appear
wifi=
for i in 1 2 3 4 5 6 7 8 9 10; do
	for d in /sys/class/net/*/wireless; do
		[ -d "$d" ] && { wifi=${d%/wireless}; wifi=${wifi##*/}; break 2; }
	done
	sleep 0.5
done
if have wpa_supplicant && [ -n "$wifi" ]; then
	wpa_supplicant -B -i "$wifi" -c /etc/wpa_supplicant/wpa_supplicant.conf >/dev/null
fi
have dhcpcd && dhcpcd -q -b

[ -x /etc/platinum/rc.local ] && /etc/platinum/rc.local

# Rescue: on the live USB, or with platinum.rescue on the kernel's command
# line (press e in the boot menu, or add it to the boot entry), a root
# shell waits on the second console (Ctrl+Alt+F2) and on the serial port.
# Anyone who can change the command line could equally boot with
# init=/bin/sh, and the live USB's user has doas without a password anyway.
if [ "$PLATINUM_LIVE" = yes ] || grep -qwE 'platinum\.(rescue|fault)' /proc/cmdline; then
	for t in tty2 ttyS0; do
		[ -e /dev/$t ] || continue
		# most laptops list a serial port that isn't wired to anything
		[ $t = ttyS0 ] && ! stty -F /dev/ttyS0 >/dev/null 2>&1 && continue
		(while :; do setsid /usr/sbin/agetty --autologin root --noclear $t 115200 linux; sleep 1; done) &
	done
fi
echo done > /run/platinum/boot-step

# The fault locator's boot menu entry (platinum.fault): check everything
# now the boot is done, and wait for a key before the desktop starts
if grep -qw platinum.fault /proc/cmdline && have fault; then
	fault -s -w </dev/tty1 >/dev/tty1 2>&1
fi
exit 0
