/*
 * ns_regex.c — minimal NSRegularExpression over POSIX regcomp/regexec.
 *
 * Scope: options 0 and NSRegularExpressionCaseInsensitive only (other
 * regex option bits are an explicit error); number-of-matches API only;
 * matching options must be 0; POSIX C-locale byte semantics, no ICU,
 * no named groups, no capture result objects.  The compiled regex_t is
 * created and regfree'd within each call, so no per-object cleanup hook
 * is required on main (agent C's mb_objc_object_cleanup is not edited).
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <regex.h>

#include "../objc_internal.h"
#define MB_FOUNDATION_IO_IMPL
#include "../mb_foundation_io.h"

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5
#define UNUSED6 (void)sel; (void)a2; (void)a3; (void)a4; (void)a5

static mb_class_t *g_regex_cls;

int mb_h_io_regex_check_pattern(const char *pattern, unsigned options,
                                char *err, size_t errlen) {
    if (!pattern) {
        if (err && errlen) snprintf(err, errlen, "NULL pattern");
        return -1;
    }
    if (options & ~(unsigned)NSRegularExpressionCaseInsensitive) {
        if (err && errlen)
            snprintf(err, errlen,
                     "unsupported regular expression options 0x%x",
                     options);
        return -1;
    }
    int flags = REG_EXTENDED;
    if (options & NSRegularExpressionCaseInsensitive) flags |= REG_ICASE;
    regex_t re;
    int rc = regcomp(&re, pattern, flags);
    if (rc != 0) {
        if (err && errlen) regerror(rc, &re, err, errlen);
        return -1;
    }
    regfree(&re);
    return 0;
}

size_t mb_fio_regex_count(const mb_fio_regex_request_t *req) {
    if (!req || !req->pattern || !req->subject) return (size_t)-1;
    if (req->matching_options != 0) {
        if (req->err && req->errlen)
            snprintf(req->err, req->errlen,
                     "unsupported matching options 0x%x",
                     req->matching_options);
        return (size_t)-1;
    }
    if (req->range_location > req->subject_len ||
        req->range_length > req->subject_len - req->range_location)
        return 0;
    if (req->regex_options & ~(unsigned)NSRegularExpressionCaseInsensitive) {
        if (req->err && req->errlen)
            snprintf(req->err, req->errlen,
                     "unsupported regular expression options 0x%x",
                     req->regex_options);
        return (size_t)-1;
    }
    int flags = REG_EXTENDED;
    if (req->regex_options & NSRegularExpressionCaseInsensitive)
        flags |= REG_ICASE;
    regex_t re;
    int rc = regcomp(&re, req->pattern, flags);
    if (rc != 0) {
        if (req->err && req->errlen) regerror(rc, &re, req->err, req->errlen);
        return (size_t)-1;
    }
    size_t sub_len = req->range_length;
    char *sub = (char *)malloc(sub_len + 1);
    if (!sub) {
        regfree(&re);
        if (req->err && req->errlen)
            snprintf(req->err, req->errlen, "out of memory");
        return (size_t)-1;
    }
    if (sub_len)
        memcpy(sub, req->subject + req->range_location, sub_len);
    sub[sub_len] = '\0';

    size_t count = 0, offset = 0;
    while (offset <= sub_len) {
        regmatch_t m;
        int e = regexec(&re, sub + offset, 1, &m, 0);
        if (e == REG_NOMATCH) break;
        if (e != 0) {
            if (req->err && req->errlen)
                regerror(e, &re, req->err, req->errlen);
            count = (size_t)-1;
            break;
        }
        count++;
        size_t end = (m.rm_eo >= 0) ? (size_t)m.rm_eo : 0;
        if (end > sub_len - offset) end = sub_len - offset;
        if (end > 0) {
            offset += end;
        } else {
            if (offset >= sub_len) break;
            offset++;
        }
    }
    free(sub);
    regfree(&re);
    return count;
}

static u64 re_class_withPattern(ARGS6) {
    (void)sel; (void)a5;
    char msg[256] = {0};
    mb_h_io_clear_error((void *)(uintptr_t)a4);
    size_t plen = 0;
    const char *pattern = mb_h_io_cstr_obj(P(a2), &plen);
    if (!pattern) {
        mb_h_io_set_error((void *)(uintptr_t)a4, 2048,
                          "regularExpressionWithPattern: nil pattern");
        return 0;
    }
    unsigned options = (unsigned)a3;
    if (mb_h_io_regex_check_pattern(pattern, options, msg,
                                    sizeof(msg)) != 0) {
        mb_h_io_set_error((void *)(uintptr_t)a4, 2048, "%s",
                          msg[0] ? msg : "invalid regular expression");
        return 0;
    }
    mb_class_t *cls = (mb_class_t *)P(self);
    if (!cls) cls = g_regex_cls;
    void *obj = mb_objc_alloc_raw(cls, 0);
    if (!obj) {
        mb_h_io_set_error((void *)(uintptr_t)a4, 2048, "out of memory");
        return 0;
    }
    char *g = (char *)mb_objc_guest_alloc(plen + 1);
    if (!g) {
        objc_release(obj);
        mb_h_io_set_error((void *)(uintptr_t)a4, 2048, "out of memory");
        return 0;
    }
    memcpy(g, pattern, plen);
    g[plen] = '\0';
    mb_h_io_regex_t *re = (mb_h_io_regex_t *)obj;
    re->pattern = g;
    re->options = options;
    return U(objc_autorelease(obj));
}

static u64 re_numberOfMatches(ARGS6) {
    (void)sel;
    mb_h_io_regex_t *re = (mb_h_io_regex_t *)P(self);
    if (!re || !re->pattern) return 0;
    size_t slen = 0;
    const char *subject = mb_h_io_cstr_obj(P(a2), &slen);
    if (!subject) return 0;
    mb_fio_regex_request_t req;
    memset(&req, 0, sizeof(req));
    req.pattern = re->pattern;
    req.regex_options = re->options;
    req.subject = subject;
    req.subject_len = slen;
    req.range_location = (size_t)a4;
    req.range_length = (size_t)a5;
    req.matching_options = (unsigned)a3;
    size_t n = mb_fio_regex_count(&req);
    return n == (size_t)-1 ? 0 : (u64)n;
}

static const mb_host_method_t *regex_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"numberOfMatchesInString:options:range:",
         "Q48@0:8@16Q24{_NSRange=QQ}32",
         (void *)re_numberOfMatches},
        {NULL, NULL, NULL}
    };
    return m;
}

static const mb_host_method_t *regex_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"regularExpressionWithPattern:options:error:",
         "@40@0:8@16Q24^@32", (void *)re_class_withPattern},
        {NULL, NULL, NULL}
    };
    return m;
}

void *mb_h_io_register_regex(void) {
    if (g_regex_cls) return g_regex_cls;
    mb_objc_runtime_init();
    mb_class_t *super = mb_foundation_nsobject_class();
    if (!super) return NULL;
    g_regex_cls = mb_objc_host_class_create("NSRegularExpression", super, 24,
                                            regex_instance_methods());
    if (g_regex_cls)
        mb_objc_host_add_methods(g_regex_cls, 1, regex_class_methods());
    return g_regex_cls;
}

void *NSRegularExpression_class(void) {
    return (void *)mb_h_io_register_regex();
}
