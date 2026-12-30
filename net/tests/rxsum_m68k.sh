#!/bin/sh
# Native m68k run of rxsum_test.c: the host build only takes the C loops of
# rxsum.h, so a carry lost across DBRA or a register the assembler block
# clobbers would pass there. Built as the driver is (-m68020 -O2) and run
# under vamos.
#
# Needs the m68k toolchain and vamos; re-execs in the Amiga toolchain
# container (AMIGA_IMAGE) when they are not on PATH.
set -eu

script_dir=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
if ! command -v m68k-amigaos-gcc >/dev/null 2>&1; then
    exec "$script_dir/../../tools/amiga-docker.sh" net/tests \
        ./rxsum_m68k.sh "$@"
fi

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

m68k-amigaos-gcc -m68020 -O2 -noixemul -Wall -Wextra -Werror \
    -I"$script_dir/.." -o "$tmp/rxsum_test" "$script_dir/rxsum_test.c"

(cd "$tmp" && vamos -C 68020 -m 8000 -V "work:$tmp" rxsum_test)
echo "rxsum m68k: OK"
