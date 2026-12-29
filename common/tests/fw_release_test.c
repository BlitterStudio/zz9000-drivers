/*
 * Host unit tests for the online firmware update helpers.
 * Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Release ZIPs are built here with zlib in the layout the firmware
 * release script produces (a directory entry, BOOT.bin, ZZ9000.CFG), then
 * fed to the extractor in pieces of every size from one byte upwards.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <zlib.h>

#include "fw_identity.h"
#include "fw_release.h"
#include "zz9000_capture_calibration.h"

static int g_checks = 0;
static int g_fails = 0;
#define CHECK(cond, msg)                                                  \
    do {                                                                  \
        g_checks++;                                                       \
        if (!(cond)) { g_fails++; printf("  FAIL: %s (%s:%d)\n", (msg), __FILE__, __LINE__); } \
    } while (0)

/* ---- versions ---- */

static void test_parse_tag(void) {
    struct fwrel_version v;

    printf("test_parse_tag\n");
    CHECK(fwrel_parse_tag("v2.8.1", &v) && v.major == 2 && v.minor == 8 &&
          v.patch == 1 && v.rc == 0, "v2.8.1 parsed");
    CHECK(fwrel_parse_tag("v10.0.255", &v) && v.major == 10 && v.patch == 255,
          "multi-digit parts parsed");
    CHECK(fwrel_parse_tag("v2.8.0-rc12", &v) && v.patch == 0 && v.rc == 12,
          "release candidate parsed");
    CHECK(!fwrel_parse_tag("v2.8.0-rc", &v), "candidate without a number rejected");
    CHECK(!fwrel_parse_tag("v2.8.0-rc0", &v), "candidate zero rejected");
    CHECK(!fwrel_parse_tag("v2.8.0-rc3a", &v), "text after the number rejected");
    CHECK(!fwrel_parse_tag("v2.8.0-beta1", &v), "other suffix rejected");
    CHECK(!fwrel_parse_tag("2.8.1", &v), "missing v rejected");
    CHECK(!fwrel_parse_tag("v2.8", &v), "two parts rejected");
    CHECK(!fwrel_parse_tag("v2.8.1.0", &v), "four parts rejected");
    CHECK(!fwrel_parse_tag("v2.256.0", &v), "part above 255 rejected");
    CHECK(!fwrel_parse_tag("v2..1", &v), "empty part rejected");
}

static void test_compare(void) {
    struct fwrel_version installed = { 2, 8, 0, 0 };
    struct fwrel_version latest = { 2, 8, 1, 0 };

    printf("test_compare\n");
    CHECK(fwrel_compare(&installed, 1, 0, &latest) == FWREL_NEWER,
          "known patch below latest is an update");
    installed.patch = 1;
    CHECK(fwrel_compare(&installed, 1, 0, &latest) == FWREL_UP_TO_DATE,
          "same version is up to date");
    installed.patch = 2;
    CHECK(fwrel_compare(&installed, 1, 0, &latest) == FWREL_INSTALLED_NEWER,
          "development build ahead of release");
    /* Firmware without the patch register reports 2.8 for 2.8.0 and 2.8.1. */
    installed.patch = 0;
    CHECK(fwrel_compare(&installed, 0, 0, &latest) == FWREL_PATCH_UNKNOWN,
          "unknown patch with a patch release is undecided");
    latest.patch = 0;
    CHECK(fwrel_compare(&installed, 0, 0, &latest) == FWREL_UP_TO_DATE,
          "unknown patch against X.Y.0 is up to date");
    latest.minor = 9;
    CHECK(fwrel_compare(&installed, 0, 0, &latest) == FWREL_NEWER,
          "newer minor wins regardless of patch");
    latest.major = 2; latest.minor = 2;
    CHECK(fwrel_compare(&installed, 0, 0, &latest) == FWREL_INSTALLED_NEWER,
          "older release is not offered");
    installed.major = 3; installed.minor = 0;
    latest.major = 2; latest.minor = 255;
    CHECK(fwrel_compare(&installed, 1, 0, &latest) == FWREL_INSTALLED_NEWER,
          "major dominates minor");
}

/* A release from 3.0.0 on reports a build id; the pre-release builds of
 * 3.0.0 carry the same version number and report none. */
static void test_compare_prerelease(void) {
    struct fwrel_version installed = { 3, 0, 0, 0 };
    struct fwrel_version latest = { 3, 0, 0, 0 };

    printf("test_compare_prerelease\n");
    CHECK(fwrel_compare(&installed, 1, 0, &latest) == FWREL_PRERELEASE,
          "3.0.0 without a build id against release 3.0.0 is a pre-release");
    CHECK(fwrel_compare(&installed, 1, 1, &latest) == FWREL_UP_TO_DATE,
          "3.0.0 with a build id against release 3.0.0 is up to date");
    latest.patch = 1;
    CHECK(fwrel_compare(&installed, 1, 0, &latest) == FWREL_NEWER,
          "3.0.0 against release 3.0.1 is an update without a build id");
    CHECK(fwrel_compare(&installed, 1, 1, &latest) == FWREL_NEWER,
          "3.0.0 against release 3.0.1 is an update with a build id");
    installed.patch = 1;
    CHECK(fwrel_compare(&installed, 1, 0, &latest) == FWREL_PRERELEASE,
          "a later release without a build id is a pre-release too");
    installed.patch = 2;
    CHECK(fwrel_compare(&installed, 1, 0, &latest) == FWREL_INSTALLED_NEWER,
          "a newer installed version is not a pre-release of the latest");

    installed.major = 2; installed.minor = 9; installed.patch = 1;
    latest = installed;
    CHECK(fwrel_compare(&installed, 1, 0, &latest) == FWREL_UP_TO_DATE,
          "2.9.1 against release 2.9.1 stays up to date without a build id");
    CHECK(fwrel_compare(&installed, 1, 1, &latest) == FWREL_UP_TO_DATE,
          "2.9.1 against release 2.9.1 stays up to date with a build id");
}

static void test_compare_candidates(void) {
    struct fwrel_version installed = { 3, 1, 0, 2 };
    struct fwrel_version latest = { 3, 1, 0, 10 };

    printf("test_compare_candidates\n");
    CHECK(fwrel_compare(&installed, 1, 1, &latest) == FWREL_NEWER,
          "rc10 is newer than rc2");
    latest.rc = 1;
    CHECK(fwrel_compare(&installed, 1, 1, &latest) == FWREL_INSTALLED_NEWER,
          "rc1 is older than rc2");
    latest.rc = 2;
    CHECK(fwrel_compare(&installed, 1, 1, &latest) == FWREL_UP_TO_DATE,
          "the installed candidate is up to date");
    CHECK(fwrel_compare(&installed, 1, 0, &latest) == FWREL_PRERELEASE,
          "a matching candidate without a build id is a pre-release build");
    latest.rc = 0;
    CHECK(fwrel_compare(&installed, 1, 1, &latest) == FWREL_NEWER,
          "the release is newer than its candidate");
    installed.rc = 0;
    latest.rc = 3;
    CHECK(fwrel_compare(&installed, 1, 1, &latest) == FWREL_INSTALLED_NEWER,
          "a candidate is older than the installed release");
    CHECK(fwrel_compare(&installed, 1, 0, &latest) == FWREL_PRERELEASE,
          "without a build id the card runs a pre-release build");
    latest.patch = 1;
    CHECK(fwrel_compare(&installed, 1, 1, &latest) == FWREL_NEWER,
          "a candidate of a later patch is newer");
}

