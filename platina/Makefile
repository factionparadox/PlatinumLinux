# platina
VERSION = 0.1
PREFIX ?= /usr
CC ?= cc
PKG_CONFIG ?= pkg-config
CFLAGS ?= -O2 -pipe
override CFLAGS += -std=gnu11 -Wall -Wextra -Wno-sign-compare -Wno-unused-parameter \
	-DVERSION=\"$(VERSION)\" $(shell $(PKG_CONFIG) --cflags x11 xft fontconfig)
override LDLIBS += $(shell $(PKG_CONFIG) --libs x11 xft fontconfig)

all: platina

platina: platina.c config.h boxtab.h
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ platina.c $(LDLIBS)

install: platina
	install -Dm755 platina $(DESTDIR)$(PREFIX)/bin/platina
	install -Dm644 platina.desktop $(DESTDIR)$(PREFIX)/share/applications/platina.desktop

clean:
	rm -f platina

.PHONY: all install clean
