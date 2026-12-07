#!/bin/bash
# lfs/toolchain.sh STEP: one step of LFS 13.1 chapters 5 and 6 (the cross
# toolchain and the temporary tools), run by ./build as an ordinary user,
# never root, so a mistake here can't touch the computer doing the build.
#
# Needs: LFS (the image), LFS_SRC (the source tarballs), LFS_BUILD (a
# scratch folder), MAKEFLAGS.
set -eu
set +h
umask 022
export LC_ALL=POSIX
export LFS_TGT=x86_64-lfs-linux-gnu
export PATH=$LFS/tools/bin:/usr/bin:/bin
export CONFIG_SITE=$LFS/usr/share/config.site
# the cross tools are built for the computer doing the build, so no
# Platinum CPU flags here
unset CFLAGS CXXFLAGS LDFLAGS

# unpack TARBALL-PREFIX: into a fresh folder in $LFS_BUILD and cd into it
unpack() {
	local t
	t=$(ls "$LFS_SRC"/$1*.tar.* "$LFS_SRC"/$1*.tgz 2>/dev/null | head -1)
	[ -n "$t" ] || { echo "no source for $1" >&2; exit 1; }
	rm -rf "$LFS_BUILD/src"
	mkdir -p "$LFS_BUILD/src"
	tar -xf "$t" -C "$LFS_BUILD/src"
	cd "$LFS_BUILD/src"/*/
}
# gcc wants these three inside its own tree
gcc_libs() {
	tar -xf "$LFS_SRC"/mpfr-4.2.2.tar.xz && mv mpfr-4.2.2 mpfr
	tar -xf "$LFS_SRC"/gmp-6.3.0.tar.xz && mv gmp-6.3.0 gmp
	tar -xf "$LFS_SRC"/mpc-1.4.1.tar.xz && mv mpc-1.4.1 mpc
	sed -e '/m64=/s/lib64/lib/' -i.orig gcc/config/i386/t-linux64
}

case $1 in
layout)
	mkdir -p $LFS/{etc,var} $LFS/usr/{bin,lib,sbin} $LFS/tools $LFS/lib64
	for i in bin lib sbin; do [ -e $LFS/$i ] || ln -s usr/$i $LFS/$i; done
	;;
binutils-pass1)
	unpack binutils-2.47
	mkdir build && cd build
	../configure --prefix=$LFS/tools --with-sysroot=$LFS --target=$LFS_TGT \
		--disable-nls --enable-gprofng=no --disable-werror \
		--enable-new-dtags --enable-default-hash-style=gnu
	make
	make install
	;;
gcc-pass1)
	unpack gcc-16.2.0
	gcc_libs
	mkdir build && cd build
	../configure --target=$LFS_TGT --prefix=$LFS/tools --with-glibc-version=2.44 \
		--with-sysroot=$LFS --with-newlib --without-headers \
		--enable-default-pie --enable-default-ssp --disable-fixincludes \
		--disable-nls --disable-shared --disable-multilib --disable-threads \
		--disable-libatomic --disable-libgomp --disable-libquadmath \
		--disable-libssp --disable-libvtv --disable-libstdcxx \
		--enable-languages=c,c++
	make
	make install
	cat ../gcc/{limitx,glimits,limity}.h > \
		$($LFS_TGT-gcc -print-file-name=include)/limits.h
	;;
linux-headers)
	unpack linux-7.1.8
	make mrproper
	make headers
	find usr/include -type f ! -name '*.h' -delete
	cp -r usr/include $LFS/usr
	;;
glibc)
	unpack glibc-2.44
	ln -sf ../lib/ld-linux-x86-64.so.2 $LFS/lib64
	ln -sf ../lib/ld-linux-x86-64.so.2 $LFS/lib64/ld-lsb-x86-64.so.3
	patch -Np1 -i "$LFS_SRC"/glibc-fhs-1.patch
	patch -Np1 -i "$LFS_SRC"/glibc-2.44-upstream_fixes-1.patch
	mkdir build && cd build
	echo "rootsbindir=/usr/sbin" > configparms
	../configure --prefix=/usr --host=$LFS_TGT --build=$(../scripts/config.guess) \
		--disable-nscd libc_cv_slibdir=/usr/lib --enable-kernel=5.10
	make
	make DESTDIR=$LFS install
	sed '/RTLDLIST=/s@/usr@@g' -i $LFS/usr/bin/ldd
	# the toolchain check from the book: a program must link against
	# the image's loader
	echo 'int main(){}' | $LFS_TGT-gcc -x c - -o a.out
	$LFS_TGT-readelf -l a.out | grep -q '/lib64/ld-linux-x86-64.so.2' \
		|| { echo "the new toolchain links against the wrong loader" >&2; exit 1; }
	;;
libstdcxx)
	unpack gcc-16.2.0
	mkdir build && cd build
	../libstdc++-v3/configure --host=$LFS_TGT --build=$(../config.guess) \
		CXX=$LFS_TGT-gcc --prefix=/usr --disable-multilib --disable-nls \
		--disable-libstdcxx-pch --with-gxx-include-dir=/tools/$LFS_TGT/include/c++/16.2.0
	make
	make DESTDIR=$LFS install
	rm -f $LFS/usr/lib/lib{stdc++{,exp,fs},supc++}.la
	;;
m4)
	unpack m4-1.4.21
	cat > $LFS/usr/share/config.site <<-EOF
	ac_cv_func_posix_spawn_file_actions_addchdir=yes
	ac_cv_func_posix_spawn_file_actions_addfchdir=yes
	EOF
	./configure --prefix=/usr --host=$LFS_TGT --build=$(build-aux/config.guess)
	make
	make DESTDIR=$LFS install
	;;
ncurses)
	unpack ncurses-6.6
	mkdir build
	pushd build
	../configure --prefix=$LFS/tools AWK=gawk
	make -C include
	make -C progs tic
	install progs/tic $LFS/tools/bin
	popd
	./configure --prefix=/usr --host=$LFS_TGT --build=$(./config.guess) \
		--mandir=/usr/share/man --with-manpage-format=normal --with-shared \
		--without-normal --with-cxx-shared --without-debug --without-ada \
		--disable-stripping AWK=gawk
	make
	make DESTDIR=$LFS install
	ln -sf libncursesw.so $LFS/usr/lib/libncurses.so
	sed -e 's/^#if.*XOPEN.*$/#if 1/' -i $LFS/usr/include/curses.h
	;;
bash)
	unpack bash-5.3
	./configure --prefix=/usr --build=$(sh support/config.guess) --host=$LFS_TGT \
		--without-bash-malloc --docdir=/usr/share/doc/bash-5.3
	make
	make DESTDIR=$LFS install
	ln -sf bash $LFS/bin/sh
	;;
coreutils)
	unpack coreutils-9.11
	./configure --prefix=/usr --host=$LFS_TGT --build=$(build-aux/config.guess) \
		--enable-install-program=hostname
	make
	make DESTDIR=$LFS install
	mv $LFS/usr/bin/chroot $LFS/usr/sbin
	;;
diffutils)
	unpack diffutils-3.12
	./configure --prefix=/usr --host=$LFS_TGT gl_cv_func_strcasecmp_works=yes \
		--build=$(./build-aux/config.guess)
	make
	make DESTDIR=$LFS install
	;;
file)
	unpack file-5.48
	mkdir build
	pushd build
	../configure --disable-bzlib --disable-libseccomp --disable-xzlib --disable-zlib
	make
	popd
	./configure --prefix=/usr --host=$LFS_TGT --build=$(./config.guess)
	make FILE_COMPILE=$(pwd)/build/src/file
	make DESTDIR=$LFS install
	rm -f $LFS/usr/lib/libmagic.la
	;;
findutils)
	unpack findutils-4.11.0
	./configure --prefix=/usr --localstatedir=/var/lib/locate --host=$LFS_TGT \
		--build=$(build-aux/config.guess)
	make
	make DESTDIR=$LFS install
	;;
gawk)
	unpack gawk-5.4.1
	sed -i 's/extras//' Makefile.in
	./configure --prefix=/usr --host=$LFS_TGT --build=$(build-aux/config.guess)
	make
	make DESTDIR=$LFS install
	;;
grep|make|patch|sed|tar)
	case $1 in
		grep) unpack grep-3.12 ;; make) unpack make-4.4.1 ;; patch) unpack patch-2.8 ;;
		sed) unpack sed-4.10 ;; tar) unpack tar-1.35 ;;
	esac
	./configure --prefix=/usr --host=$LFS_TGT --build=$(build-aux/config.guess)
	make
	make DESTDIR=$LFS install
	;;
gzip)
	unpack gzip-1.14
	./configure --prefix=/usr --host=$LFS_TGT
	make
	make DESTDIR=$LFS install
	;;
xz)
	unpack xz-5.8.3
	./configure --prefix=/usr --host=$LFS_TGT --build=$(build-aux/config.guess) \
		--disable-static --docdir=/usr/share/doc/xz-5.8.3
	make
	make DESTDIR=$LFS install
	rm -f $LFS/usr/lib/liblzma.la
	;;
binutils-pass2)
	unpack binutils-2.47
	sed '6031s/$add_dir//' -i ltmain.sh
	mkdir build && cd build
	../configure --prefix=/usr --build=$(../config.guess) --host=$LFS_TGT \
		--disable-nls --enable-shared --enable-gprofng=no --disable-werror \
		--enable-64-bit-bfd --enable-new-dtags --enable-default-hash-style=gnu
	make
	make DESTDIR=$LFS install
	rm -f $LFS/usr/lib/lib{bfd,ctf,ctf-nobfd,opcodes,sframe}.{a,la}
	;;
gcc-pass2)
	unpack gcc-16.2.0
	gcc_libs
	mkdir build && cd build
	../configure --build=$(../config.guess) --host=$LFS_TGT --target=$LFS_TGT \
		--prefix=/usr --with-build-sysroot=$LFS --enable-default-pie \
		--enable-default-ssp --disable-fixincludes --disable-nls \
		--disable-multilib --disable-libatomic --disable-libgomp \
		--disable-libquadmath --disable-libsanitizer --disable-libssp \
		--disable-libvtv --enable-languages=c,c++ \
		CXX_FOR_TARGET="$LFS_TGT-gcc -nostdinc++" \
		LDFLAGS_FOR_TARGET=-L$PWD/$LFS_TGT/libgcc \
		target_configargs=gcc_cv_target_thread_file=posix
	make
	make DESTDIR=$LFS install
	ln -sf gcc $LFS/usr/bin/cc
	;;
*)
	echo "unknown step $1" >&2
	exit 1
	;;
esac
rm -rf "$LFS_BUILD/src"