/* ---- running firmware identity ---- */

static void test_download_stamp(void) {
    static const char image[] = "\0[boot] build git=fedcba987654 dirty=dirty date="
        "[[boot] build git=0123456789ab dirty=clean date=2026-12-27";
    size_t split;

    for (split = 0; split < sizeof(image); split++) {
        struct fwrel_stamp s = {0};
        fwrel_stamp_feed(&s, (const uint8_t *)image, split);
        fwrel_stamp_feed(&s, (const uint8_t *)image + split, sizeof(image) - split);
        CHECK(s.complete && strcmp(s.build, "0123456789ab") == 0,
              "only the clean build stamp identifies the downloaded candidate");
    }
    {
        struct fwrel_stamp s = {0};
        fwrel_stamp_feed(&s, (const uint8_t *)image, sizeof(image) - 15);
        CHECK(!s.complete, "cut stamp is not a candidate identity");
    }
    CHECK(fwrel_candidate_rc(3, 0, 0, "v3.0.0-rc12") == 12 &&
          !fwrel_candidate_rc(3, 0, 1, "v3.0.0-rc12"),
          "cached tag must match the running version");
}

static void test_running_identity(void) {
    struct fwrel_version rc2 = { 3, 0, 0, 2 };
    struct fwrel_version old = { 2, 7, 0, 0 };
    char text[64];

    printf("test_running_identity\n");
    CHECK(fwrel_running_rc(3, 0, 0, "3712cca5d9d7") == 2, "3.0.0-rc2 build");
    CHECK(fwrel_running_rc(3, 0, 0, "884f984344b7") == 3, "3.0.0-rc3 build");
    CHECK(fwrel_running_rc(3, 0, 0, "0123456789ab") == 0, "unknown build");
    CHECK(fwrel_running_rc(3, 0, 0, "") == 0, "no build id");
    CHECK(fwrel_running_rc(3, 0, 1, "3712cca5d9d7") == 0,
          "known build under another version");
    CHECK(fwrel_running_rc(3, 0, 0, "3712cca5d9d7 (modified)") == 0,
          "a modified build is not the candidate");

    fwrel_version_text(text, sizeof(text), &rc2, 1, "3712cca5d9d7");
    CHECK(strcmp(text, "3.0.0-rc2, build 3712cca5d9d7") == 0,
          "candidate and build shown");
    fwrel_version_text(text, sizeof(text), &old, 0, "");
    CHECK(strcmp(text, "2.7") == 0, "unknown patch and no build left out");
}

/* ---- variants ---- */

/* mntzorro.v VCAP_DIAG_VARIANT_VALUE for each release build. */
static uint32_t variant_word(int z3, int fastram, int two_mb, unsigned rgb) {
    unsigned fullrate = z3 ? 1u : (rgb == 1 ? 0u : 1u);
    unsigned csync = rgb == 1;
    return 0x00010000UL | (1u << 7) | (rgb << 5) | (csync << 4) |
           (fullrate << 3) | ((unsigned)two_mb << 2) |
           ((unsigned)fastram << 1) | (unsigned)z3;
}

static void test_variant_detect(void) {
    const uint32_t cap = ZZ_CAPTURE_FIELD_DIAG_CAP;

    printf("test_variant_detect\n");
    CHECK(fwrel_variant_detect(cap, variant_word(1, 1, 0, 0),
                               ZZ_CAPTURE_CAP_E7M) == FWREL_VARIANT_ZORRO3,
          "zorro3");
    CHECK(fwrel_variant_detect(cap, variant_word(1, 1, 0, 0),
                               ZZ_CAPTURE_CAP_C28) == FWREL_VARIANT_ZORRO3_AGA,
          "zorro3-aga from the C28 capture engine");
    CHECK(fwrel_variant_detect(cap, variant_word(0, 0, 0, 2), 0) ==
          FWREL_VARIANT_ZORRO2, "zorro2");
    CHECK(fwrel_variant_detect(cap, variant_word(0, 0, 1, 2), 0) ==
          FWREL_VARIANT_ZORRO2_2MB, "zorro2-2mb");
    CHECK(fwrel_variant_detect(cap, variant_word(0, 0, 0, 1), 0) ==
          FWREL_VARIANT_A500, "a500 (and a500plus, same logic)");
    CHECK(fwrel_variant_detect(cap, variant_word(0, 0, 1, 1), 0) ==
          FWREL_VARIANT_A500_2MB, "a500-2mb");
    CHECK(fwrel_variant_detect(0, variant_word(1, 1, 0, 0), 0) ==
          FWREL_VARIANT_UNKNOWN, "missing diagnostic ABI");
    CHECK(fwrel_variant_detect(cap, variant_word(1, 1, 0, 0) + 0x10000UL, 0) ==
          FWREL_VARIANT_UNKNOWN, "unknown variant-word ABI");
    CHECK(fwrel_variant_detect(cap, variant_word(0, 0, 0, 3), 0) ==
          FWREL_VARIANT_UNKNOWN, "reserved RGB mode");

    CHECK(fwrel_variant_matches(FWREL_VARIANT_A500, FWREL_VARIANT_A500PLUS),
          "a500 and a500plus interchangeable");
    CHECK(!fwrel_variant_matches(FWREL_VARIANT_ZORRO3, FWREL_VARIANT_ZORRO3_AGA),
          "zorro3 and zorro3-aga differ");
    CHECK(!fwrel_variant_matches(FWREL_VARIANT_ZORRO2, FWREL_VARIANT_ZORRO2_2MB),
          "address-space size differs");
    CHECK(fwrel_variant_is_zorro3(FWREL_VARIANT_ZORRO3_AGA) &&
          !fwrel_variant_is_zorro3(FWREL_VARIANT_A500PLUS), "bus classes");
}

static void test_asset_name(void) {
    char name[64];

    printf("test_asset_name\n");
    CHECK(fwrel_asset_name("v2.8.1", FWREL_VARIANT_ZORRO3_AGA, name, sizeof(name)) &&
          strcmp(name, "zz9000-firmware-v2.8.1-zorro3-aga.zip") == 0,
          "release asset naming");
    CHECK(!fwrel_asset_name("v2.8.1", FWREL_VARIANT_COUNT, name, sizeof(name)),
          "invalid variant");
    CHECK(!fwrel_asset_name("v2.8.1", FWREL_VARIANT_ZORRO3, name, 20),
          "truncation reported");
}

/* ---- release JSON ---- */

