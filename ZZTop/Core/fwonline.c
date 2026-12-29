/*
 * ZZTop online firmware update (see fwonline.h).
 * Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <exec/types.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <dos/var.h>
#include <proto/exec.h>
#include <proto/dos.h>

#include <stdio.h>
#include <string.h>

#include "board.h"
#include "fw_identity.h"
#include "fwonline.h"
#include "https.h"

#define RELEASES_URL "https://api.github.com/repos/" FWONLINE_REPO "/releases"
#define PAGE_SIZE 5
#define DOWNLOAD_URL "https://github.com/" FWONLINE_REPO "/releases/download/"
#define DRIVERS_REPO "BlitterStudio/zz9000-drivers"
#define DRIVERS_TAG_URL \
	"https://api.github.com/repos/" DRIVERS_REPO "/releases/tags/"
#define DRIVERS_DOWNLOAD_URL \
	"https://github.com/" DRIVERS_REPO "/releases/download/"
#define JSON_MAX 65536UL
#define INSTALLED_VAR "ZZTopFirmware"
/* Report download progress at most once per this many bytes. */
#define PROGRESS_STEP 16384UL

/* Every sink context starts with the caller's hooks, so one adapter
 * serves all requests. */
struct sink_base {
	const struct fwonline_hooks *hooks;
};

static int keep_running(void *ctx)
{
	const struct fwonline_hooks *hooks = ((struct sink_base *)ctx)->hooks;

	return !hooks->keep_running || hooks->keep_running(hooks->ctx);
}

/* Describe an HTTPS failure in `msg`; `what` names the request. */
static void describe_failure(enum https_result result, int status,
	const char *err, const char *what, char *msg, ULONG size)
{
	if (result == HTTPS_HTTP_STATUS && status == 403)
		snprintf(msg, size, "GitHub refused the %s (rate limit); try "
			"again later", what);
	else if (result == HTTPS_HTTP_STATUS)
		snprintf(msg, size, "GitHub answered the %s with HTTP %d", what,
			status);
	else
		snprintf(msg, size, "%s", err[0] ? err : "Network error");
}

/* --- Installed version ---------------------------------------------- */

/* Only legacy boards need the saved patch-level hint. A saved RC tag
 * cannot tell us which candidate is actually running. */
static void installed_version(struct fwrel_version *out, BOOL *patch_known)
{
	char tag[32];
	struct fwrel_version recorded;

	*out = board_fw_version();
	*patch_known = board.fw_patch_known;
	if (*patch_known)
		return;
	if (GetVar((STRPTR)INSTALLED_VAR, (STRPTR)tag, sizeof(tag),
			GVF_GLOBAL_ONLY) > 0 &&
	    fwrel_parse_tag(tag, &recorded) && !recorded.rc &&
	    recorded.major == out->major && recorded.minor == out->minor) {
		out->patch = recorded.patch;
		*patch_known = TRUE;
	}
}

void fwonline_record_install(const char *tag)
{
	if (tag)
		SetVar((STRPTR)INSTALLED_VAR, (STRPTR)tag, -1,
			GVF_GLOBAL_ONLY | GVF_SAVE_VAR);
	else
		DeleteVar((STRPTR)INSTALLED_VAR, GVF_GLOBAL_ONLY | GVF_SAVE_VAR);
}

/* --- Release check -------------------------------------------------- */

struct check_sink {
	struct sink_base base;
	struct fwrel_list list;
	BOOL include_rc;
};

/* Reuse the same 64 KiB for each release, even across list pages. */
static int check_data(void *ctx, const UBYTE *data, ULONG len)
{
	struct check_sink *s = ctx;

	if (s->include_rc)
		fwrel_list_feed(&s->list, data, len);
	else
		fwrel_json_buf_add(&s->list.object, data, len);
	return 0;
}

static BOOL query_releases(int variant, struct check_sink *s, char *storage,
	struct fwonline_release *out, BOOL *cancelled, char *msg, ULONG size)
{
	struct https_sink sink = { NULL, check_data, keep_running, s };
	char url[sizeof(RELEASES_URL) + 48] = RELEASES_URL "/latest";
	char err[160];
	unsigned page = 1;

