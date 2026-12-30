/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Host coverage for the TX window cache mode state machine (issue #348)
 * against a model of the OS MMU: a property table that the set call edits
 * and a live mapping that only a successful rebuild updates.
 * Build/run:
 * make -C net/tests test
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "tx.h"
#include "txmap.h"

#define CHECK(expr) do { \
	if (!(expr)) { \
		fprintf(stderr, "%s:%d: check failed: %s\n", \
		        __FILE__, __LINE__, #expr); \
		return EXIT_FAILURE; \
	} \
} while (0)

#define BIT(n)          ((uint32_t)1 << (n))
#define MAP_WP          BIT(2)
#define MAP_CI          BIT(6)
#define MAP_SINGLEPAGE  BIT(12)
#define MAP_COPYBACK    BIT(13)
#define MAP_INVALID     BIT(14)
#define MAP_TT          BIT(19)
#define MODE_060        BIT(21)
#define MODE_040        BIT(29)
/* Cache inhibited, plus properties that are none of the driver's business. */
#define MAP_PLAIN       (MAP_CI | BIT(0) | BIT(4) | BIT(30))

#define SLOTS_AT        0x40008000u
#define SLOTS_SIZE      ((uint32_t)(ZZNET_TX_SLOTS * ZZNET_TX_SLOT_SIZE))
#define UNIT            4096u
/* 4 KB units: two below the slots, two of slots, two above. */
#define UNITS           6
#define FIRST_UNIT_AT   (SLOTS_AT - 2 * UNIT)

static struct os {
	uint32_t table[UNITS], live[UNITS], orig[UNITS];
	int type;
	uint32_t page_size;
	int unavailable, lock_busy;
	int fail_set, fail_rebuild;   /* > 0: that many calls; < 0: always */
	int break_set_on_rebuild;     /* a failed rebuild makes set fail too */
	int refs, locked, violation;
} os;

static char library_token, context_token;

static void os_reset(int type, uint32_t page_size, uint32_t flags)
{
	int i;

	os = (struct os){ .type = type, .page_size = page_size };
	for (i = 0; i < UNITS; i++)
		os.table[i] = os.live[i] = os.orig[i] = flags;
}

static void os_unit(int unit, uint32_t flags)
{
	os.table[unit] = os.live[unit] = os.orig[unit] = flags;
}

static int fails(int *count)
{
	if (*count == 0)
		return 0;
	if (*count > 0)
		(*count)--;
	return 1;
}

static void need_library(struct Library *mmu)
{
	if (mmu != (struct Library *)&library_token || os.refs <= 0)
		os.violation = 1;
}

static void need_lock(struct Library *mmu, void *ctx)
{
	need_library(mmu);
	if (ctx != &context_token || !os.locked)
		os.violation = 1;
}

struct Library *zzmmu_open(void)
{
	if (os.unavailable)
		return NULL;
	os.refs++;
	return (struct Library *)&library_token;
}

void zzmmu_close(struct Library *mmu)
{
	need_library(mmu);
	if (os.locked)
		os.violation = 1;
	os.refs--;
}

int zzmmu_type(struct Library *mmu)
{
	need_library(mmu);
	return os.type;
}

void *zzmmu_lock(struct Library *mmu)
{
	need_library(mmu);
	if (os.lock_busy)
		return NULL;
	if (os.locked)
		os.violation = 1;
	os.locked = 1;
	return &context_token;
}

void zzmmu_unlock(struct Library *mmu, void *ctx)
{
	need_lock(mmu, ctx);
	os.locked = 0;
}

uint32_t zzmmu_page_size(struct Library *mmu, void *ctx)
{
	need_lock(mmu, ctx);
	return os.page_size;
}

uint32_t zzmmu_get(struct Library *mmu, void *ctx, uint32_t address)
{
	need_lock(mmu, ctx);
	if (address < FIRST_UNIT_AT || address >= FIRST_UNIT_AT + UNITS * UNIT) {
		os.violation = 1;
		return MAP_INVALID;
	}
	return os.table[(address - FIRST_UNIT_AT) / UNIT];
}

int zzmmu_set(struct Library *mmu, void *ctx, uint32_t address, uint32_t size,
              uint32_t flags, uint32_t mask)
{
	int failed;
	uint32_t at;

	need_lock(mmu, ctx);
	if (size == 0 || !os.page_size || address % os.page_size || size % os.page_size ||
	    address < SLOTS_AT || size > SLOTS_SIZE ||
	    address - SLOTS_AT > SLOTS_SIZE - size) {
		os.violation = 1;
		return 0;
	}
	failed = fails(&os.fail_set);
	/* A failing call may leave the table partly edited. */
	if (failed && size > os.page_size)
		size = os.page_size;
	for (at = address; at < address + size; at += UNIT) {
		uint32_t *p = &os.table[(at - FIRST_UNIT_AT) / UNIT];

		*p = (*p & ~mask) | (flags & mask);
	}
	return !failed;
}

int zzmmu_rebuild(struct Library *mmu, void *ctx)
{
	int i;

	need_lock(mmu, ctx);
	if (fails(&os.fail_rebuild)) {
		if (os.break_set_on_rebuild)
			os.fail_set = -1;
		return 0;
	}
	for (i = 0; i < UNITS; i++)
		os.live[i] = os.table[i];
	return 1;
}

static void heal(void)
{
	os.lock_busy = os.fail_set = os.fail_rebuild = 0;
	os.break_set_on_rebuild = 0;
}

/* Between driver calls: no lock held, no misuse seen, and exactly one
 * library reference held if and only if the map says so. */
static int settled(const struct zznet_txmap *map)
{
	return !os.violation && !os.locked && os.refs == (map->mmu != NULL);
}

/* Table and live mapping both hold the original flags, plus `bit` on the
 * slot units and nowhere else. */
static int mapped(uint32_t bit)
{
	int i;

	for (i = 0; i < UNITS; i++) {
		uint32_t want = os.orig[i] | (i == 2 || i == 3 ? bit : 0);

		if (os.table[i] != want || os.live[i] != want)
			return 0;
	}
	return 1;
}

static int test_install_and_restore(void)
{
	static const struct {
		int type;
		uint32_t page_size, bit;
	} cpu[] = {
		{ '4', 4096, MODE_040 }, { '4', 8192, MODE_040 },
		{ '6', 4096, MODE_060 }, { '6', 8192, MODE_060 },
	};
	unsigned i;

	for (i = 0; i < sizeof(cpu) / sizeof(cpu[0]); i++) {
		struct zznet_txmap map = {0};

		os_reset(cpu[i].type, cpu[i].page_size, MAP_PLAIN);
		zznet_txmap_open(&map, 1, SLOTS_AT);
		CHECK(settled(&map) && map.mmu != NULL && mapped(cpu[i].bit));

		/* A different user changes its own flag while the device is open. */
		os_unit(2, MAP_PLAIN | BIT(24));
		os.table[2] |= cpu[i].bit;
		os.live[2] |= cpu[i].bit;
		zznet_txmap_close(&map, SLOTS_AT);
		CHECK(settled(&map) && map.mmu == NULL && mapped(0));
		zznet_txmap_close(&map, SLOTS_AT);
		CHECK(settled(&map) && map.mmu == NULL && mapped(0));
	}
	return EXIT_SUCCESS;
}

static int skipped(int z2, uint32_t address)
{
	struct zznet_txmap map = {0};

	zznet_txmap_open(&map, z2, address);
	if (!settled(&map) || map.mmu != NULL || !mapped(0))
		return 0;
	zznet_txmap_close(&map, address);
	return settled(&map) && map.mmu == NULL && mapped(0);
}

static int test_skipped(void)
{
	static const int cpus[] = { '4', '6' };
	static const uint32_t refused[] = {
		MAP_PLAIN & ~MAP_CI,
		MAP_PLAIN | MODE_040,     /* already fast: not ours to undo */
		MAP_PLAIN | MODE_060,
		MAP_PLAIN | MAP_INVALID,
		MAP_PLAIN | MAP_WP,
		MAP_PLAIN | MAP_TT,
		MAP_PLAIN | MAP_SINGLEPAGE,
		MAP_PLAIN | MAP_COPYBACK,
	};
	static const uint32_t sizes[] = { 0, 1024, 16384, 32768 };
	unsigned c, i;

	for (c = 0; c < 2; c++) {
		int type = cpus[c];

		os_reset(type, 4096, MAP_PLAIN);
		CHECK(skipped(0, SLOTS_AT));              /* Zorro III */

		os_reset(type, 4096, MAP_PLAIN);
		os.unavailable = 1;
		CHECK(skipped(1, SLOTS_AT));

		os_reset(type, 4096, MAP_PLAIN);
		os.lock_busy = 1;
		CHECK(skipped(1, SLOTS_AT));

		for (i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
			os_reset(type, sizes[i], MAP_PLAIN);
			CHECK(skipped(1, SLOTS_AT));
		}

		os_reset(type, 4096, MAP_PLAIN);
		CHECK(skipped(1, SLOTS_AT + 2048));
		os_reset(type, 8192, MAP_PLAIN);
		CHECK(skipped(1, SLOTS_AT + 4096));

		for (i = 0; i < sizeof(refused) / sizeof(refused[0]); i++) {
			os_reset(type, 4096, refused[i]);
			CHECK(skipped(1, SLOTS_AT));
			os_reset(type, 8192, refused[i]);
			CHECK(skipped(1, SLOTS_AT));
			/* Mixed: only one of the two slot pages disqualifies. */
			os_reset(type, 4096, MAP_PLAIN);
			os_unit(2, refused[i]);
			CHECK(skipped(1, SLOTS_AT));
			os_reset(type, 4096, MAP_PLAIN);
			os_unit(3, refused[i]);
			CHECK(skipped(1, SLOTS_AT));
		}
	}

	os_reset('3', 4096, MAP_PLAIN);
	CHECK(skipped(1, SLOTS_AT));
	os_reset(0, 4096, MAP_PLAIN);
	CHECK(skipped(1, SLOTS_AT));
	return EXIT_SUCCESS;
}

static int test_install_rollback(void)
{
	static const uint32_t sizes[] = { 4096, 8192 };
	unsigned i;
	int rebuild;

	for (i = 0; i < 2; i++)
		for (rebuild = 0; rebuild < 2; rebuild++) {
			struct zznet_txmap map = {0};

			os_reset('4', sizes[i], MAP_PLAIN);
			if (rebuild)
				os.fail_rebuild = 1;
			else
				os.fail_set = 1;
			zznet_txmap_open(&map, 1, SLOTS_AT);
			CHECK(settled(&map) && map.mmu == NULL && mapped(0));
		}
	return EXIT_SUCCESS;
}

static int recover(struct zznet_txmap *map, int reopen)
{
	heal();
	if (reopen) {
		zznet_txmap_open(map, 1, SLOTS_AT);
		if (!settled(map) || map->mmu || !mapped(0))
			return 0;
	}
	zznet_txmap_close(map, SLOTS_AT);
	return settled(map) && map->mmu == NULL && mapped(0);
}

static int test_rollback_failure(void)
{
	int reopen, set;

	for (reopen = 0; reopen < 2; reopen++)
		for (set = 0; set < 2; set++) {
			struct zznet_txmap map = {0};

			os_reset('6', 4096, MAP_PLAIN);
			if (set) {
				os.fail_rebuild = 1;
				os.break_set_on_rebuild = 1;
			} else {
				os.fail_rebuild = -1;
			}
			zznet_txmap_open(&map, 1, SLOTS_AT);
			CHECK(settled(&map) && map.mmu != NULL);
			CHECK(recover(&map, reopen));
		}
	return EXIT_SUCCESS;
}

static int test_restore_failure(void)
{
	static const uint32_t sizes[] = { 4096, 8192 };
	enum { SET, REBUILD, LOCK, FAILURES };
	unsigned i;
	int reopen, failure;

	for (i = 0; i < 2; i++)
		for (reopen = 0; reopen < 2; reopen++)
			for (failure = 0; failure < FAILURES; failure++) {
				struct zznet_txmap map = {0};

				os_reset('6', sizes[i], MAP_PLAIN);
				zznet_txmap_open(&map, 1, SLOTS_AT);
				CHECK(map.mmu != NULL && mapped(MODE_060));

				if (failure == SET)
					os.fail_set = -1;
				else if (failure == REBUILD)
					os.fail_rebuild = -1;
				else
					os.lock_busy = 1;
				zznet_txmap_close(&map, SLOTS_AT);
				CHECK(settled(&map) && map.mmu != NULL);
				zznet_txmap_close(&map, SLOTS_AT);
				CHECK(settled(&map) && map.mmu != NULL);
				zznet_txmap_open(&map, 1, SLOTS_AT);
				CHECK(settled(&map) && map.mmu != NULL);

				CHECK(recover(&map, reopen));
			}
	return EXIT_SUCCESS;
}

int main(void)
{
	if (test_install_and_restore() != EXIT_SUCCESS ||
	    test_skipped() != EXIT_SUCCESS ||
	    test_install_rollback() != EXIT_SUCCESS ||
	    test_rollback_failure() != EXIT_SUCCESS ||
	    test_restore_failure() != EXIT_SUCCESS)
		return EXIT_FAILURE;

	printf("txmap_test: all checks passed\n");
	return EXIT_SUCCESS;
}