static void test_json(void) {
    /* Shape of api.github.com/repos/.../releases/latest, with release
     * notes that quote the key and an asset name. */
    static const char json[] =
        "{\"url\":\"https://api.github.com/x\",\"assets\":[{\"name\":"
        "\"zz9000-firmware-v2.8.1-zorro3.zip\",\"tag_name\":\"nested\","
        "\"browser_download_url\":\"https://github.com/BlitterStudio/"
        "zz9000-firmware/releases/download/v2.8.1/zz9000-firmware-v2.8.1-"
        "zorro2.zip\"}],\"body\":\"Use \\\"tag_name\\\": \\\"v9.9.9\\\" "
        "and zz9000-firmware-v2.8.1-a500.zip\",\"tag_name\" : \"v2.8.1\","
        "\"prerelease\":false}";
    char out[32];
    size_t len = sizeof(json) - 1;

    printf("test_json\n");
    CHECK(fwrel_json_top_string(json, len, "tag_name", out, sizeof(out)) &&
          strcmp(out, "v2.8.1") == 0,
          "top-level tag_name, not the nested or quoted ones");
    CHECK(!fwrel_json_top_string(json, len, "missing", out, sizeof(out)),
          "absent key");
    CHECK(!fwrel_json_top_string(json, len, "tag_name", out, 4),
          "value too long for buffer");
    CHECK(fwrel_json_has_string(json, len, "zz9000-firmware-v2.8.1-zorro3.zip"),
          "listed asset found");
    CHECK(!fwrel_json_has_string(json, len, "zz9000-firmware-v2.8.1-zorro2.zip"),
          "name inside a URL is not an asset");
    CHECK(!fwrel_json_has_string(json, len, "zz9000-firmware-v2.8.1-a500.zip"),
          "name inside release notes is not an asset");
    CHECK(!fwrel_json_top_string(json, len - 23, "tag_name", out, sizeof(out)),
          "response cut inside the value");
}

/* ---- release response larger than the buffer it is read into ---- */

/* The buffer ZZTop reads the release query into. */
#define STORE_BYTES 65536u
#define STORE_GUARD 16u

static char response[3 * STORE_BYTES];
static size_t response_len;

static void response_add(const char *text) {
    size_t n = strlen(text);

    memcpy(response + response_len, text, n);
    response_len += n;
    response[response_len] = '\0';
}

static void response_fill(size_t count) {
    memset(response + response_len, 'n', count);
    response_len += count;
    response[response_len] = '\0';
}

/* A release object in the member order GitHub sends: tag_name, then the
 * assets array, then the body text. Each argument is the length of a
 * string value at that place. */
static void make_response(size_t before_tag, size_t before_assets,
                          size_t body) {
    response_len = 0;
    response_add("{\"url\":\"https://api.github.com/x\",\"node_id\":\"");
    response_fill(before_tag);
    response_add("\",\"tag_name\":\"v3.0.0\",\"name\":\"");
    response_fill(before_assets);
    response_add("\",\"assets\":[{\"name\":"
                 "\"zz9000-firmware-v3.0.0-zorro2.zip\"},{\"name\":"
                 "\"zz9000-firmware-v3.0.0-zorro3.zip\"}],\"body\":\"");
    response_fill(body);
    response_add("\"}");
}

/* Deliver the response in network-sized pieces into `store`. */
static void store_response(struct fwrel_json_buf *b, char *store,
                           size_t size) {
    size_t off = 0;

    b->data = store;
    b->size = size;
    b->len = 0;
    b->cut = 0;
    while (off < response_len) {
        size_t n = response_len - off < 1460 ? response_len - off : 1460;

        fwrel_json_buf_add(b, (const uint8_t *)response + off, n);
        off += n;
    }
}

static int guard_intact(const char *store) {
    size_t i;

    for (i = 0; i < STORE_GUARD; i++)
        if (store[STORE_BYTES + i] != 0x5a)
            return 0;
    return 1;
}

static void test_release_read(void) {
    static char store[STORE_BYTES + STORE_GUARD];
    static char wide[sizeof(response)];
    struct fwrel_json_buf b;
    struct fwrel_version v;
    char tag[32];
    const char *name_end;
    size_t quote;
    int listed;

    printf("test_release_read\n");
    memset(store, 0x5a, sizeof(store));

    make_response(8, 8, 200);
    store_response(&b, store, STORE_BYTES);
    CHECK(!b.cut && b.len == response_len &&
          memcmp(store, response, response_len) == 0,
          "a response that fits is stored whole");
    memset(&v, 0xff, sizeof(v));
    listed = -1;
    CHECK(fwrel_release_read(&b, FWREL_VARIANT_ZORRO3, tag, sizeof(tag), &v,
                             &listed) == FWREL_RELEASE_OK &&
          strcmp(tag, "v3.0.0") == 0 && v.major == 3 && v.minor == 0 &&
          v.patch == 0 && listed == 1,
          "tag, version and listed image of a complete response");
    listed = -1;
    CHECK(fwrel_release_read(&b, FWREL_VARIANT_A500, tag, sizeof(tag), &v,
                             &listed) == FWREL_RELEASE_OK && listed == 0,
          "a complete response without the image is a release without it");

    /* Exactly as large as the buffer: nothing is dropped. */
    make_response(8, 8, 200);
    response_fill(STORE_BYTES - response_len);
    store_response(&b, store, STORE_BYTES);
    CHECK(response_len == STORE_BYTES && !b.cut && b.len == STORE_BYTES,
          "a response of exactly the buffer size is not cut");

    /* Long release notes push the response past the buffer. */
    make_response(8, 8, 70000);
    store_response(&b, store, STORE_BYTES);
    CHECK(response_len > STORE_BYTES && b.cut && b.len == STORE_BYTES &&
          memcmp(store, response, STORE_BYTES) == 0 && guard_intact(store),
          "an oversized response keeps its first 65536 bytes and no more");
    memset(&v, 0xff, sizeof(v));
    tag[0] = '\0';
    listed = -1;
    CHECK(fwrel_release_read(&b, FWREL_VARIANT_ZORRO3, tag, sizeof(tag), &v,
                             &listed) == FWREL_RELEASE_OK &&
          strcmp(tag, "v3.0.0") == 0 && v.major == 3 && v.minor == 0 &&
          v.patch == 0 && listed == 1,
          "tag and image ahead of long release notes are found");
    CHECK(fwrel_release_read(&b, FWREL_VARIANT_A500, tag, sizeof(tag), &v,
                             &listed) == FWREL_RELEASE_TOO_LARGE,
          "an image missing from a cut response is not reported as absent");

    make_response(8, 66000, 200);
    store_response(&b, store, STORE_BYTES);
    CHECK(b.cut && fwrel_release_read(&b, FWREL_VARIANT_ZORRO3, tag,
                                      sizeof(tag), &v, &listed) ==
          FWREL_RELEASE_TOO_LARGE,
          "image name beyond the stored part is too large");

    make_response(66000, 8, 200);
    store_response(&b, store, STORE_BYTES);
    CHECK(b.cut && fwrel_release_read(&b, FWREL_VARIANT_ZORRO3, tag,
                                      sizeof(tag), &v, &listed) ==
          FWREL_RELEASE_TOO_LARGE,
          "tag beyond the stored part is too large");

    /* The cut falls on the closing quote of the image name. The bytes
     * behind the stored part hold the rest of the response, so a reader
     * that looked past the stored length would find the name. */
    make_response(8, 0, 200);
    name_end = strstr(response, "zorro3.zip\"");
    quote = (size_t)(name_end - response) + strlen("zorro3.zip");
    make_response(8, STORE_BYTES - quote, 200);
    memcpy(wide, response, response_len);
    store_response(&b, wide, STORE_BYTES);
    CHECK(response[STORE_BYTES] == '"' && wide[STORE_BYTES] == '"' &&
          memcmp(response + STORE_BYTES - 10, "zorro3.zip", 10) == 0 &&
          b.cut && b.len == STORE_BYTES,
          "cut placed on the closing quote of the image name");
    CHECK(fwrel_release_read(&b, FWREL_VARIANT_ZORRO3, tag, sizeof(tag), &v,
                             &listed) == FWREL_RELEASE_TOO_LARGE,
          "a name cut before its closing quote is not found");
    CHECK(fwrel_release_read(&b, FWREL_VARIANT_ZORRO2, tag, sizeof(tag), &v,
                             &listed) == FWREL_RELEASE_OK && listed == 1,
          "the complete name before the cut is found");

    response_len = 0;
    response_add("{\"name\":\"x\",\"assets\":[],\"body\":\"notes\"}");
    store_response(&b, store, STORE_BYTES);
    CHECK(fwrel_release_read(&b, FWREL_VARIANT_ZORRO3, tag, sizeof(tag), &v,
                             &listed) == FWREL_RELEASE_NO_TAG,
          "complete response without a tag");
    response_len = 0;
    response_add("{\"tag_name\":\"v3.0.0-rc2\",\"assets\":[]}");
    store_response(&b, store, STORE_BYTES);
    CHECK(fwrel_release_read(&b, FWREL_VARIANT_ZORRO3, tag, sizeof(tag), &v,
                             &listed) == FWREL_RELEASE_BAD_TAG &&
          strcmp(tag, "v3.0.0-rc2") == 0,
          "a tag that is not a version is reported with its text");
}

