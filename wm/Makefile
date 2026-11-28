# platinum-wm
VERSION = 0.1
PREFIX ?= /usr
CC ?= cc
PKG_CONFIG ?= pkg-config
CFLAGS ?= -O2 -pipe
override CFLAGS += -std=c99 -pedantic -Wall -Wextra -D_DEFAULT_SOURCE -DVERSION=\"$(VERSION)\" \
	$(shell $(PKG_CONFIG) --cflags x11 xft)
override LDLIBS += $(shell $(PKG_CONFIG) --libs x11 xft)

all: platinum-wm

platinum-wm: platinum-wm.c config.h
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ platinum-wm.c $(LDLIBS)

install: platinum-wm
	install -Dm755 platinum-wm $(DESTDIR)$(PREFIX)/bin/platinum-wm

clean:
	rm -f platinum-wm

.PHONY: all install clean
