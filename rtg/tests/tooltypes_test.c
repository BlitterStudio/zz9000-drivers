/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Renamed monitor ToolTypes: icons with the old, the new or both names. */
#include <stdio.h>
#include <string.h>

#include "tooltypes.h"

static int failures;

static void check(int line, const char *actual, const char *expected)
{
	if (actual == expected ||
		(actual && expected && strcmp(actual, expected) == 0))
		return;
	printf("FAIL line %d: got %s, expected %s\n", line,
		actual ? actual : "(unset)", expected ? expected : "(unset)");
	failures++;
}

/* expected is the value the driver reads, NULL if the option is unset. */
#define CHECK(name, old_name, expected, ...) do { \
		char *tool_types[] = { __VA_ARGS__, NULL }; \
		check(__LINE__, \
			tooltype_value_renamed(tool_types, name, old_name), \
			expected); \
	} while (0)

#define CHECK_RENAMED(NEW, OLD) do { \
		CHECK(NEW, OLD, NULL, "VIDEOPIP=NO"); \
		CHECK(NEW, OLD, "NO", NEW "=NO"); \
		CHECK(NEW, OLD, "NO", OLD "=NO"); \
		CHECK(NEW, OLD, "NO", NEW "=NO", OLD "=YES"); \
		CHECK(NEW, OLD, "NO", OLD "=YES", NEW "=NO"); \
		CHECK(NEW, OLD, "", NEW, OLD "=NO"); \
		CHECK(NEW, OLD, "", OLD "=NO", NEW); \
		CHECK(NEW, OLD, "", NEW "=", OLD "=NO"); \
		CHECK(NEW, OLD, "", OLD "=NO", NEW "="); \
		CHECK(NEW, OLD, "", OLD); \
		CHECK(NEW, OLD, "", OLD "="); \
		/* Workbench disables a ToolType with parentheses. */ \
		CHECK(NEW, OLD, "NO", "(" NEW "=YES)", OLD "=NO"); \
		CHECK(NEW, OLD, "NO", NEW "=NO", "(" OLD "=YES)"); \
		CHECK(NEW, OLD, NULL, "(" NEW ")", "(" OLD "=NO)"); \
		CHECK(NEW, OLD, NULL, NEW "X=NO", OLD "X=NO"); \
	} while (0)

int main(void)
{
	CHECK_RENAMED(ZZ_TT_OFFSCREEN, ZZ_TT_OFFSCREEN_OLD);
	CHECK_RENAMED(ZZ_TT_NTSC, ZZ_TT_NTSC_OLD);
	CHECK_RENAMED(ZZ_TT_800, ZZ_TT_800_OLD);

	/* The names users type, in any case. */
	CHECK(ZZ_TT_OFFSCREEN, ZZ_TT_OFFSCREEN_OLD, "no",
		"offscreenbitmaps=yes", "Offscreen=no");
	CHECK(ZZ_TT_OFFSCREEN, ZZ_TT_OFFSCREEN_OLD, "no",
		"OffScreenBitmaps=no");
	CHECK(ZZ_TT_NTSC, ZZ_TT_NTSC_OLD, "no",
		"zz9000-ns-vsync-ntsc=yes", "Zz9000-Ns-Ntsc=no");
	CHECK(ZZ_TT_NTSC, ZZ_TT_NTSC_OLD, "no",
		"zz9000-ns-vsync-ntsc=no");
	CHECK(ZZ_TT_800, ZZ_TT_800_OLD, "no",
		"zz9000-vcap-800X600=yes", "Zz9000-800X600=no");
	CHECK(ZZ_TT_800, ZZ_TT_800_OLD, "no",
		"zz9000-vcap-800X600=no");

	/* The PAL switch is not the NTSC one. */
	CHECK(ZZ_TT_NTSC, ZZ_TT_NTSC_OLD, NULL, "ZZ9000-NS-VSYNC=YES");

	if (failures)
		return 1;
	printf("tooltypes_test: ok\n");
	return 0;
}