/* ---- release list ---- */

#define LIST_STORE_BYTES 1024u

static enum fwrel_release_result list_run(const char *json, size_t step,
                                          struct fwrel_list *list, char *tag,
                                          struct fwrel_version *v,
                                          int *listed) {
    static char store[LIST_STORE_BYTES];
    size_t len = strlen(json), i;

    fwrel_list_init(list, store, sizeof(store), FWREL_VARIANT_ZORRO3);
    for (i = 0; i < len; i += step) {
        size_t n = len - i < step ? len - i : step;

        fwrel_list_feed(list, (const uint8_t *)json + i, n);
    }
    return fwrel_list_finish(list, tag, 32, v, listed);
}

#define RELEASE(tag, draft, pre, asset)                                      \
    "{\"author\":{\"tag_name\":\"v9.0.0\",\"x\":[{}]},\"tag_name\":\"" tag   \
    "\",\"draft\":" draft ",\"prerelease\":" pre ",\"assets\":[{\"name\":\""  \
    asset "\"}],\"body\":\"a \\\"}]{[\\\\\"}"

static void test_release_list(void) {
    static const char page[] =
        "[\n" RELEASE("v3.1.0-rc2", "false", "true", "x") ",\n"
        RELEASE("v3.1.0-rc10", "false", "true",
                "zz9000-firmware-v3.1.0-rc10-zorro3.zip") ","
        RELEASE("v3.0.0", "false", "false", "x") ","
        RELEASE("v4.0.0", "true", "false", "x") ","
        RELEASE("v4.0.0", "false", "true", "x") ","
        RELEASE("v4.0.0-rc1", "false", "false", "x") ","
        RELEASE("v4.0.0-beta1", "false", "true", "x") ","
        RELEASE("nightly", "false", "true", "x") "]\n";
    static char longer[4 * LIST_STORE_BYTES];
    struct fwrel_list list;
    struct fwrel_version v;
    char tag[32];
    size_t step, n;
    int listed, all_ok = 1;

    printf("test_release_list\n");
    for (step = 1; step <= sizeof(page); step++) {
        if (list_run(page, step, &list, tag, &v, &listed) != FWREL_RELEASE_OK ||
            strcmp(tag, "v3.1.0-rc10") != 0 || v.rc != 10 || !listed ||
            list.count != 8 || !list.has_stable)
            all_ok = 0;
    }
    CHECK(all_ok, "highest public version at every split");

    CHECK(list_run("[" RELEASE("v3.1.0-rc1", "false", "true", "x") ","
                   RELEASE("v3.1.0", "false", "false", "x") "]", 7, &list,
                   tag, &v, &listed) == FWREL_RELEASE_OK &&
          strcmp(tag, "v3.1.0") == 0 && !listed,
          "a release is above its candidate");
    CHECK(list_run("[" RELEASE("v3.1.0-rc1", "false", "true", "x") ","
                   RELEASE("v4.0.0", "true", "false", "x") "]", 7, &list,
                   tag, &v, &listed) == FWREL_RELEASE_OK && !list.has_stable,
          "a page of candidates has no stable release");
    CHECK(list_run("[]", 1, &list, tag, &v, &listed) == FWREL_RELEASE_NO_TAG &&
          list.count == 0, "empty page");
    CHECK(list_run("", 1, &list, tag, &v, &listed) == FWREL_RELEASE_TOO_LARGE,
          "no response is not an empty page");
    CHECK(list_run("{\"message\":\"x\"}", 4, &list, tag, &v, &listed) ==
          FWREL_RELEASE_TOO_LARGE, "an object is not a list");
    CHECK(list_run("[" RELEASE("v3.0.0", "false", "false", "x"), 9, &list,
                   tag, &v, &listed) == FWREL_RELEASE_TOO_LARGE,
          "unclosed array");

    /* Long notes cut the object after its asset names. */
    strcpy(longer, "[{\"tag_name\":\"v3.2.0\",\"draft\":false,"
                   "\"prerelease\":false,\"assets\":[{\"name\":"
                   "\"zz9000-firmware-v3.2.0-zorro3.zip\"}],\"body\":\"");
    n = strlen(longer);
    memset(longer + n, 'n', 2 * LIST_STORE_BYTES);
    strcpy(longer + n + 2 * LIST_STORE_BYTES,
           "\"}," RELEASE("v3.1.0", "false", "false", "x") "]");
    CHECK(list_run(longer, 100, &list, tag, &v, &listed) == FWREL_RELEASE_OK &&
          strcmp(tag, "v3.2.0") == 0 && listed && list.count == 2,
          "long notes are cut and the next object is still read");

    /* Notes ahead of the tag hide it: the highest release is unknown. */
    strcpy(longer, "[{\"name\":\"");
    n = strlen(longer);
    memset(longer + n, 'n', 2 * LIST_STORE_BYTES);
    strcpy(longer + n + 2 * LIST_STORE_BYTES,
           "\",\"tag_name\":\"v3.2.0\"},"
           RELEASE("v3.1.0", "false", "false", "x") "]");
    CHECK(list_run(longer, 100, &list, tag, &v, &listed) ==
          FWREL_RELEASE_TOO_LARGE, "a hidden tag is not ignored");
}

/* ---- driver package ---- */

#define DRIVER_DIGEST \
    "sha256:ea701ee4d6c2d22536f88d0e69a07f35d3a9996a7c00ed143287e21c1e66b96e"

#define DRIVER_ASSET                                                         \
    "{\"url\":\"https://api.github.com/repos/BlitterStudio/zz9000-drivers/"  \
    "releases/assets/1\",\"id\":1,\"name\":\"zz9000-drivers-v3.0.0-rc3.lha\""\
    ",\"label\":null,\"uploader\":{\"login\":\"x\",\"name\":\"nested\","     \
    "\"site_admin\":false},\"state\":\"uploaded\",\"size\":8346782,"         \
    "\"digest\":\"" DRIVER_DIGEST "\",\"download_count\":0,"                 \
    "\"browser_download_url\":\"https://github.com/BlitterStudio/"           \
    "zz9000-drivers/releases/download/v3.0.0-rc3/"                           \
    "zz9000-drivers-v3.0.0-rc3.lha\"}"

