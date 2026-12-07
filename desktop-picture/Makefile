# platinum-desktop
PREFIX ?= /usr
CC ?= cc
PKG_CONFIG ?= pkg-config
CFLAGS ?= -O2 -pipe
override CFLAGS += -std=gnu11 -Wall -Wextra -Wno-format-truncation \
	$(shell $(PKG_CONFIG) --cflags x11 libpng libjpeg)
override LDLIBS += $(shell $(PKG_CONFIG) --libs x11 libpng libjpeg)

all: platinum-desktop

platinum-desktop: platinum-desktop.c
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ platinum-desktop.c $(LDLIBS)

install: platinum-desktop
	install -Dm755 platinum-desktop $(DESTDIR)$(PREFIX)/bin/platinum-desktop

clean:
	rm -f platinum-desktop

.PHONY: all install clean
