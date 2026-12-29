/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Installer helper. Installer's gettooltype returns an empty string for
 * both a missing key and a bare flag, which the card treats as enabled. */
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/icon.h>
#include <workbench/workbench.h>
#include <stdlib.h>
#include <string.h>
#include "tooltypes.h"

struct Library *IconBase;

static const struct {
	const char *old_name;
	const char *name;
} aliases[] = {
	{ ZZ_TT_OFFSCREEN_OLD, ZZ_TT_OFFSCREEN },
	{ ZZ_TT_NTSC_OLD, ZZ_TT_NTSC },
	{ ZZ_TT_800_OLD, ZZ_TT_800 }
};
#define ALIAS_COUNT (sizeof(aliases) / sizeof(aliases[0]))

static int migrate(STRPTR path, struct DiskObject *icon)
{
	char **original = (char **)icon->do_ToolTypes;
	char *renamed[ALIAS_COUNT] = { NULL };
	size_t count = 0, out = 0;
	int result = RETURN_ERROR;

	size_t i;
	for (i = 0; i < ALIAS_COUNT; ++i)
		if (tooltype_value(original, aliases[i].old_name))
			break;
	if (i == ALIAS_COUNT)
		return RETURN_OK;

	while (original[count])
		++count;
	char **updated = malloc((count + 1) * sizeof(*updated));
	if (!updated)
		return RETURN_FAIL;

	for (size_t j = 0; j < count; ++j) {
		const char *entry = original[j];
		for (i = 0; i < ALIAS_COUNT; ++i)
			if (tooltype_name_matches(entry, aliases[i].old_name))
				break;
		if (i == ALIAS_COUNT) {
			updated[out++] = original[j];
			continue;
		}

		/* A short key anywhere wins. Otherwise keep the first active
		 * long key, just as the driver does. Drop shadowed long keys so
		 * selecting Use default in P96Prefs cannot reactivate one. */
		const char *name = aliases[i].name;
		if (renamed[i] || tooltype_value(original, name))
			continue;
		const char *suffix = entry + strlen(aliases[i].old_name);
		if (!*suffix || !suffix[1])
			suffix = "=YES";
		renamed[i] = malloc(strlen(name) + strlen(suffix) + 1);
		if (!renamed[i])
			goto done;
		strcpy(renamed[i], name);
		strcat(renamed[i], suffix);
		updated[out++] = renamed[i];
	}
	updated[out] = NULL;
	icon->do_ToolTypes = (STRPTR *)updated;
	if (PutDiskObject(path, icon))
		result = RETURN_OK;
	icon->do_ToolTypes = (STRPTR *)original;

done:
	for (i = 0; i < ALIAS_COUNT; ++i)
		free(renamed[i]);
	free(updated);
	return result;
}

int main(int argc, char **argv)
{
	if (argc != 2)
		return RETURN_FAIL;
	IconBase = OpenLibrary((CONST_STRPTR)"icon.library", 37);
	if (!IconBase)
		return RETURN_FAIL;

	STRPTR path = (STRPTR)argv[1];
	struct DiskObject *icon = GetDiskObject(path);
	int result = RETURN_ERROR;
	if (icon) {
		result = migrate(path, icon);
		FreeDiskObject(icon);
	}
	CloseLibrary(IconBase);
	return result;
}