	do {
		struct fwonline_release candidate;
		enum fwrel_release_result parsed;
		enum https_result result;
		int status, listed;

		fwrel_list_init(&s->list, storage, JSON_MAX, variant);
		if (s->include_rc)
			snprintf(url, sizeof(url), RELEASES_URL "?per_page=%u&page=%u",
				(unsigned)PAGE_SIZE, page++);
		result = https_get(url, "application/vnd.github+json", &sink,
			&status, err, sizeof(err));
		if (result != HTTPS_OK) {
			if (result == HTTPS_CANCELLED) {
				*cancelled = TRUE;
				snprintf(msg, size, "%s", "Check cancelled");
			} else if (result == HTTPS_HTTP_STATUS && status == 404)
				snprintf(msg, size, "%s", "No firmware release is published");
			else
				describe_failure(result, status, err, "release query", msg, size);
			return FALSE;
		}

		if (s->include_rc)
			parsed = fwrel_list_finish(&s->list, candidate.tag,
				sizeof(candidate.tag), &candidate.version, &listed);
		else
			parsed = fwrel_release_read(&s->list.object, variant, candidate.tag,
				sizeof(candidate.tag), &candidate.version, &listed);
		switch (parsed) {
		case FWREL_RELEASE_TOO_LARGE:
			snprintf(msg, size, "%s", "Incomplete or oversized release data");
			return FALSE;
		case FWREL_RELEASE_BAD_TAG:
			snprintf(msg, size, "Unexpected release tag: %s", candidate.tag);
			return FALSE;
		case FWREL_RELEASE_NO_TAG:
			break;
		case FWREL_RELEASE_OK:
			if (!out->tag[0] || fwrel_compare(&out->version, 1, 1,
					&candidate.version) == FWREL_NEWER) {
				strcpy(out->tag, candidate.tag);
				out->version = candidate.version;
				out->asset_listed = listed != 0;
			}
			break;
		}
		/* GitHub lists newest first. Include the stable release preceding
		 * the current run of candidates, even if it is on another page. */
	} while (s->include_rc && !s->list.has_stable && s->list.count == PAGE_SIZE);
	if (!out->tag[0]) {
		snprintf(msg, size, "%s", "No firmware release found");
		return FALSE;
	}
	return TRUE;
}

BOOL fwonline_check(int variant, BOOL include_rc, const struct fwonline_hooks *hooks,
	struct fwonline_release *out, BOOL *cancelled, char *msg, ULONG size)
{
	struct check_sink s;
	struct fwrel_version installed;
	BOOL patch_known, ok;
	char *storage = AllocVec(JSON_MAX, MEMF_ANY);

	*cancelled = FALSE;
	memset(out, 0, sizeof(*out));
	if (!storage) {
		snprintf(msg, size, "%s", "Not enough memory");
		return FALSE;
	}
	s.base.hooks = hooks;
	s.include_rc = include_rc;
	ok = query_releases(variant, &s, storage, out, cancelled, msg, size);
	FreeVec(storage);
	if (ok) {
		installed_version(&installed, &patch_known);
		out->compare = fwrel_compare(&installed, patch_known,
			board.fw_build[0] != '\0', &out->version);
		/* A bare version on the card can also be a development build
		 * or an RC newer than ZZTop. Do not rank it as the final release. */
		if (out->version.rc && !installed.rc && board.fw_build[0] &&
		    installed.major == out->version.major &&
		    installed.minor == out->version.minor &&
		    installed.patch == out->version.patch)
			out->compare = FWREL_RC_UNKNOWN;
	}
	return ok;
}

/* --- Download ------------------------------------------------------- */

/* Byte counting shared by the firmware and drivers downloads. */
struct transfer_sink {
	struct sink_base base;
	ULONG received;
	ULONG reported;
	LONG total;
};

struct download_sink {
	struct transfer_sink transfer;
	struct fwrel_zip *zip;
	struct fwrel_stamp stamp;
	BOOL candidate;
	BOOL scan_boot;
	BPTR file;
	char directory[256];
	int zip_result;
};

static BOOL bundle_directory(const char *boot_path, char *directory,
	ULONG directory_size)
{
	const char *last;
	ULONG len;

	if (!boot_path)
		return FALSE;
	last = strrchr(boot_path, '/');
	if (!last)
		return FALSE;
	len = (ULONG)(last - boot_path);
	if (len == 0 || len >= directory_size)
		return FALSE;
	memcpy(directory, boot_path, len);
	directory[len] = '\0';
	return TRUE;
}

/* Remove only files inside a private download drawer whose BOOT.bin path we
 * created. This leaves no online payload behind after any outcome. */
