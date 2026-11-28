/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <assert.h>
#include <setjmp.h>
#include <string.h>

#include "zztop_reboot_test_platform.h"
#include "reboot.h"

#define BOARD 0x10000000UL

static struct ExecBase exec_base;
struct ExecBase *SysBase = &exec_base;
static struct Library expansion;
static struct ConfigDev fast_ram;
static jmp_buf cold_reboot;
static char trace[32];
static unsigned trace_len, beam_reads;
static UWORD abi, present;
static BOOL expansion_available, fast_ram_present, flush_ok;
static BPTR output;

static void record(char event)
{
    assert(trace_len < sizeof(trace) - 1);
    trace[trace_len++] = event;
}

static void init(void)
{
    memset(trace, 0, sizeof(trace));
    trace_len = beam_reads = 0;
    abi = present = 1;
    expansion_available = flush_ok = TRUE;
    fast_ram_present = FALSE;
    output = 42;
    exec_base.VBlankFrequency = 50;
}

void zzcfg_test_reg_write(ULONG board, ULONG offset, UWORD value)
{
    assert(board == BOARD);
    if (offset == 0xE8) {
        assert(value == 37);
        record('k');
    } else {
        assert(offset == 0xAC);
        assert(value == 0xC0DE || value == 0xB007);
        record(value == 0xC0DE ? 'A' : 'G');
    }
}

UWORD zzcfg_test_reg_read(ULONG board, ULONG offset)
{
    assert(board == BOARD);
    if (offset == 0xE8) {
        record('v');
        return abi;
    }
    assert(offset == 0xEA);
    record('p');
    return present;
}

void Forbid(void) { record('('); }
void Permit(void) { record(')'); }

struct Library *OpenLibrary(CONST_STRPTR name, ULONG version)
{
    assert(strcmp(name, "expansion.library") == 0 && version == 0);
    record('o');
    return expansion_available ? &expansion : NULL;
}

struct ConfigDev *FindConfigDev(struct ConfigDev *previous, LONG manufacturer,
                               LONG product)
{
    assert(!previous && manufacturer == 0x6d6e && product == 5);
    record('m');
    return fast_ram_present ? &fast_ram : NULL;
}

void CloseLibrary(struct Library *library)
{
    assert(library == &expansion);
    record('c');
}

BPTR Output(void)
{
    record('O');
    return output;
}

int reboot_test_fflush(FILE *stream)
{
    assert(stream == stdout);
    record('F');
    return 0;
}

BOOL Flush(BPTR file)
{
    assert(file == output && output);
    record('S');
    return flush_ok;
}

void Delay(ULONG ticks)
{
    assert(ticks == 150);
    record('d');
}

void Disable(void) { record('D'); }

UWORD reboot_test_beam_line(void)
{
    if (beam_reads == 0)
        record('B');
    return beam_reads++ % 2 == 0 ? 300 : 0;
}

void ColdReboot(void)
{
    record('R');
    longjmp(cold_reboot, 1);
}

static void test_probe(void)
{
    init();
    assert(zztop_reboot_supported(BOARD));
    assert(strcmp(trace, "(kvp)omc") == 0);

    init();
    present = 0;
    assert(!zztop_reboot_supported(BOARD));
    assert(strcmp(trace, "(kvp)") == 0);

    init();
    abi = 2;
    assert(!zztop_reboot_supported(BOARD));
    assert(strcmp(trace, "(kvp)") == 0);

    init();
    expansion_available = FALSE;
    assert(!zztop_reboot_supported(BOARD));
    assert(strcmp(trace, "(kvp)o") == 0);

    init();
    fast_ram_present = TRUE;
    assert(!zztop_reboot_supported(BOARD));
    assert(strcmp(trace, "(kvp)omc") == 0);
}

static void test_restart(UBYTE frequency, BPTR handle, unsigned reads,
                         const char *expected)
{
    init();
    exec_base.VBlankFrequency = frequency;
    output = handle;
    if (setjmp(cold_reboot) == 0) {
        zztop_reboot(BOARD);
        assert(!"expected ColdReboot");
    }
    assert(strcmp(trace, expected) == 0);
    assert(beam_reads == reads);
}

int main(void)
{
    test_probe();

    init();
    flush_ok = FALSE;
    zztop_reboot(BOARD);
    assert(strcmp(trace, "OFS") == 0);

    init();
    present = 0;
    zztop_reboot(BOARD);
    assert(strcmp(trace, "OFSd(kvp)") == 0);

    init();
    fast_ram_present = TRUE;
    zztop_reboot(BOARD);
    assert(strcmp(trace, "OFSd(kvp)omc") == 0);

    test_restart(50, 42, 2000, "OFSd(kvp)omcDAGBR");
    test_restart(60, 0, 2400, "OFd(kvp)omcDAGBR");
    puts("ZZTop guarded reboot tests passed");
    return 0;
}