static const char driver_json[] =
    "{\"url\":\"https://api.github.com/x\",\"tag_name\":\"v3.0.0-rc3\","
    "\"draft\":false,\"immutable\":false,\"prerelease\":true,\"assets\":["
    "{\"name\":\"SHA256SUMS\",\"state\":\"uploaded\",\"size\":97,"
    "\"digest\":\"" DRIVER_DIGEST "\"}," DRIVER_ASSET "],"
    "\"body\":\"- \\\"assets\\\": [{\\r\\n\",\"reactions\":{\"+1\":0}}\n";

static int driver_read(const char *json, size_t len, const char *tag,
                       struct fwrel_driver_asset *out) {
    static char store[4096];
    struct fwrel_json_buf b = { 0 };

    b.data = store;
    b.size = sizeof(store);
    fwrel_json_buf_add(&b, (const uint8_t *)json, len);
    return fwrel_driver_asset_read(&b, tag, out);
}

/* The release above with the first `from` replaced; -1 if it is absent. */
static int driver_changed(const char *from, const char *to) {
    static char json[4096];
    struct fwrel_driver_asset asset;
    const char *at = strstr(driver_json, from);

    if (!at)
        return -1;
    snprintf(json, sizeof(json), "%.*s%s%s", (int)(at - driver_json),
             driver_json, to, at + strlen(from));
    return driver_read(json, strlen(json), "v3.0.0-rc3", &asset);
}

static void test_driver_asset(void) {
    static const uint8_t digest[32] = {
        0xea, 0x70, 0x1e, 0xe4, 0xd6, 0xc2, 0xd2, 0x25,
        0x36, 0xf8, 0x8d, 0x0e, 0x69, 0xa0, 0x7f, 0x35,
        0xd3, 0xa9, 0x99, 0x6a, 0x7c, 0x00, 0xed, 0x14,
        0x32, 0x87, 0xe2, 0x1c, 0x1e, 0x66, 0xb9, 0x6e
    };
    static const char stable[] =
        "{\"tag_name\":\"v2.9.1\",\"draft\":false,\"prerelease\":false,"
        "\"assets\":[{\"name\":\"zz9000-drivers-v2.9.1.lha\",\"state\":"
        "\"uploaded\",\"size\":33554432,\"digest\":\"" DRIVER_DIGEST "\"}]}";
    static const struct {
        const char *from, *to, *msg;
    } rejected[] = {
        { "\"draft\":false", "\"draft\":true", "draft" },
        { "\"draft\":false,", "", "no draft flag" },
        { "\"prerelease\":true", "\"prerelease\":false",
          "candidate not marked as prerelease" },
        { "\"tag_name\":\"v3.0.0-rc3\"", "\"tag_name\":\"v3.0.0-rc2\"",
          "another tag" },
        { "\"assets\":[", "\"assets\":[],\"other\":[",
          "asset object outside the assets array" },
        { "\"assets\":[", "\"assets\":[],\"assets\":[", "two assets arrays" },
        { "\"assets\":[", "\"assets\":[" DRIVER_ASSET ",", "package twice" },
        { "rc3.lha\",\"label\"", "rc3.lha.sig\",\"label\"",
          "name only nested or in a URL" },
        { "\"uploaded\",\"size\":8346782", "\"starter\",\"size\":8346782",
          "upload not finished" },
        { "\"size\":8346782", "\"s\":8346782", "no size" },
        { "\"size\":8346782", "\"size\":0", "empty package" },
        { "\"size\":8346782", "\"size\":33554433", "package too large" },
        { "\"size\":8346782", "\"size\":4303314078", "size that wraps" },
        { "\"size\":8346782", "\"size\":8346782.5", "fractional size" },
        { "\"size\":8346782", "\"size\":\"8346782\"", "size as a string" },
        { "\"size\":8346782", "\"size\":8346782,\"size\":1", "two sizes" },
        { "8346782,\"digest\"", "8346782,\"d\"",
          "no digest of its own" },
        { "8346782,\"digest\":\"sha256:", "8346782,\"digest\":\"sha512:",
          "other digest kind" },
        { "8346782,\"digest\":\"sha256:ea", "8346782,\"digest\":\"sha256:eg",
          "digest not hexadecimal" },
        { "b96e\",\"download_count\"", "b96\",\"download_count\"",
          "short digest" },
        { "b96e\",\"download_count\"", "b96e0\",\"download_count\"",
          "long digest" },
        { ",\"body\"", "\"body\"", "missing comma" },
        { "{\"+1\":0}}", "{\"+1\":0},}", "trailing comma" },
        { "{\"+1\":0}}", "{\"+1\":}}", "missing value" },
        { "{\"+1\":0}}", "{\"+1\":0}}x", "text after the release" },
        { "{\"+1\":0}}", "[[[[[[[[[[[[[[[[[0]]]]]]]]]]]]]]]]]}",
          "nested too deeply" },
    };
    struct fwrel_driver_asset asset;
    struct fwrel_json_buf b = { 0 };
    size_t len = sizeof(driver_json) - 1, i;
    int cut_ok = 1;

    printf("test_driver_asset\n");
    memset(&asset, 0, sizeof(asset));
    CHECK(driver_read(driver_json, len, "v3.0.0-rc3", &asset) &&
          strcmp(asset.name, "zz9000-drivers-v3.0.0-rc3.lha") == 0 &&
          asset.size == 8346782 &&
          memcmp(asset.digest, digest, sizeof(digest)) == 0,
          "candidate package name, size and digest");
    CHECK(!driver_read(driver_json, len, "v3.0.0", &asset),
          "only the exact tag");
    CHECK(driver_read(stable, sizeof(stable) - 1, "v2.9.1", &asset) &&
          asset.size == FWREL_DRIVER_MAX_BYTES,
          "stable package at the size limit");

    for (i = 0; i < sizeof(rejected) / sizeof(rejected[0]); i++)
        CHECK(driver_changed(rejected[i].from, rejected[i].to) == 0,
              rejected[i].msg);

    /* The final newline is not needed; every shorter text is cut. */
    for (i = 0; i < len - 1; i++)
        cut_ok &= !driver_read(driver_json, i, "v3.0.0-rc3", &asset);
    CHECK(cut_ok, "a response cut anywhere is refused");
    b.data = (char *)driver_json;
    b.size = len;
    b.len = len;
    b.cut = 1;
    CHECK(!fwrel_driver_asset_read(&b, "v3.0.0-rc3", &asset),
          "a response marked as cut is refused");
}

static void test_sha256(void) {
    static const char text[] =
        "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    static const uint8_t digest[32] = {
        0x24, 0x8d, 0x6a, 0x61, 0xd2, 0x06, 0x38, 0xb8,
        0xe5, 0xc0, 0x26, 0x93, 0x0c, 0x3e, 0x60, 0x39,
        0xa3, 0x3c, 0xe4, 0x59, 0x64, 0xff, 0x21, 0x67,
        0xf6, 0xec, 0xed, 0xd4, 0x19, 0xdb, 0x06, 0xc1
    };
    size_t len = sizeof(text) - 1, step, i;
    int all_ok = 1;

    printf("test_sha256\n");
    for (step = 1; step <= len; step++) {
        struct fwrel_sha256 sha;
        uint8_t out[32];

        fwrel_sha256_init(&sha);
        for (i = 0; i < len; i += step)
            fwrel_sha256_update(&sha, (const uint8_t *)text + i,
                                len - i < step ? len - i : step);
        fwrel_sha256_final(&sha, out);
        all_ok &= memcmp(out, digest, sizeof(digest)) == 0;
    }
    CHECK(all_ok, "known digest at every chunk size");
}

