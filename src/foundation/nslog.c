/*
 * nslog.c — NSLog: deterministic formatted output to stderr (no timestamp).
 *
 * Stack-passed varargs: Apple's ARM64 variadic ABI passes variadic
 * arguments on the guest stack (8-byte slots) at the caller's SP.  Test
 * binaries use the guest _NSLog trampoline in objc_msgsend_stub.S, which
 * calls mb_nslog_va_shim(fmt, sp) with the caller SP; real apps resolve
 * _NSLog to mb_nslog_shim, which reads the SP published by the arm64.c
 * do_branch weak hook (mb_objc_shim_call_sp) when available and otherwise
 * falls back to the old x1..x5 register path.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>

#include "../objc_internal.h"

static const char *mb_nslog_format_string(void *fmt) {
    if (fmt && mb_nsstring_is_obj(fmt)) return mb_nsstring_cstr(fmt, NULL);
    if (fmt) return (const char *)fmt;
    return "";
}

/* Print a formatted line from caller-stack varargs (slot mode). */
uint64_t mb_nslog_va_shim(uint64_t fmt_u, uint64_t sp) {
    void *fmt = (void *)(uintptr_t)fmt_u;
    const char *cfmt = mb_nslog_format_string(fmt);
    size_t len = 0;
    char *out = sp ? mb_format_build_slots(cfmt, sp, &len)
                   : mb_format_build(cfmt, NULL, 0, NULL, &len);
    if (!out) return 0;
    if (getenv("MB_OBJC_DEBUG"))
        fprintf(stderr, "nslogdbg sp=%llx len=%zu\n",
                (unsigned long long)sp, len);
    fwrite(out, 1, len, stderr);
    fputc('\n', stderr);
    fflush(stderr);
    free(out);
    return 0;
}

uint64_t mb_nslog_shim(uint64_t fmt_u, uint64_t a1, uint64_t a2, uint64_t a3,
                       uint64_t a4, uint64_t a5) {
    uint64_t sp = mb_objc_shim_call_sp();
    if (sp) return mb_nslog_va_shim(fmt_u, sp);
    void *fmt = (void *)(uintptr_t)fmt_u;
    const char *cfmt = mb_nslog_format_string(fmt);

    uint64_t iregs[8] = { a1, a2, a3, a4, a5, 0, 0, 0 };
    if (getenv("MB_OBJC_DEBUG"))
        fprintf(stderr, "nslogdbg fmt=%llx a1=%llx a2=%llx a3=%llx\n",
                (unsigned long long)fmt_u, (unsigned long long)a1,
                (unsigned long long)a2, (unsigned long long)a3);
    size_t len = 0;
    char *out = mb_format_build(cfmt, iregs, 8, mb_objc_fp_snapshot(), &len);
    if (!out) return 0;
    fwrite(out, 1, len, stderr);
    fputc('\n', stderr);
    fflush(stderr);
    free(out);
    return 0;
}

void NSLog(void *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    uint64_t a[5] = {0, 0, 0, 0, 0};
    for (int i = 0; i < 5; i++)
        a[i] = va_arg(ap, uint64_t);
    va_end(ap);
    mb_nslog_shim((uint64_t)(uintptr_t)fmt, a[0], a[1], a[2], a[3], a[4]);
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