void fwonline_remove_bundle(const char *boot_path)
{
	char directory[256];
	char module_directory[256];
	char member[256];
	BPTR lock;
	struct FileInfoBlock *fib;

	if (!bundle_directory(boot_path, directory, sizeof(directory)))
		return;
	/* A cut-off path could name a different drawer: delete nothing then. */
	if ((ULONG)snprintf(module_directory, sizeof(module_directory), "%s/ZZ9K",
			directory) >= sizeof(module_directory))
		return;
	lock = Lock((CONST_STRPTR)module_directory, ACCESS_READ);
	if (lock) {
		fib = AllocVec(sizeof(*fib), MEMF_ANY);
		if (fib && Examine(lock, fib)) {
			while (ExNext(lock, fib)) {
				if (fib->fib_DirEntryType >= 0)
					continue;
				if ((ULONG)snprintf(member, sizeof(member), "%s/%s",
						module_directory, fib->fib_FileName) >= sizeof(member))
					continue;
				DeleteFile((CONST_STRPTR)member);
			}
		}
		if (fib)
			FreeVec(fib);
		UnLock(lock);
	}
	DeleteFile((CONST_STRPTR)module_directory);
	DeleteFile((CONST_STRPTR)boot_path);
	DeleteFile((CONST_STRPTR)directory);
}

static BOOL make_bundle_directory(char *boot_path, ULONG boot_path_size,
	char *directory, ULONG directory_size)
{
	struct DateStamp stamp;
	BPTR created = 0;
	ULONG attempt;

	DateStamp(&stamp);
	for (attempt = 0; attempt < 16; attempt++) {
		snprintf(directory, directory_size,
			"T:ZZTop-fw-%08lx-%08lx-%08lx-%02lx",
			(unsigned long)stamp.ds_Days, (unsigned long)stamp.ds_Minute,
			(unsigned long)stamp.ds_Tick, (unsigned long)attempt);
		if (strlen(directory) >= directory_size ||
			strlen(directory) + sizeof("/BOOT.bin") > boot_path_size)
			return FALSE;
		created = CreateDir((CONST_STRPTR)directory);
		if (created)
			break;
	}
	if (!created)
		return FALSE;
	UnLock(created);
	snprintf(boot_path, boot_path_size, "%s/BOOT.bin", directory);
	return TRUE;
}

static int begin_bundle_entry(void *ctx, const char *path)
{
	struct download_sink *s = ctx;
	char target[256];
	char module_directory[256];
	BPTR lock;

	if (s->file ||
		snprintf(target, sizeof(target), "%s/%s", s->directory, path) >=
			(int)sizeof(target))
		return -1;
	s->scan_boot = strcmp(path, "BOOT.bin") == 0;
	if (!s->scan_boot) {
		if (snprintf(module_directory, sizeof(module_directory), "%s/ZZ9K",
			s->directory) >= (int)sizeof(module_directory))
			return -1;
		lock = Lock((CONST_STRPTR)module_directory, ACCESS_READ);
		if (lock)
			UnLock(lock);
		else {
			lock = CreateDir((CONST_STRPTR)module_directory);
			if (!lock)
				return -1;
			UnLock(lock);
		}
	}
	s->file = Open((CONST_STRPTR)target, MODE_NEWFILE);
	return s->file ? 0 : -1;
}

static int write_bundle_entry(void *ctx, const uint8_t *data, size_t len)
{
	struct download_sink *s = ctx;

	if (s->candidate && s->scan_boot)
		fwrel_stamp_feed(&s->stamp, data, len);
	return !s->file || Write(s->file, (APTR)data, (LONG)len) != (LONG)len;
}

static int end_bundle_entry(void *ctx, const char *path)
{
	struct download_sink *s = ctx;

	(void)path;
	if (!s->file)
		return -1;
	Close(s->file);
	s->file = 0;
	return 0;
}

static int download_begin(void *ctx, LONG total)
{
	struct transfer_sink *t = ctx;

	t->total = total;
	if (t->base.hooks->progress)
		t->base.hooks->progress(t->base.hooks->ctx, 0, total);
	return 0;
}

static void count_received(struct transfer_sink *t, ULONG len)
{
	const struct fwonline_hooks *hooks = t->base.hooks;

	t->received += len;
	if (hooks->progress && t->received - t->reported >= PROGRESS_STEP) {
		t->reported = t->received;
		hooks->progress(hooks->ctx, t->received, t->total);
	}
}