/* ---- HTTP ---- */

static void test_split_url(void) {
    char host[FWREL_HOST_MAX], path[FWREL_PATH_MAX];

    printf("test_split_url\n");
    CHECK(fwrel_split_url("https://api.github.com/repos/a/b/releases/latest",
                          host, sizeof(host), path, sizeof(path)) &&
          strcmp(host, "api.github.com") == 0 &&
          strcmp(path, "/repos/a/b/releases/latest") == 0, "host and path");
    CHECK(fwrel_split_url("https://example.com", host, sizeof(host), path,
                          sizeof(path)) && strcmp(path, "/") == 0,
          "bare host gets /");
    CHECK(!fwrel_split_url("http://github.com/", host, sizeof(host), path,
                           sizeof(path)), "plain http refused");
    CHECK(!fwrel_split_url("https://github.com:8443/", host, sizeof(host),
                           path, sizeof(path)), "explicit port refused");
    CHECK(!fwrel_split_url("https://user@github.com/", host, sizeof(host),
                           path, sizeof(path)), "user info refused");
    CHECK(!fwrel_split_url("https://github.com/a b", host, sizeof(host), path,
                           sizeof(path)), "space in path refused");
}

static void test_http_head(void) {
    static const char redirect[] =
        "HTTP/1.1 302 Found\r\nServer: GitHub.com\r\n"
        "location: https://release-assets.githubusercontent.com/x?y=1\r\n"
        "Content-Length: 0";
    static const char chunked[] =
        "HTTP/1.1 200 OK\r\nTransfer-Encoding:  Chunked \r\n";
    static const char sized[] =
        "HTTP/1.0 200 OK\r\nContent-Length: 1459061\r\n";
    struct fwrel_http_head h;

    printf("test_http_head\n");
    CHECK(fwrel_http_parse_head(redirect, sizeof(redirect) - 1, &h) &&
          h.status == 302 && h.content_length == 0 && !h.chunked &&
          strcmp(h.location,
                 "https://release-assets.githubusercontent.com/x?y=1") == 0,
          "redirect with case-insensitive Location");
    CHECK(fwrel_http_parse_head(chunked, sizeof(chunked) - 1, &h) &&
          h.status == 200 && h.chunked && h.content_length == -1,
          "chunked body");
    CHECK(fwrel_http_parse_head(sized, sizeof(sized) - 1, &h) &&
          h.content_length == 1459061L, "sized body");
    CHECK(!fwrel_http_parse_head("HTTP/2 200\r\n", 12, &h), "not HTTP/1.x");
    CHECK(!fwrel_http_parse_head("HTTP/1.1 200 OK\r\nContent-Length: 12x\r\n",
                                 38, &h), "bad length");
    CHECK(!fwrel_http_parse_head("HTTP/1.1 200 OK\r\nTransfer-Encoding: gzip, chunked\r\n",
                                 51, &h), "layered encodings refused");
}

static unsigned char sink_buf[1u << 22];
static size_t sink_len;
static size_t sink_fail_at = (size_t)-1;

static int sink(void *ctx, const uint8_t *data, size_t len) {
    (void)ctx;
    if (sink_len + len > sizeof(sink_buf) || sink_len + len > sink_fail_at)
        return 1;
    memcpy(sink_buf + sink_len, data, len);
    sink_len += len;
    return 0;
}

static int chunked_run(const char *body, size_t step) {
    struct fwrel_chunked c;
    size_t len = strlen(body), i;
    int rc = FWREL_CHUNKED_MORE;

    fwrel_chunked_init(&c);
    sink_len = 0;
    for (i = 0; i < len && rc == FWREL_CHUNKED_MORE; i += step) {
        size_t n = len - i < step ? len - i : step;
        rc = fwrel_chunked_feed(&c, (const uint8_t *)body + i, n, sink, NULL);
    }
    return rc;
}

static void test_chunked(void) {
    static const char body[] =
        "5\r\nhello\r\n1A;ext=1\r\nabcdefghijklmnopqrstuvwxyz\r\n"
        "0\r\nX-Trailer: 1\r\n\r\n";
    size_t step;
    int all_ok = 1;

    printf("test_chunked\n");
    for (step = 1; step <= sizeof(body); step++) {
        if (chunked_run(body, step) != FWREL_CHUNKED_DONE || sink_len != 31 ||
            memcmp(sink_buf, "helloabcdefghijklmnopqrstuvwxyz", 31) != 0)
            all_ok = 0;
    }
    CHECK(all_ok, "decoded identically at every split");
    CHECK(chunked_run("5\r\nhelloX\r\n0\r\n\r\n", 64) == FWREL_CHUNKED_ERROR,
          "missing CRLF after data");
    CHECK(chunked_run("zz\r\n", 64) == FWREL_CHUNKED_ERROR, "bad size");
    CHECK(chunked_run("5\r\nhel", 64) == FWREL_CHUNKED_MORE, "incomplete");
    CHECK(chunked_run("FFFFFFFF\r\n", 64) == FWREL_CHUNKED_ERROR,
          "oversized chunk refused");
}

/* ---- release ZIP ---- */

static unsigned char zip_buf[1u << 22];
static size_t zip_len;

static void put16(unsigned v) {
    zip_buf[zip_len++] = (unsigned char)v;
    zip_buf[zip_len++] = (unsigned char)(v >> 8);
}

static void put32(unsigned long v) {
    put16((unsigned)(v & 0xffffu));
    put16((unsigned)(v >> 16));
}

enum { ENTRY_STORE, ENTRY_DEFLATE, ENTRY_DEFLATE_DESCRIPTOR };

