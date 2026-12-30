/* SPDX-License-Identifier: GPL-3.0-or-later */
/* mmu.library vectors from mmu_lib.fd. Use the NDK call macros with an
 * explicit library base so the device needs neither libnix startup nor
 * the optional MMULib developer kit. */
#include <exec/execbase.h>
#include <proto/exec.h>
#include <inline/macros.h>
#include "txmap.h"

struct Library *zzmmu_open(void)
{
	struct ExecBase *SysBase = *(struct ExecBase **)4;
	const char *name = "mmu.library";
	struct Library *mmu = NULL;

	/* Loading the library from disk could enable the MMU. Check the
	 * resident version first so OpenLibrary never looks for an upgrade. */
	if (!(SysBase->AttnFlags & (AFF_68040 | AFF_68060)))
		return NULL;
	Forbid();
	struct Library *lib = (struct Library *)FindName(&SysBase->LibList, name);
	if (lib && lib->lib_Version >= 41)
		mmu = OpenLibrary(name, 0);
	Permit();
	return mmu;
}

void zzmmu_close(struct Library *mmu)
{
	struct ExecBase *SysBase = *(struct ExecBase **)4;
	CloseLibrary(mmu);
}

int zzmmu_type(struct Library *mmu)
{
	return LP0(54, UBYTE, GetMMUType, , mmu);
}

void *zzmmu_lock(struct Library *mmu)
{
	void *ctx = LP0(150, APTR, DefaultContext, , mmu);
	/* The task opening or closing the device may itself hold the lock. */
	if (!ctx || !LP1(204, LONG, AttemptLockMMUContext, APTR, ctx, a0, , mmu))
		return NULL;
	return ctx;
}

void zzmmu_unlock(struct Library *mmu, void *ctx)
{
	LP1NR(78, UnlockMMUContext, APTR, ctx, a0, , mmu);
}

uint32_t zzmmu_page_size(struct Library *mmu, void *ctx)
{
	return LP1(48, ULONG, GetPageSize, APTR, ctx, a0, , mmu);
}

uint32_t zzmmu_get(struct Library *mmu, void *ctx, uint32_t address)
{
	return LP3(90, ULONG, GetPropertiesA, APTR, ctx, a0, ULONG, address, a1,
	           APTR, NULL, a2, , mmu);
}

int zzmmu_set(struct Library *mmu, void *ctx, uint32_t address, uint32_t size,
              uint32_t flags, uint32_t mask)
{
	return LP6(84, BOOL, SetPropertiesA, APTR, ctx, a0, ULONG, flags, d1,
	           ULONG, mask, d2, ULONG, address, a1, ULONG, size, d0,
	           APTR, NULL, a2, , mmu);
}

int zzmmu_rebuild(struct Library *mmu, void *ctx)
{
	return LP1(96, BOOL, RebuildTree, APTR, ctx, a0, , mmu);
}
