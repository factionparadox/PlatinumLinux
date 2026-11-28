# platinummenu - reworked from suckless dmenu
VERSION = 1.0
PREFIX ?= /usr
MANPREFIX ?= $(PREFIX)/share/man
CC ?= cc
PKG_CONFIG ?= pkg-config
CFLAGS ?= -O2 -pipe
override CPPFLAGS += -D_DEFAULT_SOURCE -D_BSD_SOURCE -D_XOPEN_SOURCE=700 \
	-D_POSIX_C_SOURCE=200809L -DVERSION=\"$(VERSION)\"
override CFLAGS += -std=c99 -pedantic -Wall $(shell $(PKG_CONFIG) --cflags x11 xft fontconfig)
override LDLIBS += $(shell $(PKG_CONFIG) --libs x11 xft fontconfig)

OBJ = platinummenu.o drw.o util.o

all: platinummenu

$(OBJ): arg.h config.h drw.h util.h

platinummenu: $(OBJ)
	$(CC) $(LDFLAGS) -o $@ $(OBJ) $(LDLIBS)

install: platinummenu
	install -Dm755 platinummenu $(DESTDIR)$(PREFIX)/bin/platinummenu
	install -Dm644 platinummenu.1 $(DESTDIR)$(MANPREFIX)/man1/platinummenu.1

clean:
	rm -f platinummenu $(OBJ)

.PHONY: all install clean
