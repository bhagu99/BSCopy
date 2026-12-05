# BSCopy - the copy app (binary: bscopy).
#
# Native (desktop test):   make
# Buildroot passes CC, CFLAGS, LDFLAGS and PKG_CONFIG on the command line,
# so project flags live in BSC_* variables that command-line values cannot
# override.

VERSION    ?= dev
CC         ?= cc
PKG_CONFIG ?= pkg-config
CFLAGS     ?= -O2 -g
LDFLAGS    ?=

PKGS := freetype2

BSC_CFLAGS := -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-format-truncation \
              -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 -DBSC_VERSION='"$(VERSION)"' \
              $(shell $(PKG_CONFIG) --cflags $(PKGS))
BSC_LDLIBS := $(shell $(PKG_CONFIG) --libs $(PKGS)) -lpthread -lm

SRCS := main.c ui.c copy.c browse.c storage.c gfx.c font.c input.c util.c
OBJS := $(SRCS:.c=.o)

all: bscopy

bscopy: $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $(OBJS) $(BSC_LDLIBS)

%.o: %.c *.h
	$(CC) $(CFLAGS) $(BSC_CFLAGS) -c -o $@ $<

install: bscopy
	install -D -m 0755 bscopy $(DESTDIR)/usr/bin/bscopy

clean:
	rm -f $(OBJS) bscopy

.PHONY: all install clean
