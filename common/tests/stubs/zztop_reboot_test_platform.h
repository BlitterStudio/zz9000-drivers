/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef ZZTOP_REBOOT_TEST_PLATFORM_H
#define ZZTOP_REBOOT_TEST_PLATFORM_H

#include <exec/types.h>
#include <stdio.h>

typedef int BOOL;
typedef ULONG BPTR;
typedef const char *CONST_STRPTR;
#define TRUE 1
#define FALSE 0

struct ExecBase {
    UBYTE VBlankFrequency;
};
struct Library { int unused; };
struct ConfigDev { int unused; };
extern struct ExecBase *SysBase;

void Forbid(void);
void Permit(void);
struct Library *OpenLibrary(CONST_STRPTR name, ULONG version);
struct ConfigDev *FindConfigDev(struct ConfigDev *previous, LONG manufacturer,
                               LONG product);
void CloseLibrary(struct Library *library);
BPTR Output(void);
BOOL Flush(BPTR file);
int reboot_test_fflush(FILE *stream);
#define fflush reboot_test_fflush
void Delay(ULONG ticks);
void Disable(void);
UWORD reboot_test_beam_line(void);
void ColdReboot(void);

#endif
