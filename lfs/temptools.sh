#!/bin/bash
# lfs/temptools.sh STEP: LFS 13.1 chapter 7 (inside the image, as root),
# then the packaging tools every later program is built and installed with:
# libarchive, CRUX's pkgutils (pkgadd, pkgrm, pkginfo) and Platinum's pkgmk.
set -eu
umask 022
SRC=/var/cache/platinum/sources

unpack() {
	local t
	t=$(ls "$SRC"/$1*.tar.* "$SRC"/$1*.tgz 2>/dev/null | head -1)
	[ -n "$t" ] || { echo "no source for $1" >&2; exit 1; }
	rm -rf /var/tmp/tt
	mkdir -p /var/tmp/tt
	tar -xf "$t" -C /var/tmp/tt
	cd /var/tmp/tt/*/
}

case $1 in
dirs)
	mkdir -p /{boot,home,mnt,opt,srv}
	mkdir -p /etc/{opt,sysconfig}
	mkdir -p /lib/firmware
	mkdir -p /usr/{,local/}{include,src}
	mkdir -p /usr/lib/locale
	mkdir -p /usr/local/{bin,lib,sbin}
	mkdir -p /usr/{,local/}share/{color,dict,doc,info,locale,man}
	mkdir -p /usr/{,local/}share/{misc,terminfo,zoneinfo}
	mkdir -p /usr/{,local/}share/man/man{1..8}
	mkdir -p /var/{cache,local,log,mail,opt,spool}
	mkdir -p /var/lib/{color,misc,locate}
	ln -sfn /run /var/run
	ln -sfn /run/lock /var/lock
	install -d -m 0750 /root
	install -d -m 1777 /tmp /var/tmp
	;;
files)
	ln -sf /proc/self/mounts /etc/mtab
	cat > /etc/hosts <<-EOF
	127.0.0.1  localhost platinum
	::1        localhost
	EOF
	# Platinum's accounts: no systemd ones
	cat > /etc/passwd <<-"EOF"
	root:x:0:0:root:/root:/bin/bash
	bin:x:1:1:bin:/dev/null:/usr/bin/false
	daemon:x:6:6:Daemon User:/dev/null:/usr/bin/false
	messagebus:x:18:18:D-Bus Message Daemon User:/run/dbus:/usr/bin/false
	uuidd:x:80:80:UUID Generation Daemon User:/dev/null:/usr/bin/false
	nobody:x:65534:65534:Unprivileged User:/dev/null:/usr/bin/false
	EOF
	cat > /etc/group <<-"EOF"
	root:x:0:
	bin:x:1:daemon
	sys:x:2:
	kmem:x:3:
	tape:x:4:
	tty:x:5:
	daemon:x:6:
	floppy:x:7:
	disk:x:8:
	lp:x:9:
	dialout:x:10:
	audio:x:11:
	video:x:12:
	utmp:x:13:
	clock:x:14:
	cdrom:x:15:
	adm:x:16:
	messagebus:x:18:
	input:x:24:
	render:x:30:
	sgx:x:31:
	mail:x:34:
	kvm:x:61:
	uuidd:x:80:
	wheel:x:97:
	users:x:999:
	nogroup:x:65534:
	EOF
	touch /var/log/{btmp,lastlog,faillog,wtmp}
	chgrp utmp /var/log/lastlog
	chmod 664 /var/log/lastlog
	chmod 600 /var/log/btmp
	;;
gettext)
	unpack gettext-1.0
	./configure --disable-shared
	make
	cp gettext-tools/src/{msgfmt,msgmerge,xgettext} /usr/bin
	;;
bison)
	unpack bison-3.8.2
	./configure --prefix=/usr --docdir=/usr/share/doc/bison-3.8.2
	make
	make install
	;;
perl)
	unpack perl-5.44.0
	sh Configure -des -D prefix=/usr -D vendorprefix=/usr -D useshrplib \
		-D privlib=/usr/lib/perl5/5.44/core_perl \
		-D archlib=/usr/lib/perl5/5.44/core_perl \
		-D sitelib=/usr/lib/perl5/5.44/site_perl \
		-D sitearch=/usr/lib/perl5/5.44/site_perl \
		-D vendorlib=/usr/lib/perl5/5.44/vendor_perl \
		-D vendorarch=/usr/lib/perl5/5.44/vendor_perl
	make
	make install
	;;
zlib)
	unpack zlib-1.3.2
	./configure --prefix=/usr
	make
	make install
	rm -f /usr/lib/libz.a
	;;
mpdecimal)
	unpack mpdecimal-4.0.1
	./configure --prefix=/usr --disable-static --docdir=/usr/share/doc/mpdecimal-4.0.1
	make
	make install
	;;
python)
	unpack Python-3.14.7
	./configure --prefix=/usr --enable-shared --without-ensurepip --without-static-libpython
	make
	make install
	;;
texinfo)
	unpack texinfo-7.3
	./configure --prefix=/usr
	make
	make install
	;;
util-linux)
	unpack util-linux-2.42.2
	mkdir -p /var/lib/hwclock
	./configure --libdir=/usr/lib --runstatedir=/run --disable-chfn-chsh \
		--disable-login --disable-nologin --disable-su --disable-setpriv \
		--disable-runuser --disable-pylibmount --disable-static \
		--disable-liblastlog2 --without-python \
		ADJTIME_PATH=/var/lib/hwclock/adjtime \
		--docdir=/usr/share/doc/util-linux-2.42.2
	make
	make install
	;;
cleanup)
	rm -rf /usr/share/{info,man,doc}/*
	find /usr/{lib,libexec} -name \*.la -delete
	rm -rf /tools
	;;
libarchive)
	# just enough to make and read packages; the libarchive port replaces it
	unpack libarchive-3.8.11
	./configure --prefix=/usr --disable-static --without-xml2 --without-openssl \
		--without-expat --without-lz4 --without-zstd --without-bz2lib
	make
	make install
	;;
pkgutils)
	unpack pkgutils-5.40.12
	make pkgadd LDFLAGS="-larchive"
	install -m755 pkgadd /usr/bin/pkgadd
	ln -sf pkgadd /usr/bin/pkgrm
	ln -sf pkgadd /usr/bin/pkginfo
	install -m644 pkgadd.conf /etc/pkgadd.conf
	mkdir -p /var/lib/pkg
	touch /var/lib/pkg/db
	;;
pkgmk)
	install -m755 /platinum/tools/pkgmk /usr/bin/pkgmk
	;;
*)
	echo "unknown step $1" >&2
	exit 1
	;;
esac
cd /
rm -rf /var/tmp/tt
