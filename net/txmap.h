/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef ZZNET_TXMAP_H
#define ZZNET_TXMAP_H

#include <stdint.h>

/* The worker owns the mapping. A non-NULL reference also pins the device
 * after a failed restore, until a subsequent worker can finish the job. */
struct zznet_txmap {
	struct Library *mmu;
	uint32_t mode;
};

void zznet_txmap_open(struct zznet_txmap *map, int z2, uint32_t address);
void zznet_txmap_close(struct zznet_txmap *map, uint32_t address);

/* Resident mmu.library interface (txmmu.c). */
struct Library *zzmmu_open(void);
void zzmmu_close(struct Library *mmu);
int zzmmu_type(struct Library *mmu);
void *zzmmu_lock(struct Library *mmu);
void zzmmu_unlock(struct Library *mmu, void *ctx);
uint32_t zzmmu_page_size(struct Library *mmu, void *ctx);
uint32_t zzmmu_get(struct Library *mmu, void *ctx, uint32_t address);
int zzmmu_set(struct Library *mmu, void *ctx, uint32_t address, uint32_t size,
              uint32_t flags, uint32_t mask);
int zzmmu_rebuild(struct Library *mmu, void *ctx);

#endif
