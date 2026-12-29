/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Matching of monitor icon ToolTypes ("NAME=VALUE" strings). */
#ifndef ZZ9000_TOOLTYPES_H
#define ZZ9000_TOOLTYPES_H

#include <stddef.h>

/* ToolTypes with a shorter name since ZZ9000.card 2.17, and the names they had
 * before, which monitor icons may still carry. */
#define ZZ_TT_OFFSCREEN     "OFFSCREEN"
#define ZZ_TT_OFFSCREEN_OLD "OFFSCREENBITMAPS"
#define ZZ_TT_NTSC          "ZZ9000-NS-NTSC"
#define ZZ_TT_NTSC_OLD      "ZZ9000-NS-VSYNC-NTSC"
#define ZZ_TT_800           "ZZ9000-800x600"
#define ZZ_TT_800_OLD       "ZZ9000-VCAP-800x600"

/* No "inline": GCC would then copy the matching into InitCard once for every
 * ToolType it looks up. */
#define ZZ_TOOLTYPE_FN static __attribute__((unused))

ZZ_TOOLTYPE_FN int chars_equal_ci(char a, char b) {
	if (a >= 'a' && a <= 'z')
		a -= ('a' - 'A');
	if (b >= 'a' && b <= 'z')
		b -= ('a' - 'A');

	return a == b;
}

ZZ_TOOLTYPE_FN int string_equal_ci(const char *a, const char *b) {
	if (!a || !b)
		return 0;

	while (*a && *b) {
		if (!chars_equal_ci(*a, *b))
			return 0;
		a++;
		b++;
	}

	return *a == *b;
}

ZZ_TOOLTYPE_FN int tooltype_name_matches(const char *entry, const char *name) {
	const char *p = entry;

	if (!entry || !name)
		return 0;

	while (*name && *p && *p != '=') {
		if (!chars_equal_ci(*p, *name))
			return 0;
		p++;
		name++;
	}

	return *name == 0 && (*p == 0 || *p == '=');
}

ZZ_TOOLTYPE_FN const char *tooltype_value(char **tool_types, const char *name) {
	if (!tool_types)
		return NULL;

	while (*tool_types) {
		const char *entry = *tool_types;
		if (tooltype_name_matches(entry, name)) {
			while (*entry && *entry != '=')
				entry++;
			return (*entry == '=') ? entry + 1 : "";
		}
		tool_types++;
	}

	return NULL;
}

/* The value of a renamed ToolType. The new name wins wherever it stands in the
 * icon, also without a value. */
ZZ_TOOLTYPE_FN const char *tooltype_value_renamed(char **tool_types,
		const char *name, const char *old_name) {
	const char *value = tooltype_value(tool_types, name);

	return value ? value : tooltype_value(tool_types, old_name);
}

ZZ_TOOLTYPE_FN int value_is_false(const char *value) {
	return value &&
		(string_equal_ci(value, "NO") ||
		 string_equal_ci(value, "FALSE") ||
		 string_equal_ci(value, "OFF") ||
		 string_equal_ci(value, "0"));
}

ZZ_TOOLTYPE_FN int value_is_true(const char *value) {
	return !value || *value == 0 ||
		string_equal_ci(value, "YES") ||
		string_equal_ci(value, "TRUE") ||
		string_equal_ci(value, "ON") ||
		string_equal_ci(value, "1");
}

#endif
