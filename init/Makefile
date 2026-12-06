CFLAGS ?= -O2 -pipe
override CFLAGS += -Wall -Wextra -std=c99
all: platinum-init platinum-session
platinum-init: platinum-init.c
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $<
platinum-session: platinum-session.c
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $<
install: all
	install -Dm755 platinum-init $(DESTDIR)/usr/bin/platinum-init
	install -Dm755 platinum-session $(DESTDIR)/usr/bin/platinum-session
clean:
	rm -f platinum-init platinum-session
.PHONY: all install clean
