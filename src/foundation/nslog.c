/*
 * nslog.c — NSLog: deterministic formatted output to stderr (no timestamp).
 * The variadic integer/pointer arguments are read from the host x0..x5
 * shim-call registers; %f-style arguments read the FP snapshot.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>

#include "../objc_internal.h"

void NSLog(void *fmt, ...) {
    const char *cfmt = "";
    if (fmt && mb_nsstring_is_obj(fmt))
        cfmt = mb_nsstring_cstr(fmt, NULL);
    else if (fmt)
        cfmt = (const char *)fmt;

    uint64_t iregs[8];
    memset(iregs, 0, sizeof(iregs));
    va_list ap;
    va_start(ap, fmt);
    for (int i = 0; i < 8; i++)
        iregs[i] = va_arg(ap, uint64_t);
    va_end(ap);

    size_t len = 0;
    char *out = mb_format_build(cfmt, iregs, 8, mb_objc_fp_snapshot(), &len);
    if (!out) return;
    fwrite(out, 1, len, stderr);
    fputc('\n', stderr);
    fflush(stderr);
    free(out);
}

void *mb_nslog_format(void *fmt, uint64_t *iregs, int niregs,
                      const mb_fp_snapshot_t *fp) {
    const char *cfmt = "";
    if (fmt && mb_nsstring_is_obj(fmt))
        cfmt = mb_nsstring_cstr(fmt, NULL);
    else if (fmt)
        cfmt = (const char *)fmt;
    return mb_nsstring_format_from_regs(cfmt, iregs, niregs, fp);
}
