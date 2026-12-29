#!/bin/sh
set -eu

if ! command -v m68k-amigaos-gcc >/dev/null 2>&1; then
  script_dir=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
  exec "$script_dir/../tools/amiga-docker.sh" rtg ./build.sh "$@"
fi

m68k-amigaos-gcc mntgfx-gcc.c -m68020 -mtune=68020-60 -O2 -I../include -Wl,-Map,ZZ9000.card.map -o ZZ9000.card -noixemul -Wall -Wextra -Wno-unused-parameter -fomit-frame-pointer -nostartfiles -lamiga
../tools/check-link-map.sh ZZ9000.card ZZ9000.card.map

# Installer-only helper: migrates the old driver ToolTypes in the monitor icon.
m68k-amigaos-gcc ZZMigrateIcon.c -m68020 -O2 -Wall -Wextra -noixemul -o ZZMigrateIcon -lamiga
