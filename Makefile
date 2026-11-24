# SPDX-License-Identifier: GPL-2.0-or-later
PKGS = gio-2.0 gio-unix-2.0 libgbinder libglibutil libresource-glib
CFLAGS ?= -O2 -g
CFLAGS += -Wall -Wextra -Werror -std=gnu11 $(shell pkg-config --cflags $(PKGS)) \
	-I$(shell pkg-config --variable=includedir libresource)/resource
LDLIBS += $(shell pkg-config --libs $(PKGS))
PREFIX ?= /usr
LIBEXECDIR ?= $(PREFIX)/libexec
USERUNITDIR ?= $(PREFIX)/lib/systemd/user

OBJS = src/main.o src/bridge.o src/call.o src/display.o src/maliit.o

all: waydroid-keyboard-bridge

waydroid-keyboard-bridge: $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

src/%.o: src/%.c src/bridge.h src/call.h src/display.h src/maliit.h
	$(CC) $(CFLAGS) -c -o $@ $<

install: waydroid-keyboard-bridge
	install -D -m 755 waydroid-keyboard-bridge $(DESTDIR)$(LIBEXECDIR)/waydroid-keyboard-bridge
	install -D -m 644 systemd/waydroid-keyboard-bridge.service \
		$(DESTDIR)$(USERUNITDIR)/waydroid-keyboard-bridge.service
	install -D -m 644 pulse/waydroid-audio.conf \
		$(DESTDIR)/etc/pulse/xpolicy.conf.d/waydroid-audio.conf

clean:
	rm -f waydroid-keyboard-bridge $(OBJS)

.PHONY: all install clean
