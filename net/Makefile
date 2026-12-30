# Makefile for ZZ9000Net.device (SANA-II)
#
# (C) 2026 Dimitris Panokostas <midwan@gmail.com> — GCC-only build
#
# Builds with m68k-amigaos-gcc (GCC 16, amigadev/crosstools image; see
# tools/amiga-docker.sh). Run ./build.sh to build in that image when no
# local cross compiler is on PATH.

DEVICEID = ZZ9000Net.device

CC      = m68k-amigaos-gcc
CPU     = 68020

# asmfuncs.s holds the entry frame of the interrupt server (see dev_isr).
SOURCES = deviceheader.c deviceinit.c device.c mcast.c rx.c tx.c txmap.c txmmu.c asmfuncs.s

# DEVICEVERSION/DEVICEREVISION/DEVICEDATE come from version.h (HAVE_VERSION_H).
CFLAGS  = -m$(CPU) -mtune=68020-60 -msoft-float -O2 \
          -Wall -Wextra -Wno-unused-parameter -Wno-pointer-sign \
          -fomit-frame-pointer \
          -I../include \
          -DDEVICENAME=$(DEVICEID) \
          -DHAVE_VERSION_H

# The map is checked after linking: a __LIB_LIST__ entry is a libnix
# auto-open library base, which only libnix startup code opens. This device
# has no startup code, so such a base stays unset and the first call through
# it crashes (GCC 16 varargs inlines reading a global DOSBase: Guru 80000003).
LDFLAGS = -nostdlib -nostartfiles -s -Wl,-Map,$(DEVICEID).map
LDLIBS  = -lgcc -lc

ifeq ($(DEBUG),1)
CFLAGS  += -DDEBUG -g
LDLIBS  += -ldebug
endif

all: $(DEVICEID)

$(DEVICEID): $(SOURCES) device.h compiler.h debug.h macros.h sana2.h version.h mcast.h rx.h rxsum.h tx.h txmap.h readers.h ackprobe.h \
              ../include/zzcfg_query.h ../include/zz9000_hw.h
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(SOURCES) $(LDLIBS)
	@if grep -q __LIB_LIST__ $(DEVICEID).map; then \
	  echo "$(DEVICEID): links a libnix auto-open library base that nothing opens:" >&2; \
	  grep -B1 -A2 __LIB_LIST__ $(DEVICEID).map >&2; \
	  rm -f $@; exit 1; \
	fi

clean:
	rm -f $(DEVICEID) $(DEVICEID).map

.PHONY: all clean
