# platinum-lock
PREFIX ?= /usr
CC ?= cc
PKG_CONFIG ?= pkg-config
CFLAGS ?= -O2 -pipe
override CFLAGS += -std=c99 -pedantic -Wall -Wextra -D_DEFAULT_SOURCE $(shell $(PKG_CONFIG) --cflags x11 xft)
override LDLIBS += $(shell $(PKG_CONFIG) --libs x11 xft) -lpam

all: platinum-lock

platinum-lock: platinum-lock.c config.h
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ platinum-lock.c $(LDLIBS)

install: platinum-lock
	install -Dm755 platinum-lock $(DESTDIR)$(PREFIX)/bin/platinum-lock

clean:
	rm -f platinum-lock

.PHONY: all install clean
