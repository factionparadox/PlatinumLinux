# Discovery
VERSION = 0.1
PREFIX ?= /usr
CC ?= cc
PKG_CONFIG ?= pkg-config
CFLAGS ?= -O2 -pipe
override CFLAGS += -std=gnu11 -Wall -Wextra -Wno-format-truncation -DVERSION=\"$(VERSION)\" \
	$(shell $(PKG_CONFIG) --cflags x11 xft xrender libpng)
override LDLIBS += $(shell $(PKG_CONFIG) --libs x11 xft xrender libpng)

all: discovery

discovery: discovery.c config.h
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ discovery.c $(LDLIBS)

install: discovery
	install -Dm755 discovery $(DESTDIR)$(PREFIX)/bin/discovery
	install -Dm644 discovery.desktop $(DESTDIR)$(PREFIX)/share/applications/discovery.desktop

clean:
	rm -f discovery

.PHONY: all install clean
