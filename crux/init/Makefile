CFLAGS ?= -O2 -pipe
override CFLAGS += -Wall -Wextra -std=c99
PREFIX ?= /usr
platinum-init: platinum-init.c
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $<
install: platinum-init
	install -Dm755 platinum-init $(DESTDIR)/sbin/platinum-init
	for n in poweroff reboot halt; do ln -sf platinum-init $(DESTDIR)/sbin/$$n; done
clean:
	rm -f platinum-init
.PHONY: install clean