/* Append one local entry; a nonzero crc_override is recorded instead. */
static void add_entry(const char *name, const unsigned char *data, size_t len,
                      int kind, unsigned long crc_override) {
    unsigned long crc = crc32(0, data, (uInt)len);
    size_t header = zip_len, csize;
    int descriptor = kind == ENTRY_DEFLATE_DESCRIPTOR;

    if (crc_override) crc = crc_override;
    put32(0x04034b50UL);
    put16(20);
    put16(descriptor ? 8 : 0);
    put16(kind == ENTRY_STORE ? 0 : 8);
    put16(0); put16(0);
    put32(descriptor ? 0 : crc);
    put32(0); /* csize patched below */
    put32(descriptor ? 0 : (unsigned long)len);
    put16((unsigned)strlen(name));
    put16(4);
    memcpy(zip_buf + zip_len, name, strlen(name));
    zip_len += strlen(name);
    put32(0xcafe0000UL); /* an extra field the reader must skip */
    if (kind == ENTRY_STORE) {
        memcpy(zip_buf + zip_len, data, len);
        csize = len;
    } else {
        z_stream z;
        memset(&z, 0, sizeof(z));
        deflateInit2(&z, 9, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
        z.next_in = (Bytef *)data;
        z.avail_in = (uInt)len;
        z.next_out = zip_buf + zip_len;
        z.avail_out = (uInt)(sizeof(zip_buf) - zip_len);
        deflate(&z, Z_FINISH);
        csize = z.total_out;
        deflateEnd(&z);
    }
    zip_len += csize;
    if (!descriptor) {
        size_t save = zip_len;
        zip_len = header + 18;
        put32((unsigned long)csize);
        zip_len = save;
    } else {
        put32(0x08074b50UL);
        put32(crc);
        put32((unsigned long)csize);
        put32((unsigned long)len);
    }
}

static void end_zip(void) {
    put32(0x02014b50UL); /* central directory start; contents irrelevant */
    memset(zip_buf + zip_len, 0, 42);
    zip_len += 42;
}

static unsigned char boot[300000];

static void make_boot(void) {
    size_t i;
    unsigned long x = 12345;

    for (i = 0; i < sizeof(boot); i++) {
        x = x * 1103515245UL + 12345UL;
        /* Compressible but not trivial. */
        boot[i] = (unsigned char)((i & 0x3ff) < 512 ? (x >> 16) : (i >> 3));
    }
    memcpy(boot + 0x20, "\x66\x55\x99\xaa" "XNLX", 8);
}

static const char cfg[] = "videocap_profile = filtered_60\n";

static unsigned char module[FWREL_MODULE_HEADER_MAX_BYTES + 12];
static size_t module_len;
static size_t module_sha256_offset;

static void put_le16(unsigned char *p, unsigned value) {
    p[0] = (unsigned char)value;
    p[1] = (unsigned char)(value >> 8);
}

static void put_le32(unsigned char *p, unsigned long value) {
    put_le16(p, (unsigned)(value & 0xffffu));
    put_le16(p + 2, (unsigned)(value >> 16));
}

static void make_module(int v3) {
    static const unsigned char digest[32] = {
        0xcd, 0x67, 0xb6, 0x48, 0x17, 0xd6, 0x34, 0x25,
        0xee, 0xdf, 0x4c, 0x6b, 0xfa, 0xeb, 0x2b, 0xcb,
        0xbd, 0xc1, 0x53, 0xcc, 0xd3, 0xeb, 0x6f, 0x9a,
        0xce, 0x2e, 0x26, 0x42, 0xc1, 0x0b, 0x9e, 0x5d
    };
    size_t header_bytes = v3 ? 512 : 256;

    memset(module, 0, sizeof(module));
    memcpy(module, v3 ? "ZZM3" : "ZZM2", 4);
    put_le16(module + 4, (unsigned)header_bytes);
    put_le16(module + 6, v3 ? 3 : 2);
    put_le32(module + 24, 12);
    memcpy(module + 40, "VIDEO", 6);
    module_sha256_offset = v3 ? 272 : 140;
    memcpy(module + module_sha256_offset, digest, sizeof(digest));
    memcpy(module + header_bytes, "module image", 12);
    module_len = header_bytes + 12;
}

static void build_release_zip(int boot_kind, unsigned long crc_override) {
    zip_len = 0;
    add_entry("zz9000-firmware-v2.8.1-zorro3/", (const unsigned char *)"", 0,
              ENTRY_STORE, 0);
    add_entry("zz9000-firmware-v2.8.1-zorro3/BOOT.bin", boot, sizeof(boot),
              boot_kind, crc_override);
    add_entry("zz9000-firmware-v2.8.1-zorro3/ZZ9000.CFG",
              (const unsigned char *)cfg, sizeof(cfg) - 1, ENTRY_DEFLATE, 0);
    end_zip();
}

static char bundle_started[4][20];
static char bundle_finished[4][20];
static size_t bundle_start_count;
static size_t bundle_finish_count;

static int bundle_begin(void *ctx, const char *path) {
    (void)ctx;
    if (bundle_start_count >= sizeof(bundle_started) / sizeof(bundle_started[0]))
        return 1;
    strcpy(bundle_started[bundle_start_count++], path);
    return 0;
}

static int bundle_end(void *ctx, const char *path) {
    (void)ctx;
    if (bundle_finish_count >= sizeof(bundle_finished) / sizeof(bundle_finished[0]))
        return 1;
    strcpy(bundle_finished[bundle_finish_count++], path);
    return 0;
}

static void build_bundle_zip_module(const unsigned char *data, size_t len) {
    zip_len = 0;
    add_entry("zz9000-firmware-v2.8.1-zorro3/", (const unsigned char *)"", 0,
              ENTRY_STORE, 0);
    add_entry("zz9000-firmware-v2.8.1-zorro3/ZZ9K/",
              (const unsigned char *)"", 0, ENTRY_STORE, 0);
    add_entry("zz9000-firmware-v2.8.1-zorro3/ZZ9K/VIDEO.ZZM", data, len,
              ENTRY_DEFLATE, 0);
    add_entry("zz9000-firmware-v2.8.1-zorro3/BOOT.bin", boot, sizeof(boot),
              ENTRY_DEFLATE, 0);
    add_entry("zz9000-firmware-v2.8.1-zorro3/ZZ9000.CFG",
              (const unsigned char *)cfg, sizeof(cfg) - 1, ENTRY_DEFLATE, 0);
    end_zip();
}

static void build_bundle_zip(void) {
    build_bundle_zip_module(module, module_len);
}

static int bundle_run(size_t step) {
    struct fwrel_zip *z = fwrel_zip_new_bundle(bundle_begin, sink, bundle_end,
                                                NULL);
    size_t i;
    int rc = FWREL_ZIP_MORE;

    sink_len = 0;
    bundle_start_count = 0;
    bundle_finish_count = 0;
    for (i = 0; i < zip_len && rc == FWREL_ZIP_MORE; i += step) {
        size_t n = zip_len - i < step ? zip_len - i : step;
        rc = fwrel_zip_feed(z, zip_buf + i, n);
    }
    fwrel_zip_free(z);
    return rc;
}

/* Feed zip_buf in `step`-byte pieces; returns the final result. */
static int zip_run(size_t step) {
    struct fwrel_zip *z = fwrel_zip_new(sink, NULL);
    size_t i;
    int rc = FWREL_ZIP_MORE;

    sink_len = 0;
    for (i = 0; i < zip_len && rc == FWREL_ZIP_MORE; i += step) {
        size_t n = zip_len - i < step ? zip_len - i : step;
        rc = fwrel_zip_feed(z, zip_buf + i, n);
    }
    fwrel_zip_free(z);
    return rc;
}

static int extracted_ok(void) {
    return sink_len == sizeof(boot) && memcmp(sink_buf, boot, sizeof(boot)) == 0;
}

static void test_zip_extract(void) {
    static const size_t steps[] = { 1, 2, 3, 29, 30, 31, 4096, 65536, 1u << 22 };
    size_t s;
    int ok;

    printf("test_zip_extract\n");
    make_boot();
    build_release_zip(ENTRY_DEFLATE, 0);
    ok = 1;
    for (s = 0; s < sizeof(steps) / sizeof(steps[0]); s++)
        if (zip_run(steps[s]) != FWREL_ZIP_DONE || !extracted_ok())
            ok = 0;
    CHECK(ok, "deflated BOOT.bin extracted at every split");

    build_release_zip(ENTRY_DEFLATE_DESCRIPTOR, 0);
    ok = 1;
    for (s = 0; s < sizeof(steps) / sizeof(steps[0]); s++)
        if (zip_run(steps[s]) != FWREL_ZIP_DONE || !extracted_ok())
            ok = 0;
    CHECK(ok, "streamed entry with a data descriptor");

    build_release_zip(ENTRY_STORE, 0);
    CHECK(zip_run(7) == FWREL_ZIP_DONE && extracted_ok(), "stored BOOT.bin");

    build_release_zip(ENTRY_DEFLATE, 0xdeadbeefUL);
    CHECK(zip_run(4096) == FWREL_ZIP_ERR_CRC, "CRC mismatch detected");
    build_release_zip(ENTRY_DEFLATE_DESCRIPTOR, 0xdeadbeefUL);
    CHECK(zip_run(4096) == FWREL_ZIP_ERR_CRC, "descriptor CRC mismatch detected");

    /* Flip one compressed byte in BOOT.bin's data. */
    build_release_zip(ENTRY_DEFLATE, 0);
    zip_buf[30 + 31 + 4 + 30 + 39 + 4 + 2000] ^= 0x55;
    {
        int rc = zip_run(4096);
        CHECK(rc == FWREL_ZIP_ERR_CRC || rc == FWREL_ZIP_ERR_INFLATE ||
              rc == FWREL_ZIP_ERR_SIZE, "corrupt data rejected");
    }

    build_release_zip(ENTRY_DEFLATE, 0);
    CHECK(zip_run(100) == FWREL_ZIP_DONE, "baseline");
    zip_len -= 50000; /* connection dropped mid-file */
    CHECK(zip_run(100) == FWREL_ZIP_MORE, "truncated download is incomplete");

    sink_fail_at = 100000;
    build_release_zip(ENTRY_DEFLATE, 0);
    CHECK(zip_run(4096) == FWREL_ZIP_ERR_WRITE, "write failure reported");
    sink_fail_at = (size_t)-1;
}

static void test_bundle_extract(void) {
    printf("test_bundle_extract\n");
    make_boot();
    make_module(0);
    build_bundle_zip();
    CHECK(bundle_run(1) == FWREL_ZIP_DONE &&
          bundle_start_count == 2 && bundle_finish_count == 2 &&
          strcmp(bundle_started[0], "ZZ9K/VIDEO.ZZM") == 0 &&
          strcmp(bundle_started[1], "BOOT.bin") == 0 &&
          strcmp(bundle_finished[0], "ZZ9K/VIDEO.ZZM") == 0 &&
          strcmp(bundle_finished[1], "BOOT.bin") == 0 &&
          sink_len == module_len + sizeof(boot) &&
          memcmp(sink_buf, module, module_len) == 0 &&
          memcmp(sink_buf + module_len, boot, sizeof(boot)) == 0,
          "ZZM2 bundle extracts at one-byte splits");

    make_module(1);
    build_bundle_zip();
    CHECK(bundle_run(29) == FWREL_ZIP_DONE, "ZZM3 bundle extracts");

    module[module_sha256_offset] ^= 1;
    build_bundle_zip();
    CHECK(bundle_run(4096) == FWREL_ZIP_ERR_MODULE, "module SHA-256 checked");
    make_module(0);

    memcpy(module, "ZZM4", 4);
    build_bundle_zip();
    CHECK(bundle_run(4096) == FWREL_ZIP_ERR_MODULE, "unknown module magic rejected");
    make_module(0);

    build_bundle_zip_module(module, 255);
    CHECK(bundle_run(4096) == FWREL_ZIP_ERR_MODULE, "truncated module header rejected");

    put_le16(module + 4, 512);
    build_bundle_zip();
    CHECK(bundle_run(4096) == FWREL_ZIP_ERR_MODULE, "wrong module header size rejected");
    make_module(0);
    zip_len = 0;
    add_entry("release/BOOT.bin", boot, sizeof(boot), ENTRY_DEFLATE, 0);
    add_entry("release/ZZ9K/BAD-NAME.ZZM", module, module_len,
              ENTRY_DEFLATE, 0);
    end_zip();
    CHECK(bundle_run(4096) == FWREL_ZIP_ERR_FORMAT, "invalid module name rejected");

    zip_len = 0;
    add_entry("release/ZZ9K/deep/VIDEO.ZZM", module, sizeof(module),
              ENTRY_DEFLATE, 0);
    end_zip();
    CHECK(bundle_run(4096) == FWREL_ZIP_ERR_FORMAT, "deep module path rejected");

    zip_len = 0;
    add_entry("release/../BOOT.bin", boot, sizeof(boot), ENTRY_DEFLATE, 0);
    end_zip();
    CHECK(bundle_run(4096) == FWREL_ZIP_ERR_FORMAT, "traversal rejected");
}

static void test_zip_rejects(void) {
    printf("test_zip_rejects\n");

    zip_len = 0;
    add_entry("zz9000-firmware-v2.8.1-zorro3/ZZ9000.CFG",
              (const unsigned char *)cfg, sizeof(cfg) - 1, ENTRY_DEFLATE, 0);
    end_zip();
    CHECK(zip_run(64) == FWREL_ZIP_ERR_NOT_FOUND, "no BOOT.bin");

    zip_len = 0;
    add_entry("a/b/BOOT.bin", boot, sizeof(boot), ENTRY_DEFLATE, 0);
    end_zip();
    CHECK(zip_run(64) == FWREL_ZIP_ERR_NOT_FOUND, "BOOT.bin nested too deep");

    zip_len = 0;
    add_entry("BOOT.bin", boot, sizeof(boot), ENTRY_DEFLATE, 0);
    end_zip();
    CHECK(zip_run(64) == FWREL_ZIP_DONE && extracted_ok(), "BOOT.bin at the root");

    memcpy(boot + 0x24, "ABCD", 4);
    zip_len = 0;
    add_entry("BOOT.bin", boot, sizeof(boot), ENTRY_DEFLATE, 0);
    end_zip();
    CHECK(zip_run(64) == FWREL_ZIP_ERR_HEADER, "not a Zynq boot image");
    make_boot();

    zip_len = 0;
    add_entry("BOOT.bin", boot, 4096, ENTRY_DEFLATE, 0);
    end_zip();
    CHECK(zip_run(64) == FWREL_ZIP_ERR_SIZE, "implausibly small image");

    memcpy(zip_buf, "<!DOCTYPE html>", 15);
    zip_len = 15;
    CHECK(zip_run(64) == FWREL_ZIP_ERR_FORMAT, "HTML error page");

    zip_len = 0;
    add_entry("BOOT.bin", boot, sizeof(boot), ENTRY_DEFLATE, 0);
    zip_buf[6] = 1; /* encrypted flag */
    CHECK(zip_run(64) == FWREL_ZIP_ERR_UNSUPPORTED, "encrypted entry");
}

int main(void) {
    test_parse_tag();
    test_compare();
    test_compare_prerelease();
    test_compare_candidates();
    test_running_identity();
    test_download_stamp();
    test_variant_detect();
    test_asset_name();
    test_json();
    test_release_read();
    test_release_list();
    test_driver_asset();
    test_sha256();
    test_split_url();
    test_http_head();
    test_chunked();
    test_zip_extract();
    test_bundle_extract();
    test_zip_rejects();
    printf("\n%d checks, %d failures\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
