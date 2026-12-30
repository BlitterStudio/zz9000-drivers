/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Zorro II transmit window, based on Thomas Süß's patch in drivers #348. */
#include <stddef.h>
#include "tx.h"
#include "txmap.h"

#define TX_BYTES (ZZNET_TX_SLOTS * ZZNET_TX_SLOT_SIZE)

/* mmu/context.h. Accept ordinary writable device pages only. */
#define MAPP_WRITEPROTECTED (1UL << 2)
#define MAPP_CACHEINHIBIT   (1UL << 6)
#define MAPP_SUPERVISORONLY (1UL << 7)
#define MAPP_BLANK          (1UL << 11)
#define MAPP_SINGLEPAGE     (1UL << 12)
#define MAPP_COPYBACK       (1UL << 13)
#define MAPP_INVALID        (1UL << 14)
#define MAPP_REMAPPED       (1UL << 15)
#define MAPP_SWAPPED        (1UL << 16)
#define MAPP_ROM            (1UL << 17)
#define MAPP_SHARED         (1UL << 18)
#define MAPP_TRANSLATED     (1UL << 19)
#define MAPP_IMPRECISE      (1UL << 21)
#define MAPP_INDIRECT       (1UL << 22)
#define MAPP_BUNDLED        (1UL << 23)
#define MAPP_NONSERIALIZED  (1UL << 29)
#define MAPP_WINDOW         (1UL << 31)

static int eligible(struct Library *mmu, void *ctx, uint32_t address)
{
	/* A private descriptor can carry a hardware override invisible to
	 * GetPropertiesA. RebuildTree would discard it (SetPageProperties). */
	const uint32_t exclude = MAPP_WRITEPROTECTED | MAPP_SUPERVISORONLY |
		MAPP_BLANK | MAPP_SINGLEPAGE | MAPP_COPYBACK | MAPP_INVALID | MAPP_REMAPPED |
		MAPP_SWAPPED | MAPP_ROM | MAPP_SHARED | MAPP_TRANSLATED |
		MAPP_IMPRECISE | MAPP_INDIRECT | MAPP_BUNDLED |
		MAPP_NONSERIALIZED | MAPP_WINDOW;
	uint32_t page = zzmmu_page_size(mmu, ctx);

	if ((page != 4096 && page != 8192) || ((address | TX_BYTES) & (page - 1)))
		return 0;
	for (uint32_t off = 0; off < TX_BYTES; off += page) {
		uint32_t flags = zzmmu_get(mmu, ctx, address + off);
		if (!(flags & MAPP_CACHEINHIBIT) || (flags & exclude))
			return 0;
	}
	return 1;
}

/* The original mode bit is always clear. Mask only that bit, including on
 * rollback: never write back a snapshot of unrelated page attributes. */
static int apply(struct Library *mmu, void *ctx, uint32_t address,
                 uint32_t flags, uint32_t mode)
{
	return zzmmu_set(mmu, ctx, address, TX_BYTES, flags, mode) &&
	       zzmmu_rebuild(mmu, ctx);
}

void zznet_txmap_open(struct zznet_txmap *map, int z2, uint32_t address)
{
	if (!z2)
		return;
	if (map->mmu) {
		/* Retry outstanding cleanup instead of claiming the pages twice. */
		zznet_txmap_close(map, address);
		return;
	}
	struct Library *mmu = zzmmu_open();
	if (!mmu)
		return;

	int type = zzmmu_type(mmu);
	void *ctx = (type == '4' || type == '6') ? zzmmu_lock(mmu) : NULL;
	if (ctx) {
		if (eligible(mmu, ctx, address)) {
			uint32_t mode = type == '6' ? MAPP_IMPRECISE : MAPP_NONSERIALIZED;
			/* A failed rebuild leaves the old hardware tree live but the
			 * software table dirty. Roll it back under the same lock. */
			if (apply(mmu, ctx, address, mode, mode) ||
			    !apply(mmu, ctx, address, 0, mode)) {
				map->mode = mode;
				map->mmu = mmu;
			}
		}
		zzmmu_unlock(mmu, ctx);
	}
	if (!map->mmu)
		zzmmu_close(mmu);
}

void zznet_txmap_close(struct zznet_txmap *map, uint32_t address)
{
	struct Library *mmu = map->mmu;
	if (!mmu)
		return;
	void *ctx = zzmmu_lock(mmu);
	if (!ctx)
		return;
	int restored = apply(mmu, ctx, address, 0, map->mode);
	zzmmu_unlock(mmu, ctx);
	if (restored) {
		map->mmu = NULL;
		zzmmu_close(mmu);
	}
}