static int download_data(void *ctx, const UBYTE *data, ULONG len)
{
	struct download_sink *s = ctx;

	count_received(&s->transfer, len);
	s->zip_result = fwrel_zip_feed(s->zip, data, len);
	if (s->zip_result == FWREL_ZIP_DONE)
		return HTTPS_SINK_DONE;
	return s->zip_result == FWREL_ZIP_MORE ? 0 : -1;
}

BOOL fwonline_download(const char *tag, int variant, char *boot_path,
	ULONG boot_path_size, const struct fwonline_hooks *hooks,
	BOOL *cancelled, char *msg, ULONG size)
{
	static char url[sizeof(DOWNLOAD_URL) + 160];
	struct download_sink s;
	struct fwrel_version v;
	struct https_sink sink;
	char asset[96];
	char err[160];
	enum https_result result;
	int status;
	BOOL ok = FALSE;

	*cancelled = FALSE;
	if (!boot_path || boot_path_size == 0 ||
		!fwrel_asset_name(tag, variant, asset, sizeof(asset))) {
		snprintf(msg, size, "%s", "No release image for this board");
		return FALSE;
	}
	boot_path[0] = '\0';
	snprintf(url, sizeof(url), "%s%s/%s", DOWNLOAD_URL, tag, asset);

	memset(&s, 0, sizeof(s));
	s.transfer.base.hooks = hooks;
	s.candidate = fwrel_parse_tag(tag, &v) && v.rc;
	s.transfer.total = -1;
	s.zip_result = FWREL_ZIP_MORE;
	if (!make_bundle_directory(boot_path, boot_path_size, s.directory,
		sizeof(s.directory))) {
		snprintf(msg, size, "%s", "Cannot create temporary directory in T:");
		return FALSE;
	}
	s.zip = fwrel_zip_new_bundle(begin_bundle_entry, write_bundle_entry,
		end_bundle_entry, &s);
	if (!s.zip) {
		snprintf(msg, size, "%s", "Not enough memory");
		fwonline_remove_bundle(boot_path);
		boot_path[0] = '\0';
		return FALSE;
	}
	sink.begin = download_begin;
	sink.data = download_data;
	sink.keep_running = keep_running;
	sink.ctx = &s;
	result = https_get(url, "application/octet-stream", &sink, &status,
		err, sizeof(err));
	if (s.file)
		Close(s.file);

	if (result == HTTPS_STOPPED && s.zip_result == FWREL_ZIP_DONE) {
		if (s.stamp.complete &&
			!fwrel_running_rc(v.major, v.minor, v.patch, s.stamp.build))
			board_record_candidate(s.stamp.build, tag);
		ok = TRUE;
	} else if (result == HTTPS_CANCELLED) {
		*cancelled = TRUE;
		snprintf(msg, size, "%s", "Download cancelled");
	} else if (result == HTTPS_HTTP_STATUS && status == 404) {
		snprintf(msg, size, "%s has no %s image", tag,
			fwrel_variant_name(variant));
	} else if (result == HTTPS_SINK_FAILED || result == HTTPS_OK) {
		snprintf(msg, size, "Downloaded bundle rejected: %s",
			s.zip_result == FWREL_ZIP_ERR_WRITE ?
			"cannot write it (is the disk full?)" :
			fwrel_zip_strerror(s.zip_result));
	} else {
		describe_failure(result, status, err, "download", msg, size);
	}
	fwrel_zip_free(s.zip);
	if (!ok) {
		fwonline_remove_bundle(boot_path);
		boot_path[0] = '\0';
	}
	return ok;
}

/* --- Drivers archive ------------------------------------------------ */

struct drivers_sink {
	struct transfer_sink transfer;
	struct fwrel_sha256 sha256;
	BPTR file;
	ULONG size;              /* published asset size */
	BOOL write_failed;
};

