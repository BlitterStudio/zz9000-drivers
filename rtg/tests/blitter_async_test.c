#include <stdint.h>
#include <stdio.h>

/* A card with a queue, and other tasks that run at the points named. */
static int queued;
static void (*before_write)(void), (*after_write)(void);
static void (*before_read)(void), (*after_read)(void);

static void run_once(void (**task)(void))
{
	void (*now)(void) = *task;

	*task = 0;
	if (now)
		now();
}

#define ZZ_BLITTER_OP_WRITE(reg, op) do { \
		run_once(&before_write); \
		*(reg) = (op); \
		queued++; \
		run_once(&after_write); \
	} while (0)
#define ZZ_BLITTER_STATE_READ(reg) do { \
		run_once(&before_read); \
		(void)*(reg); \
		queued = 0; \
		reads++; \
		run_once(&after_read); \
	} while (0)
static int reads;

#include "blitter_async.h"

static int failures;
static struct ZZBlitterQueue queue;
static volatile uint16_t dma_op;
static volatile uint32_t state_reg;

static void expect(const char *name, int actual, int expected)
{
	if (!actual == !expected)
		return;
	printf("FAIL %s: got %d, expected %d\n", name, !!actual, !!expected);
	failures++;
}

static int wanted(char *tooltype, int env_disabled)
{
	char *tool_types[] = { "ZZ9000-BEAMSYNC=YES", tooltype, NULL };

	return zz_blitter_async_wanted(tool_types, env_disabled);
}

static void submit(void)
{
	zz_blitter_async_submit(&queue, &dma_op, 3);
}

static void wait_drawn(void)
{
	zz_blitter_async_wait(&queue, &state_reg);
}

/* A second task's wait: nothing sent before it may be queued afterwards. */
static void other_task_waits(void)
{
	wait_drawn();
	expect("another task's wait leaves nothing queued", queued, 0);
}

static void test_waits(void)
{
	wait_drawn();
	expect("nothing sent, no read", reads, 0);

	submit();
	wait_drawn();
	expect("a sent operation is waited for", queued, 0);
	wait_drawn();
	expect("one read for one wait", reads == 1, 1);

	before_write = other_task_waits;
	submit();
	wait_drawn();
	expect("a wait before the write does not hide the operation", queued, 0);

	after_write = other_task_waits;
	submit();
	wait_drawn();

	submit();
	after_read = submit;
	wait_drawn();
	wait_drawn();
	expect("an operation sent during a read is waited for next", queued, 0);

	submit();
	before_read = other_task_waits;
	wait_drawn();
}

int main(void)
{
	test_waits();
	/* The driver waits in WaitBlitter only after this confirmation. */
	expect("firmware has it and it is on",
		zz_blitter_async_confirmed(0x42410001UL), 1);
	expect("firmware has it but left it off",
		zz_blitter_async_confirmed(0x42410000UL), 0);
	expect("firmware without the register reads zero",
		zz_blitter_async_confirmed(0x00000000UL), 0);
	expect("floating bus", zz_blitter_async_confirmed(0xffffffffUL), 0);
	expect("magic in the wrong half",
		zz_blitter_async_confirmed(0x00014241UL), 0);

	expect("on by default", zz_blitter_async_wanted(NULL, 0), 1);
	expect("ENV turns it off", zz_blitter_async_wanted(NULL, 1), 0);
	expect("ToolType NO", wanted("ASYNCBLIT=NO", 0), 0);
	expect("ToolType off, lower case", wanted("asyncblit=off", 0), 0);
	expect("ToolType 0", wanted("ASYNCBLIT=0", 0), 0);
	expect("ToolType YES wins over ENV", wanted("ASYNCBLIT=YES", 1), 1);
	expect("bare ToolType is on", wanted("ASYNCBLIT", 1), 1);
	expect("disabled ToolType is ignored", wanted("(ASYNCBLIT=NO)", 0), 1);
	expect("longer name is another ToolType",
		wanted("ASYNCBLITTER=NO", 0), 1);

	if (failures)
		return 1;
	printf("all blitter async tests passed\n");
	return 0;
}
