/* Running firmware identity for ZZTop. SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef FW_IDENTITY_H
#define FW_IDENTITY_H

#include <stdio.h>
#include <string.h>
#include "fw_release.h"

/* Release CI checks this stamp in BOOT.bin. The ZIP reader can split it
 * anywhere, including in the middle of the commit ID. */
struct fwrel_stamp {
    size_t matched;
    char build[13];
    int complete;
};

static inline void fwrel_stamp_feed(struct fwrel_stamp *s, const uint8_t *data,
                                    size_t len)
{
    static const char pattern[] = "[boot] build git=???????????? dirty=clean date=";
    const size_t start = sizeof("[boot] build git=") - 1;

    if (s->complete)
        return;
    while (len) {
        char expected, c;
        if (!s->matched) {
            const uint8_t *p = memchr(data, '[', len);
            if (!p)
                return;
            len -= (size_t)(p - data);
            data = p;
        }
        c = (char)*data++;
        len--;
        expected = pattern[s->matched];
        if (expected == '?' && ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
            s->build[s->matched - start] = c;
        else if (expected == '?' || c != expected) {
            s->matched = c == '[';
            continue;
        }
        if (++s->matched == sizeof(pattern) - 1) {
            s->build[12] = '\0';
            s->complete = 1;
            return;
        }
    }
}

static inline unsigned fwrel_candidate_rc(unsigned major, unsigned minor,
                                           unsigned patch, const char *tag)
{
    struct fwrel_version v;
    return fwrel_parse_tag(tag, &v) && v.major == major && v.minor == minor &&
           v.patch == patch ? v.rc : 0;
}

/* The version registers omit the RC suffix. Match the running build, never
 * the last tag downloaded: it may still be waiting for a power cycle.
 * RC1 predates the build ID. See RELEASING.md for new candidates. */
static inline unsigned fwrel_running_rc(unsigned major, unsigned minor,
                                       unsigned patch, const char *build)
{
    static const struct { const char *build, *tag; } candidates[] = {
        { "3712cca5d9d7", "v3.0.0-rc2" },
        { "884f984344b7", "v3.0.0-rc3" },
    };
    size_t i;

    for (i = 0; i < sizeof(candidates) / sizeof(candidates[0]); ++i) {
        if (strcmp(build, candidates[i].build) == 0)
            return fwrel_candidate_rc(major, minor, patch, candidates[i].tag);
    }
    return 0;
}

static inline void fwrel_version_text(char *buf, size_t size,
                                      const struct fwrel_version *v,
                                      int patch_known, const char *build)
{
    int n;
    if (!patch_known)
        n = snprintf(buf, size, "%u.%u", v->major, v->minor);
    else if (v->rc)
        n = snprintf(buf, size, "%u.%u.%u-rc%u", v->major, v->minor,
                     v->patch, v->rc);
    else
        n = snprintf(buf, size, "%u.%u.%u", v->major, v->minor, v->patch);
    if (*build && n > 0 && (size_t)n < size)
        snprintf(buf + n, size - (size_t)n, ", build %s", build);
}

#endif
