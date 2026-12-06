# platinum-bell
PREFIX ?= /usr
CC ?= cc
PKG_CONFIG ?= pkg-config
CFLAGS ?= -O2 -pipe
override CFLAGS += -std=c99 -pedantic -Wall -Wextra -D_DEFAULT_SOURCE $(shell $(PKG_CONFIG) --cflags x11)
override LDLIBS += $(shell $(PKG_CONFIG) --libs x11)

all: platinum-bell

platinum-bell: platinum-bell.c
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ platinum-bell.c $(LDLIBS)

install: platinum-bell
	install -Dm755 platinum-bell $(DESTDIR)$(PREFIX)/bin/platinum-bell

clean:
	rm -f platinum-bell

.PHONY: all install clean
