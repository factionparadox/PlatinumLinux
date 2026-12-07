# Startup, Platinum's boot loader.
#   make GNUEFI=/path/to/built/gnu-efi FONT=/path/to/ChicagoFLF.ttf
#   make DESTDIR=... install
# Builds startup.efi; mkfont runs here at build time to turn the font into
# bitmaps, so the loader itself carries no font code.

GNUEFI ?= ../gnu-efi
FONT   ?= /usr/share/fonts/TTF/ChicagoFLF.ttf
SIZE   ?= 16
PREFIX ?= /usr

INC     = $(GNUEFI)/inc
EFICFLAGS = -I. -I$(INC) -I$(INC)/x86_64 -I$(INC)/protocol -DCONFIG_x86_64 \
	-std=gnu11 -DGNU_EFI_USE_MS_ABI -maccumulate-outgoing-args -mno-red-zone \
	-mno-avx -mno-sse -fshort-wchar -fPIC -fPIE -O2 -Wall -fno-strict-aliasing \
	-ffreestanding -fno-stack-protector -fno-merge-all-constants
EFILDFLAGS = -nostdlib --warn-common --no-undefined --build-id=sha1 -z norelro \
	-z nocombreloc -L $(GNUEFI)/x86_64/lib -L $(GNUEFI)/x86_64/gnuefi \
	-pie -Bsymbolic --no-dynamic-linker -T $(GNUEFI)/gnuefi/elf_x86_64_efi.lds

all: startup.efi

mkfont: mkfont.c
	$(CC) -O2 -o $@ mkfont.c $$(pkg-config --cflags --libs freetype2)

chicago.h: mkfont $(FONT)
	./mkfont $(FONT) $(SIZE) chicago > $@.tmp && mv $@.tmp $@

# (-O, not --target: --target also sets the input format, and binutils 2.47
# then refuses to read startup.so as ELF)
# no CFLAGS from outside: firmware code must not get -march or SSE
startup.o: startup.c chicago.h
	$(CC) $(EFICFLAGS) -c startup.c -o $@

startup.so: startup.o
	$(LD) $(EFILDFLAGS) $(GNUEFI)/x86_64/gnuefi/crt0-efi-x86_64.o startup.o -o $@ \
		-lefi -lgnuefi $$($(CC) -print-libgcc-file-name)

startup.efi: startup.so
	objcopy -j .text -j .sdata -j .data -j .dynamic -j .rodata -j .rel \
		-j .rela -j '.rel.*' -j '.rela.*' -j .areloc -j .reloc \
		-O efi-app-x86_64 --subsystem=10 startup.so $@

install: startup.efi
	install -Dm644 startup.efi $(DESTDIR)$(PREFIX)/lib/platinum/startup.efi
	install -Dm644 startup.conf $(DESTDIR)$(PREFIX)/lib/platinum/startup.conf.example

clean:
	rm -f mkfont chicago.h *.o *.so *.efi *.tmp

.PHONY: all install clean
