#include <stdint.h>
#include <stdio.h>

#include "../vblank_irq.h"

static int failures;
static int checks;

#define CHECK(cond) do { \
	checks++; \
	if (!(cond)) { \
		failures++; \
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
	} \
} while (0)

static void test_one_shot(void)
{
	volatile uint32_t state = ZZ_VBLANK_OFF;
	volatile uint16_t config = 0;

	CHECK(zz_vblank_request(&state, &config, 1) == 0);
	CHECK(state == ZZ_VBLANK_ARMED && config == 0x82);
	config = 0;
	CHECK(zz_vblank_request(&state, &config, 1) == 1);
	CHECK(state == ZZ_VBLANK_ARMED && config == 0x82);

	config = 0x03;
	CHECK(zz_vblank_take(&state, &config) == 0);
	CHECK(state == ZZ_VBLANK_ARMED && config == 0x03);
	config = 0x07;
	CHECK(zz_vblank_take(&state, &config) == 1);
	CHECK(state == ZZ_VBLANK_OFF && config == 0x80);

	/* A later vblank belongs to someone else until we rearm. */
	config = 0x04;
	CHECK(zz_vblank_take(&state, &config) == 0);
	CHECK(state == ZZ_VBLANK_OFF && config == 0x04);
	CHECK(zz_vblank_request(&state, &config, 0) == 0);
	CHECK(state == ZZ_VBLANK_OFF && config == 0x04);
}

static void test_retrace_before_rtg_switch(void)
{
	volatile uint32_t state = ZZ_VBLANK_OFF;
	volatile uint16_t config = 0;

	/* Leave RTG with a request still armed. P96 also sends a disable
	 * after SetSwitch(FALSE); neither it nor the ISR owns native IRQs. */
	CHECK(zz_vblank_request(&state, &config, 1) == 0);
	CHECK(zz_vblank_request(&state, &config, 0) == 1);
	CHECK(config == 0x80);
	config = 0x04;
	CHECK(zz_vblank_request(&state, &config, 0) == 0);
	CHECK(zz_vblank_take(&state, &config) == 0);
	CHECK(config == 0x04);

	/* rtg.library 43.756 queues a waiter before SetSwitch(TRUE).
	 * No visibility change can occur until this retrace wakes it. */
	config = 0;
	CHECK(zz_vblank_request(&state, &config, 1) == 0);
	CHECK(config == 0x82);
	config = 0x04;
	CHECK(zz_vblank_take(&state, &config) == 1);
	CHECK(state == ZZ_VBLANK_OFF && config == 0x80);
}

int main(void)
{
	test_one_shot();
	test_retrace_before_rtg_switch();

	if (failures) {
		printf("%d of %d vblank IRQ checks failed\n", failures, checks);
		return 1;
	}
	printf("all %d vblank IRQ checks passed\n", checks);
	return 0;
}
