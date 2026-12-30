CC ?= gcc
CFLAGS ?= -O2
LDFLAGS ?=

all: compile

compile: ywrt-ota

ywrt-ota: ywrt-ota.c ota_secrets.h
	$(CC) $(CFLAGS) -s -fno-ident -o $@ ywrt-ota.c $(LDFLAGS)

clean:
	rm -f ywrt-ota

install: ywrt-ota
	mkdir -p $(DESTDIR)/usr/sbin
	install -m 0755 ywrt-ota $(DESTDIR)/usr/sbin/ywrt-ota

.PHONY: all compile clean install