/* Look up the drivers archive published under exactly `tag`. */
static BOOL query_drivers_asset(const char *tag,
	const struct fwonline_hooks *hooks, struct fwrel_driver_asset *asset,
	BOOL *cancelled, char *msg, ULONG size)
{
	struct check_sink s;
	struct https_sink sink = { NULL, check_data, keep_running, &s };
	char url[sizeof(DRIVERS_TAG_URL) + 32];
	char err[160];
	enum https_result result;
	int status;
	BOOL ok = FALSE;
	char *storage = AllocVec(JSON_MAX, MEMF_ANY);

	if (!storage) {
		snprintf(msg, size, "%s", "Not enough memory");
		return FALSE;
	}
	s.base.hooks = hooks;
	s.include_rc = FALSE;    /* one release object, not the list */
	fwrel_list_init(&s.list, storage, JSON_MAX, 0);
	snprintf(url, sizeof(url), "%s%s", DRIVERS_TAG_URL, tag);
	result = https_get(url, "application/vnd.github+json", &sink, &status,
		err, sizeof(err));
	if (result == HTTPS_CANCELLED) {
		*cancelled = TRUE;
		snprintf(msg, size, "%s", "Download cancelled");
	} else if (result == HTTPS_HTTP_STATUS && status == 404) {
		snprintf(msg, size, "No drivers release is published for %s", tag);
	} else if (result != HTTPS_OK) {
		describe_failure(result, status, err, "drivers release query", msg,
			size);
	} else if (fwrel_driver_asset_read(&s.list.object, tag, asset)) {
		ok = TRUE;
	} else if (s.list.object.cut) {
		snprintf(msg, size, "%s", "Incomplete or oversized release data");
	} else {
		snprintf(msg, size, "Drivers release %s has no verifiable archive",
			tag);
	}
	FreeVec(storage);
	return ok;
}

static int drivers_begin(void *ctx, LONG total)
{
	struct drivers_sink *s = ctx;

	if (total >= 0 && (ULONG)total != s->size)
		return -1;
	return download_begin(ctx, (LONG)s->size);
}

static int drivers_data(void *ctx, const UBYTE *data, ULONG len)
{
	struct drivers_sink *s = ctx;

	if (len > s->size - s->transfer.received)
		return -1;
	count_received(&s->transfer, len);
	fwrel_sha256_update(&s->sha256, data, len);
	if (Write(s->file, (APTR)data, (LONG)len) != (LONG)len) {
		s->write_failed = TRUE;
		return -1;
	}
	return 0;
}

BOOL fwonline_drivers(const char *tag, BPTR file,
	const struct fwonline_hooks *hooks, BOOL *cancelled, char *msg,
	ULONG size)
{
	struct fwrel_driver_asset asset;
	struct fwrel_version v;
	struct drivers_sink s;
	struct https_sink sink = { drivers_begin, drivers_data, keep_running, &s };
	char url[sizeof(DRIVERS_DOWNLOAD_URL) + 32 + sizeof(asset.name)];
	char err[160];
	uint8_t digest[32];
	enum https_result result;
	int status;

	*cancelled = FALSE;
	if (!fwrel_parse_tag(tag, &v)) {
		snprintf(msg, size, "%s", "No drivers archive for this release tag");
		return FALSE;
	}
	if (!query_drivers_asset(tag, hooks, &asset, cancelled, msg, size))
		return FALSE;

	memset(&s, 0, sizeof(s));
	s.transfer.base.hooks = hooks;
	s.file = file;
	s.size = asset.size;
	fwrel_sha256_init(&s.sha256);
	snprintf(url, sizeof(url), "%s%s/%s", DRIVERS_DOWNLOAD_URL, tag,
		asset.name);
	result = https_get(url, "application/octet-stream", &sink, &status,
		err, sizeof(err));

	if (result == HTTPS_CANCELLED) {
		*cancelled = TRUE;
		snprintf(msg, size, "%s", "Download cancelled");
	} else if (result == HTTPS_HTTP_STATUS && status == 404) {
		snprintf(msg, size, "%s is missing from GitHub", asset.name);
	} else if (result == HTTPS_SINK_FAILED) {
		snprintf(msg, size, "%s", s.write_failed ?
			"Cannot write the drivers archive (is the disk full?)" :
			"Drivers archive size does not match the release");
	} else if (result != HTTPS_OK) {
		describe_failure(result, status, err, "drivers download", msg, size);
	} else if (s.transfer.received != s.size) {
		snprintf(msg, size, "%s",
			"Drivers download is incomplete; try again");
	} else {
		fwrel_sha256_final(&s.sha256, digest);
		if (memcmp(digest, asset.digest, sizeof(digest)) != 0) {
			snprintf(msg, size, "%s",
				"Drivers archive failed its SHA-256 check; try again");
			return FALSE;
		}
		if (hooks->progress)
			hooks->progress(hooks->ctx, s.size, (LONG)s.size);
		return TRUE;
	}
	return FALSE;
}
