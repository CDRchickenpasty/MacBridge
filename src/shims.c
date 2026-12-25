/*
 * shims.c — libSystem-compatible shims for MacBridge (Milestone 2-3).
 *
 * These are host (Linux x86-64) functions callable directly from guest code
 * because Darwin's x86-64 C ABI is System V-compatible. Functions whose Darwin
 * argument/return conventions differ (open flags, mmap flags, struct stat) are
 * translated here.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdarg.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <sys/uio.h>
#include <sys/random.h>
#include <sys/auxv.h>
#include <elf.h>
#include <limits.h>

#include "mb_cf.h"
#include "mb_appkit.h"
#include "mb_cg.h"
#include "mb_ct.h"
#include "mb_foundation_io.h"
#include "mb_dispatch.h"
#include "mb_xpc.h"
#include "shims.h"
#include "mb_unwind.h"
#include "darwin_syscall.h"
#include "mb_thread.h"
#include "mb_tls.h"
#include "mb_mach_ipc.h"
#include "mb_shim_abi.h"
#include "mb_dyld.h"
#include <math.h>

int mb_guest_exit_requested;
int mb_guest_exit_code;

_Static_assert(sizeof(struct stat) == 144, "Linux x86-64 struct stat expected to be 144 bytes");

/* Data symbols exposed to the guest. */
static FILE *mb_stdoutp;
static FILE *mb_stderrp;
static FILE *mb_stdinp;
static char *mb_progname;
static int mb_nxargc;
static char **mb_nxargv;

/* Agent A Wave 4: libSystem stack-protector guard (Mach-O
 * ___stack_chk_guard / C __stack_chk_guard).  A data symbol, not a
 * function; shims_ctor initialises the 8-byte guard from
 * getauxval(AT_RANDOM) before main.  The fixed constant is only the
 * fallback when getauxval fails or yields zero. */
#ifndef AT_RANDOM
#define AT_RANDOM 25
#endif
static uintptr_t g_stack_chk_guard = 0x9e3779b97f4a7c15ULL;

/* Trivial C runtime handle slot (Mach-O ___dso_handle / C __dso_handle):
 * only its address/handle is observed by static destructor registration. */
static uintptr_t g_dso_handle;

static void shim_stack_chk_guard_init(void) {
    unsigned long at_random = getauxval(AT_RANDOM);
    if (at_random) {
        uintptr_t canary = 0;
        memcpy(&canary, (const void *)(uintptr_t)at_random, sizeof(canary));
        if (canary) g_stack_chk_guard = canary;
    }
}

void mb_shims_set_args(int argc, char **argv) {
    mb_nxargc = argc;
    mb_nxargv = argv;
    if (argc > 0) mb_progname = argv[0];
}

__attribute__((constructor))
static void shims_ctor(void) {
    shim_stack_chk_guard_init();
    g_dso_handle = (uintptr_t)&g_dso_handle;
    mb_stdoutp = stdout;
    mb_stderrp = stderr;
    mb_stdinp = stdin;
}

void mb_shims_init(void) {
    shim_stack_chk_guard_init();
    g_dso_handle = (uintptr_t)&g_dso_handle;
    mb_stdoutp = stdout;
    mb_stderrp = stderr;
    mb_stdinp = stdin;
    mb_foundation_io_init();
}

/* ---------------------------------------------------------------- syscalls */

static ssize_t shim_write(int fd, const void *buf, size_t n) { return write(fd, buf, n); }
static ssize_t shim_read(int fd, void *buf, size_t n) { return read(fd, buf, n); }
static int shim_close(int fd) { return close(fd); }

static int shim_open(const char *path, int flags, ...) {
    mode_t mode = 0;
    if (flags & 0x200) { /* Darwin O_CREAT */
        va_list ap; va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    return open(path, mb_open_flags_darwin_to_linux(flags), mode);
}

static off_t shim_lseek(int fd, off_t off, int whence) { return lseek(fd, off, whence); }
static int shim_access(const char *path, int mode) { return access(path, mode); }
static pid_t shim_getpid(void) { return getpid(); }

static void convert_stat(const struct stat *st, void *out) {
    uint8_t lin[144];
    memcpy(lin, st, 144);
    mb_convert_linux_stat_to_darwin(lin, (uint8_t *)out);
}

static int shim_fstat(int fd, void *buf) {
    struct stat st;
    if (fstat(fd, &st) != 0) return -1;
    convert_stat(&st, buf);
    return 0;
}

static int shim_stat(const char *path, void *buf) {
    struct stat st;
    if (stat(path, &st) != 0) return -1;
    convert_stat(&st, buf);
    return 0;
}

static int shim_lstat(const char *path, void *buf) {
    struct stat st;
    if (lstat(path, &st) != 0) return -1;
    convert_stat(&st, buf);
    return 0;
}

static void *shim_mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off) {
    int lflags = mb_mmap_flags_darwin_to_linux(flags);
    return mmap(addr, len, prot, lflags, fd, off);
}

static int shim_munmap(void *addr, size_t len) { return munmap(addr, len); }
static int shim_mprotect(void *addr, size_t len, int prot) { return mprotect(addr, len, prot); }

/* ---------------------------------------------------------------- process */

static void shim_exit(int status) {
    mb_guest_exit_requested = 1;
    mb_guest_exit_code = status & 0xff;
}
static void shim__exit(int status) {
    mb_guest_exit_requested = 1;
    mb_guest_exit_code = status & 0xff;
}
static void shim_abort(void) {
    mb_guest_exit_requested = 1;
    mb_guest_exit_code = 134;
}

static char *shim_getenv(const char *name) { return getenv(name); }
static int shim_setenv(const char *n, const char *v, int o) { return setenv(n, v, o); }
static int shim_unsetenv(const char *n) { return unsetenv(n); }

static int *shim_error(void) { return &errno; }

/* ---------------------------------------------------------------- memory */

static void *shim_malloc(size_t n) { return malloc(n); }
static void *shim_calloc(size_t a, size_t b) { return calloc(a, b); }
static void *shim_realloc(void *p, size_t n) { return realloc(p, n); }
static void shim_free(void *p) {
    extern int mb_objc_guest_ptr(const void *p);
    if (!p || mb_objc_guest_ptr(p)) return;
    free(p);
}
static int shim_posix_memalign(void **p, size_t align, size_t n) { return posix_memalign(p, align, n); }

static void *shim_memcpy(void *d, const void *s, size_t n) { return memcpy(d, s, n); }
static void *shim_memmove(void *d, const void *s, size_t n) { return memmove(d, s, n); }
static void *shim_memset(void *d, int c, size_t n) { return memset(d, c, n); }
static int shim_memcmp(const void *a, const void *b, size_t n) { return memcmp(a, b, n); }
static void *shim_memchr(const void *s, int c, size_t n) { return (void *)(uintptr_t)memchr(s, c, n); }
static void shim_bzero(void *s, size_t n) { memset(s, 0, n); }

/* ---------------------------------------------------------------- strings */

static size_t shim_strlen(const char *s) { return strlen(s); }
static int shim_strcmp(const char *a, const char *b) { return strcmp(a, b); }
static int shim_strncmp(const char *a, const char *b, size_t n) { return strncmp(a, b, n); }
static char *shim_strcpy(char *d, const char *s) { return strcpy(d, s); }
static char *shim_strncpy(char *d, const char *s, size_t n) { return strncpy(d, s, n); }
static char *shim_strcat(char *d, const char *s) { return strcat(d, s); }
static char *shim_strncat(char *d, const char *s, size_t n) { return strncat(d, s, n); }
static char *shim_strchr(const char *s, int c) { return (char *)(uintptr_t)strchr(s, c); }
static char *shim_strrchr(const char *s, int c) { return (char *)(uintptr_t)strrchr(s, c); }
static char *shim_strstr(const char *h, const char *n) { return (char *)(uintptr_t)strstr(h, n); }
static char *shim_strdup(const char *s) { return strdup(s); }
static char *shim_strndup(const char *s, size_t n) { return strndup(s, n); }
static int shim_strcasecmp(const char *a, const char *b) { return strcasecmp(a, b); }
static int shim_strncasecmp(const char *a, const char *b, size_t n) { return strncasecmp(a, b, n); }

/* ---------------------------------------------------------------- stdio */
/* Darwin's FILE* is opaque; our shims use glibc FILE* internally. */

static int shim_printf(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    int r = vprintf(fmt, ap);
    va_end(ap);
    return r;
}

static int shim_fprintf(FILE *f, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    int r = vfprintf(f ? f : stdout, fmt, ap);
    va_end(ap);
    return r;
}

static int shim_vfprintf(FILE *f, const char *fmt, va_list ap) {
    return vfprintf(f ? f : stdout, fmt, ap);
}

static int shim_sprintf(char *buf, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    int r = vsprintf(buf, fmt, ap);
    va_end(ap);
    return r;
}

static int shim_snprintf(char *buf, size_t n, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    int r = vsnprintf(buf, n, fmt, ap);
    va_end(ap);
    return r;
}

static int shim_puts(const char *s) { return puts(s); }
static int shim_putchar(int c) { return putchar(c); }
static int shim_fputs(const char *s, FILE *f) { return fputs(s, f ? f : stdout); }
static int shim_fputc(int c, FILE *f) { return fputc(c, f ? f : stdout); }
static size_t shim_fwrite(const void *p, size_t sz, size_t n, FILE *f) { return fwrite(p, sz, n, f ? f : stdout); }
static size_t shim_fread(void *p, size_t sz, size_t n, FILE *f) { return fread(p, sz, n, f ? f : stdin); }
static FILE *shim_fopen(const char *path, const char *mode) { return fopen(path, mode); }
static int shim_fclose(FILE *f) { return fclose(f); }
static int shim_fflush(FILE *f) { return fflush(f); }
static char *shim_fgets(char *s, int n, FILE *f) { return fgets(s, n, f ? f : stdin); }

/* ---------------------------------------------------------------- stdlib */

static int shim_atoi(const char *s) { return atoi(s); }
static long shim_atol(const char *s) { return atol(s); }
static long long shim_atoll(const char *s) { return atoll(s); }
static long shim_strtol(const char *s, char **e, int b) { return strtol(s, e, b); }
static unsigned long shim_strtoul(const char *s, char **e, int b) { return strtoul(s, e, b); }
static long long shim_strtoll(const char *s, char **e, int b) { return strtoll(s, e, b); }
static unsigned long long shim_strtoull(const char *s, char **e, int b) { return strtoull(s, e, b); }
static double shim_strtod(const char *s, char **e) { return strtod(s, e); }

static void shim_qsort(void *base, size_t n, size_t sz, int (*cmp)(const void *, const void *)) {
    qsort(base, n, sz, cmp);
}

/* ---------------------------------------------------------------- files */

static int shim_isatty(int fd) { return isatty(fd); }
static int shim_dup(int fd) { return dup(fd); }
static int shim_dup2(int a, int b) { return dup2(a, b); }
static int shim_pipe(int fds[2]) { return pipe(fds); }
static int shim_unlink(const char *p) { return unlink(p); }
static int shim_rename(const char *a, const char *b) { return rename(a, b); }
static int shim_mkdir(const char *p, mode_t m) { return mkdir(p, m); }
static int shim_rmdir(const char *p) { return rmdir(p); }
static int shim_chdir(const char *p) { return chdir(p); }
static char *shim_getcwd(char *buf, size_t sz) { return getcwd(buf, sz); }

/* ---------------------------------------------------------------- time */

static int shim_gettimeofday(struct timeval *tv, void *tz) { return gettimeofday(tv, tz); }
static time_t shim_time(time_t *t) { return time(t); }
static int shim_clock_gettime(clockid_t clk, struct timespec *ts) { return clock_gettime(clk, ts); }
static int shim_nanosleep(const struct timespec *req, struct timespec *rem) { return nanosleep(req, rem); }
static int shim_usleep(useconds_t us) { return usleep(us); }
static unsigned int shim_sleep(unsigned int s) { return sleep(s); }

static uint64_t shim_mach_absolute_time(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

typedef struct { uint32_t numer, denom; } mb_mach_timebase_info_t;
static int shim_mach_timebase_info(mb_mach_timebase_info_t *info) {
    if (info) { info->numer = 1; info->denom = 1; }
    return 0;
}

static uid_t shim_getuid(void) { return getuid(); }
static uid_t shim_geteuid(void) { return geteuid(); }
static gid_t shim_getgid(void) { return getgid(); }
static gid_t shim_getegid(void) { return getegid(); }

/* ---------------------------------------------------------------- random */
/* Portable helpers (Ubuntu 22.04's glibc lacks arc4random). */
static uint32_t shim_arc4random(void) {
    uint32_t v = 0;
    if (getrandom(&v, sizeof(v), 0) != (ssize_t)sizeof(v)) {
        int fd = open("/dev/urandom", O_RDONLY);
        if (fd >= 0) {
            ssize_t r = read(fd, &v, sizeof(v));
            (void)r;
            close(fd);
        }
    }
    return v;
}
static uint32_t shim_arc4random_uniform(uint32_t bound) {
    if (bound == 0) return 0;
    uint32_t threshold = (uint32_t)(-bound) % bound;
    uint32_t r;
    do { r = shim_arc4random(); } while (r < threshold);
    return r % bound;
}
static void shim_arc4random_buf(void *buf, size_t n) {
    uint8_t *p = (uint8_t *)buf;
    size_t done = 0;
    if (getrandom(buf, n, 0) == (ssize_t)n) return;
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd < 0) return;
    while (done < n) {
        ssize_t r = read(fd, p + done, n - done);
        if (r <= 0) break;
        done += (size_t)r;
    }
    close(fd);
}

/* ---------------------------------------------------------------- stack check */

static void shim_stack_chk_fail(void) {
    static const char msg[] = "mb-loader: guest stack smashing detected\n";
    ssize_t written = write(STDERR_FILENO, msg, sizeof(msg) - 1);
    (void)written;
    abort();
}

/* ================================================================ agent A
 * Wave 3: full-register shim ABI (src/mb_shim_abi.h), by-value CG/CT
 * adapters, os_log, platform version probes, libm and libSystem
 * additions.  Scope and known gaps: tests/programs/agent-a/
 * SHIM_ABI_DESIGN.md and SHIM_GAP_AUDIT.md. */

/* ---------------------------------------------------------------- ABI state */

static _Thread_local mb_shim_abi_v_t t_abi;
static _Thread_local uint64_t t_abi_sp;
static _Thread_local int t_abi_pending;
static _Thread_local int t_abi_last_fp;

typedef int (*mb_shim_fp_fn)(mb_shim_abi_v_t *abi);
typedef struct {
    const char *name;
    mb_shim_fp_fn fn;
} abi_fp_entry_t;

void mb_shim_abi_prepare(uint64_t sp, const uint64_t *x, const uint64_t *v) {
    memset(&t_abi, 0, sizeof(t_abi));
    if (x)
        for (size_t i = 0; i < 8; i++) t_abi.x[i] = x[i];
    if (v)
        for (size_t i = 0; i < 8; i++) t_abi.d[i] = v[2 * i];
    t_abi_sp = sp;
    t_abi_pending = 1;
    t_abi_last_fp = 0;
}

void mb_shim_abi_finish(uint64_t *x, uint64_t *v) {
    if (t_abi_last_fp) {
        if (x) x[1] = t_abi.x[1];
        if (v)
            for (size_t i = 0; i < 4; i++) {
                v[2 * i] = t_abi.v[i][0];
                v[2 * i + 1] = t_abi.v[i][1];
            }
    }
    t_abi_pending = 0;
    t_abi_last_fp = 0;
}

static double abi_d(const mb_shim_abi_v_t *abi, int i) {
    double v;
    memcpy(&v, &abi->d[i], sizeof(v));
    return v;
}

static void abi_set_vd(mb_shim_abi_v_t *abi, int i, double v) {
    uint64_t bits;
    memcpy(&bits, &v, sizeof(bits));
    abi->v[i][0] = bits;
    abi->v[i][1] = 0;
}

static void *abi_fn_addr(mb_shim_fp_fn f) {
    void *p = NULL;
    memcpy(&p, &f, sizeof(p));
    return p;
}

/* Readable guest memory on the current thread (image segments, worker
 * synthetic segments or the guest stack). */
static int abi_guest_mem(uint64_t addr, size_t len) {
    if (!addr || len == 0) return 0;
    if (addr + len < addr) return 0;
    return mb_shim_abi_guest_readable(addr, len);
}

/* Geometry/color magnitudes: zero or a finite ordinary value.  Subnormal
 * bit patterns (a host pointer read as a double) and huge values are
 * rejected, so a stale register is not taken for a guest struct. */
static int abi_plausible_double(double v) {
    uint64_t b;
    memcpy(&b, &v, sizeof(b));
    if ((b & 0x7ff0000000000000ULL) == 0x7ff0000000000000ULL) return 0;
    double a = v < 0.0 ? -v : v;
    if (a == 0.0) return 1;
    return a >= 1e-3 && a <= 1e9;
}

static int abi_guest_doubles(uint64_t p, int ndoubles) {
    if (!abi_guest_mem(p, (size_t)ndoubles * sizeof(double))) return 0;
    for (int i = 0; i < ndoubles; i++) {
        double v;
        memcpy(&v, (const void *)(uintptr_t)(p + (uint64_t)i * 8),
               sizeof(v));
        if (!abi_plausible_double(v)) return 0;
    }
    return 1;
}

static int abi_guest_cstring(uint64_t p) {
    if (!abi_guest_mem(p, 1)) return 0;
    for (size_t i = 0; i < 64; i++) {
        if (!abi_guest_mem(p + i, 1)) return 0;
        if (*(const char *)(uintptr_t)(p + i) == '\0') return 1;
    }
    return 0;
}

/* Live CoreGraphics contexts created through the pass-through wrapper,
 * so _CTLineDraw can tell F's (ctx, line, &origin) pointer form from
 * Apple's (line, ctx) by-value spelling. */
#define ABI_MAX_CG_CONTEXTS 64
static void *g_abi_cg_contexts[ABI_MAX_CG_CONTEXTS];
static size_t g_abi_cg_context_count;

static int abi_known_ctx(uint64_t p) {
    for (size_t i = 0; i < g_abi_cg_context_count; i++)
        if (g_abi_cg_contexts[i] == (void *)(uintptr_t)p) return 1;
    return 0;
}

static void abi_record_ctx(void *ctx) {
    if (!ctx || abi_known_ctx((uint64_t)(uintptr_t)ctx) ||
        g_abi_cg_context_count >= ABI_MAX_CG_CONTEXTS)
        return;
    g_abi_cg_contexts[g_abi_cg_context_count++] = ctx;
}

static void abi_forget_ctx(void *ctx) {
    for (size_t i = 0; i < g_abi_cg_context_count; i++) {
        if (g_abi_cg_contexts[i] != ctx) continue;
        g_abi_cg_contexts[i] = g_abi_cg_contexts[--g_abi_cg_context_count];
        return;
    }
}

/* ---------------------------------------------------------------- CG adapters */

/* The Apple by-value ABI puts CGRect/CGPoint/CGColorComponents/CGFloat
 * in d0..d3/d0..d1/d0; F's pointer-form core passes a guest pointer in
 * x1 (or x1..x3).  The pointer shape is preferred when x1 is readable
 * guest memory holding plausible doubles (see known gaps). */
static void abi_take_rect(const mb_shim_abi_v_t *abi, CGRect *rect) {
    if (abi_guest_doubles(abi->x[1], 4)) {
        memcpy(rect, (const void *)(uintptr_t)abi->x[1], sizeof(*rect));
        return;
    }
    rect->origin.x = abi_d(abi, 0);
    rect->origin.y = abi_d(abi, 1);
    rect->size.width = abi_d(abi, 2);
    rect->size.height = abi_d(abi, 3);
}

static void abi_take_point(const mb_shim_abi_v_t *abi, CGPoint *point) {
    if (abi_guest_doubles(abi->x[1], 2)) {
        memcpy(point, (const void *)(uintptr_t)abi->x[1], sizeof(*point));
        return;
    }
    point->x = abi_d(abi, 0);
    point->y = abi_d(abi, 1);
}

static void abi_take_components(const mb_shim_abi_v_t *abi,
                                CGColorComponents *c) {
    if (abi_guest_doubles(abi->x[1], 4)) {
        memcpy(c, (const void *)(uintptr_t)abi->x[1], sizeof(*c));
        return;
    }
    c->r = abi_d(abi, 0);
    c->g = abi_d(abi, 1);
    c->b = abi_d(abi, 2);
    c->a = abi_d(abi, 3);
}

static double abi_take_scalar(const mb_shim_abi_v_t *abi) {
    if (abi_guest_doubles(abi->x[1], 1)) {
        double v;
        memcpy(&v, (const void *)(uintptr_t)abi->x[1], sizeof(v));
        return v;
    }
    return abi_d(abi, 0);
}

static int abi_cg_create_with_bitmap(mb_shim_abi_v_t *abi) {
    CGContextRef ctx = CGContextCreateWithBitmap(
        (size_t)abi->x[0], (size_t)abi->x[1], (size_t)abi->x[2],
        (uint8_t *)(uintptr_t)abi->x[3]);
    if (ctx) abi_record_ctx(ctx);
    abi->x[0] = (uint64_t)(uintptr_t)ctx;
    return 1;
}

static int abi_cg_release(mb_shim_abi_v_t *abi) {
    void *ctx = (void *)(uintptr_t)abi->x[0];
    abi_forget_ctx(ctx);
    CGContextRelease((CGContextRef)ctx);
    return 1;
}

static int abi_cg_fill_rect(mb_shim_abi_v_t *abi) {
    CGContextRef ctx = (CGContextRef)(uintptr_t)abi->x[0];
    CGRect r;
    abi_take_rect(abi, &r);
    CGContextFillRect(ctx, &r);
    return 1;
}

static int abi_cg_stroke_rect(mb_shim_abi_v_t *abi) {
    CGContextRef ctx = (CGContextRef)(uintptr_t)abi->x[0];
    CGRect r;
    abi_take_rect(abi, &r);
    CGContextStrokeRect(ctx, &r);
    return 1;
}

static int abi_cg_clear_rect(mb_shim_abi_v_t *abi) {
    CGContextRef ctx = (CGContextRef)(uintptr_t)abi->x[0];
    CGRect r;
    abi_take_rect(abi, &r);
    CGContextClearRect(ctx, &r);
    return 1;
}

static int abi_cg_set_rgb_fill(mb_shim_abi_v_t *abi) {
    CGContextRef ctx = (CGContextRef)(uintptr_t)abi->x[0];
    CGColorComponents c;
    abi_take_components(abi, &c);
    CGContextSetRGBFillColor(ctx, &c);
    return 1;
}

static int abi_cg_set_rgb_stroke(mb_shim_abi_v_t *abi) {
    CGContextRef ctx = (CGContextRef)(uintptr_t)abi->x[0];
    CGColorComponents c;
    abi_take_components(abi, &c);
    CGContextSetRGBStrokeColor(ctx, &c);
    return 1;
}

static int abi_cg_set_alpha(mb_shim_abi_v_t *abi) {
    CGContextRef ctx = (CGContextRef)(uintptr_t)abi->x[0];
    CGFloat a = (CGFloat)abi_take_scalar(abi);
    CGContextSetAlpha(ctx, &a);
    return 1;
}

static int abi_cg_set_line_width(mb_shim_abi_v_t *abi) {
    CGContextRef ctx = (CGContextRef)(uintptr_t)abi->x[0];
    CGFloat w = (CGFloat)abi_take_scalar(abi);
    CGContextSetLineWidth(ctx, &w);
    return 1;
}

static int abi_cg_move_to_point(mb_shim_abi_v_t *abi) {
    CGContextRef ctx = (CGContextRef)(uintptr_t)abi->x[0];
    CGPoint p;
    abi_take_point(abi, &p);
    CGContextMoveToPoint(ctx, &p);
    return 1;
}

static int abi_cg_add_line_to_point(mb_shim_abi_v_t *abi) {
    CGContextRef ctx = (CGContextRef)(uintptr_t)abi->x[0];
    CGPoint p;
    abi_take_point(abi, &p);
    CGContextAddLineToPoint(ctx, &p);
    return 1;
}

static int abi_cg_add_curve_to_point(mb_shim_abi_v_t *abi) {
    CGContextRef ctx = (CGContextRef)(uintptr_t)abi->x[0];
    CGPoint p[3];
    if (abi_guest_doubles(abi->x[1], 2) &&
        abi_guest_doubles(abi->x[2], 2) &&
        abi_guest_doubles(abi->x[3], 2)) {
        memcpy(&p[0], (const void *)(uintptr_t)abi->x[1], sizeof(p[0]));
        memcpy(&p[1], (const void *)(uintptr_t)abi->x[2], sizeof(p[1]));
        memcpy(&p[2], (const void *)(uintptr_t)abi->x[3], sizeof(p[2]));
    } else {
        p[0].x = abi_d(abi, 0);
        p[0].y = abi_d(abi, 1);
        p[1].x = abi_d(abi, 2);
        p[1].y = abi_d(abi, 3);
        p[2].x = abi_d(abi, 4);
        p[2].y = abi_d(abi, 5);
    }
    CGContextAddCurveToPoint(ctx, &p[0], &p[1], &p[2]);
    return 1;
}

static int abi_cg_draw_image(mb_shim_abi_v_t *abi) {
    CGContextRef ctx = (CGContextRef)(uintptr_t)abi->x[0];
    if (abi->x[1] == 0) {
        /* Pointer form with NULL rect (F draws at the image size). */
        CGContextDrawImage(ctx, NULL, (CGImageRef)(uintptr_t)abi->x[2]);
        return 1;
    }
    if (abi_guest_doubles(abi->x[1], 4)) {
        /* Pointer form: (ctx, &rect, image). */
        CGContextDrawImage(ctx, (const CGRect *)(uintptr_t)abi->x[1],
                           (CGImageRef)(uintptr_t)abi->x[2]);
        return 1;
    }
    /* Apple by-value: (ctx, rect, image), so x1 holds the image. */
    CGRect r;
    r.origin.x = abi_d(abi, 0);
    r.origin.y = abi_d(abi, 1);
    r.size.width = abi_d(abi, 2);
    r.size.height = abi_d(abi, 3);
    CGContextDrawImage(ctx, &r, (CGImageRef)(uintptr_t)abi->x[1]);
    return 1;
}

/* ---------------------------------------------------------------- CT adapters */

static const char *abi_font_name(uint64_t x0) {
    if (abi_guest_cstring(x0)) return (const char *)(uintptr_t)x0;
    if (!x0) return NULL;
    return CFStringGetCStringPtr((CFStringRef)(uintptr_t)x0,
                                 kCFStringEncodingUTF8);
}

static int abi_ct_font_create_with_name(mb_shim_abi_v_t *abi) {
    const char *name = abi_font_name(abi->x[0]);
    CGFloat size = (CGFloat)abi_d(abi, 0);
    if (abi_guest_cstring(abi->x[0]) && abi_guest_doubles(abi->x[1], 1)) {
        /* F's pointer form: (C string, &size). */
        memcpy(&size, (const void *)(uintptr_t)abi->x[1], sizeof(size));
    }
    CTFontRef font = CTFontCreateWithName(name, &size);
    abi->x[0] = (uint64_t)(uintptr_t)font;
    return 1;
}

static int abi_ct_line_draw(mb_shim_abi_v_t *abi) {
    if (abi_known_ctx(abi->x[0])) {
        /* F's pointer form: (ctx, line, &origin). */
        CTLineDraw((CGContextRef)(uintptr_t)abi->x[0],
                   (CTLineRef)(uintptr_t)abi->x[1],
                   (const CGPoint *)(uintptr_t)abi->x[2]);
        return 1;
    }
    /* Apple by-value spelling: (line, ctx); draws at origin (0,0). */
    CGPoint origin = { 0.0, 0.0 };
    CTLineDraw((CGContextRef)(uintptr_t)abi->x[1],
               (CTLineRef)(uintptr_t)abi->x[0], &origin);
    return 1;
}

static CGFloat *abi_cgfloat_out(uint64_t p) {
    if (!p || !abi_guest_mem(p, sizeof(CGFloat))) return NULL;
    return (CGFloat *)(uintptr_t)p;
}

static int abi_ct_line_bounds(mb_shim_abi_v_t *abi) {
    CTLineRef line = (CTLineRef)(uintptr_t)abi->x[0];
    CGFloat *pa = abi_cgfloat_out(abi->x[1]);
    CGFloat *pd = abi_cgfloat_out(abi->x[2]);
    CGFloat *pl = abi_cgfloat_out(abi->x[3]);
    CGFloat *pw = abi_guest_doubles(abi->x[4], 1)
                      ? (CGFloat *)(uintptr_t)abi->x[4]
                      : NULL;
    CGFloat w = 0.0;
    if (pw) {
        /* F's pointer form: width out pointer in x4. */
        CTLineGetTypographicBounds(line, pa, pd, pl, pw);
        w = *pw;
    } else {
        /* Apple by-value spelling: width is the double result (v0). */
        CTLineGetTypographicBounds(line, pa, pd, pl, &w);
    }
    abi_set_vd(abi, 0, w);
    return 1;
}

/* ---------------------------------------------------------------- libm FP shims */

#define ABI_MATH1(name)                                                     \
    static int abi_##name(mb_shim_abi_v_t *abi) {                           \
        abi_set_vd(abi, 0, name(abi_d(abi, 0)));                            \
        return 1;                                                           \
    }

#define ABI_MATH2(name)                                                     \
    static int abi_##name(mb_shim_abi_v_t *abi) {                           \
        abi_set_vd(abi, 0, name(abi_d(abi, 0), abi_d(abi, 1)));              \
        return 1;                                                           \
    }

ABI_MATH1(acos)
ABI_MATH1(asin)
ABI_MATH1(atan)
ABI_MATH2(atan2)
ABI_MATH1(cbrt)
ABI_MATH1(ceil)
ABI_MATH2(copysign)
ABI_MATH1(cos)
ABI_MATH1(cosh)
ABI_MATH1(exp)
ABI_MATH1(exp2)
ABI_MATH1(expm1)
ABI_MATH1(fabs)
ABI_MATH1(floor)
ABI_MATH2(fmax)
ABI_MATH2(fmin)
ABI_MATH2(fmod)
ABI_MATH2(hypot)
ABI_MATH1(log)
ABI_MATH1(log10)
ABI_MATH1(log1p)
ABI_MATH1(log2)
ABI_MATH2(pow)
ABI_MATH1(round)
ABI_MATH1(sin)
ABI_MATH1(sinh)
ABI_MATH1(sqrt)
ABI_MATH1(tan)
ABI_MATH1(tanh)

static int abi_ldexp(mb_shim_abi_v_t *abi) {
    abi_set_vd(abi, 0,
               ldexp(abi_d(abi, 0), (int)(abi->x[0] & 0xffffffffu)));
    return 1;
}

static int abi_modf(mb_shim_abi_v_t *abi) {
    double ip = 0.0;
    double fp = modf(abi_d(abi, 0), &ip);
    if (abi_guest_mem(abi->x[0], sizeof(double)))
        memcpy((void *)(uintptr_t)abi->x[0], &ip, sizeof(ip));
    abi_set_vd(abi, 0, fp);
    return 1;
}

/* ---------------------------------------------------------------- test shims */

/* MacBridge-private diagnostic probes (agent A guest tests): verify the
 * full-register argument forwarding and the x0/x1 and v0..v3 results. */
static int abi_test_fp(mb_shim_abi_v_t *abi) {
    uint64_t xsum = 0;
    for (size_t i = 0; i < 8; i++) xsum += abi->x[i];
    abi_set_vd(abi, 0, abi_d(abi, 0) + abi_d(abi, 4) +
                           (double)(abi->x[6] & 0xffff));
    abi_set_vd(abi, 1, abi_d(abi, 1) + abi_d(abi, 5) +
                           (double)(abi->x[7] & 0xffff));
    abi_set_vd(abi, 2, abi_d(abi, 6) + (double)(abi->x[0] & 0xffff));
    abi_set_vd(abi, 3, abi_d(abi, 7) + (double)(abi->x[1] & 0xffff));
    abi->x[0] = xsum;
    abi->x[1] = abi->x[6] ^ abi->x[7];
    return 1;
}

static int abi_test_x01(mb_shim_abi_v_t *abi) {
    uint64_t a = abi->x[0];
    uint64_t b = abi->x[1];
    abi->x[0] = b;
    abi->x[1] = a;
    return 1;
}

/* ---------------------------------------------------------------- FP shim table */

static const abi_fp_entry_t g_abi_fp_shims[] = {
    /* CoreGraphics by-value variants (Apple names, legacy pointer-form
     * fallback for agent F's tests). */
    { "_CGContextCreateWithBitmap", abi_cg_create_with_bitmap },
    { "_CGContextRelease", abi_cg_release },
    { "_CGContextFillRect", abi_cg_fill_rect },
    { "_CGContextStrokeRect", abi_cg_stroke_rect },
    { "_CGContextClearRect", abi_cg_clear_rect },
    { "_CGContextSetRGBFillColor", abi_cg_set_rgb_fill },
    { "_CGContextSetRGBStrokeColor", abi_cg_set_rgb_stroke },
    { "_CGContextSetAlpha", abi_cg_set_alpha },
    { "_CGContextSetLineWidth", abi_cg_set_line_width },
    { "_CGContextMoveToPoint", abi_cg_move_to_point },
    { "_CGContextAddLineToPoint", abi_cg_add_line_to_point },
    { "_CGContextAddCurveToPoint", abi_cg_add_curve_to_point },
    { "_CGContextDrawImage", abi_cg_draw_image },

    /* CoreText by-value variants (Apple names, pointer-form fallback). */
    { "_CTFontCreateWithName", abi_ct_font_create_with_name },
    { "_CTLineDraw", abi_ct_line_draw },
    { "_CTLineGetTypographicBounds", abi_ct_line_bounds },

    /* libm double functions (d0/d0-d1 in, v0 out). */
    { "_acos", abi_acos }, { "_asin", abi_asin }, { "_atan", abi_atan },
    { "_atan2", abi_atan2 }, { "_cbrt", abi_cbrt }, { "_ceil", abi_ceil },
    { "_copysign", abi_copysign }, { "_cos", abi_cos },
    { "_cosh", abi_cosh }, { "_exp", abi_exp }, { "_exp2", abi_exp2 },
    { "_expm1", abi_expm1 }, { "_fabs", abi_fabs },
    { "_floor", abi_floor }, { "_fmax", abi_fmax }, { "_fmin", abi_fmin },
    { "_fmod", abi_fmod }, { "_hypot", abi_hypot }, { "_ldexp", abi_ldexp },
    { "_log", abi_log }, { "_log10", abi_log10 }, { "_log1p", abi_log1p },
    { "_log2", abi_log2 }, { "_modf", abi_modf }, { "_pow", abi_pow },
    { "_round", abi_round }, { "_sin", abi_sin }, { "_sinh", abi_sinh },
    { "_sqrt", abi_sqrt }, { "_tan", abi_tan }, { "_tanh", abi_tanh },

    /* MacBridge-private test probes. */
    { "_mb_shim_test_fp", abi_test_fp },
    { "_mb_shim_test_x01", abi_test_x01 }
};

static void *shim_abi_lookup_fp(const char *name) {
    if (!name) return NULL;
    for (size_t i = 0; i < sizeof(g_abi_fp_shims) / sizeof(g_abi_fp_shims[0]);
         i++)
        if (strcmp(g_abi_fp_shims[i].name, name) == 0)
            return abi_fn_addr(g_abi_fp_shims[i].fn);
    return NULL;
}

mb_shim_abi_kind_t mb_shim_abi_for_fn(void *fn) {
    if (!fn) return MB_SHIM_ABI_INT;
    for (size_t i = 0; i < sizeof(g_abi_fp_shims) / sizeof(g_abi_fp_shims[0]);
         i++)
        if (abi_fn_addr(g_abi_fp_shims[i].fn) == fn) return MB_SHIM_ABI_FP;
    return MB_SHIM_ABI_INT;
}

void *mb_shim_lookup_by_abi(const char *name, mb_shim_abi_kind_t *kind_out) {
    if (kind_out) *kind_out = MB_SHIM_ABI_INT;
    void *p = shim_abi_lookup_fp(name);
    if (p) {
        if (kind_out) *kind_out = MB_SHIM_ABI_FP;
        return p;
    }
    return mb_shim_lookup(name);
}

int mb_shim_call_fp(void *fn, mb_shim_abi_v_t *abi) {
    if (!fn || !abi) return 0;
    for (size_t i = 0; i < sizeof(g_abi_fp_shims) / sizeof(g_abi_fp_shims[0]);
         i++) {
        if (abi_fn_addr(g_abi_fp_shims[i].fn) != fn) continue;
        g_abi_fp_shims[i].fn(abi);
        return 1;
    }
    uint64_t args[6];
    for (size_t i = 0; i < 6; i++) args[i] = abi->x[i];
    uint64_t ret = 0;
    int saved = t_abi_pending;
    t_abi_pending = 0;
    int ok = mb_shim_call(fn, args, &ret);
    t_abi_pending = saved;
    if (!ok) return 0;
    abi->x[0] = ret;
    return 1;
}

/* ---------------------------------------------------------------- libSystem additions */

static uint64_t shim_clock_gettime_nsec_np(uint64_t clk) {
    struct timespec ts;
    clockid_t id;
    switch (clk) {
        case 0: case 5: id = CLOCK_REALTIME; break; /* REALTIME / REALTIME_RAW */
        case 4: case 6: case 8: id = CLOCK_MONOTONIC; break;
        case 12: id = CLOCK_PROCESS_CPUTIME_ID; break;
        case 16: id = CLOCK_THREAD_CPUTIME_ID; break;
        default: errno = EINVAL; return 0;
    }
    if (clock_gettime(id, &ts) != 0) return 0;
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static uint64_t shim_getpagesize(void) {
    long ps = sysconf(_SC_PAGESIZE);
    return ps > 0 ? (uint64_t)ps : 4096;
}

static int shim_uname(void *buf) {
    if (!buf) { errno = EFAULT; return -1; }
    char host[256];
    memset(host, 0, sizeof(host));
    if (gethostname(host, sizeof(host) - 1) != 0) {
        memcpy(host, "localhost", 10);
    }
    host[sizeof(host) - 1] = '\0';
    unsigned char *p = (unsigned char *)buf;
    memset(p, 0, 5 * 256);
    snprintf((char *)p + 0 * 256, 256, "%s", "Darwin");
    snprintf((char *)p + 1 * 256, 256, "%s", host);
    snprintf((char *)p + 2 * 256, 256, "%s", "23.0.0");
    snprintf((char *)p + 3 * 256, 256, "%s",
             "Darwin Kernel Version 23.0.0: MacBridge");
    snprintf((char *)p + 4 * 256, 256, "%s", "arm64");
    return 0;
}

static size_t shim_strlcpy(char *dst, const char *src, size_t n) {
    if (!src) src = "";
    size_t len = strlen(src);
    if (dst && n > 0) {
        size_t copy = len < n - 1 ? len : n - 1;
        memcpy(dst, src, copy);
        dst[copy] = '\0';
    }
    return len;
}

static size_t shim_strlcat(char *dst, const char *src, size_t n) {
    if (!src) src = "";
    if (!dst) return strlen(src);
    size_t dlen = 0;
    while (dlen < n && dst[dlen]) dlen++;
    if (dlen == n) return n + strlen(src);
    size_t slen = strlen(src);
    size_t copy = slen < n - dlen - 1 ? slen : n - dlen - 1;
    memcpy(dst + dlen, src, copy);
    dst[dlen + copy] = '\0';
    return dlen + slen;
}

static size_t shim_strnlen(const char *s, size_t max) {
    size_t i = 0;
    while (i < max && s[i]) i++;
    return i;
}

static size_t shim_strspn(const char *s, const char *accept) {
    size_t i = 0;
    while (s[i] && strchr(accept, s[i])) i++;
    return i;
}

static size_t shim_strcspn(const char *s, const char *reject) {
    size_t i = 0;
    while (s[i] && !strchr(reject, s[i])) i++;
    return i;
}

static char *shim_strpbrk(const char *s, const char *accept) {
    for (; *s; s++)
        if (strchr(accept, *s)) return (char *)(uintptr_t)s;
    return NULL;
}

static void *shim_memmem(const void *h, size_t hlen, const void *n,
                         size_t nlen) {
    if (!h || !n) return NULL;
    if (nlen == 0) return (void *)(uintptr_t)h;
    if (nlen > hlen) return NULL;
    const unsigned char *hp = (const unsigned char *)h;
    const unsigned char *np = (const unsigned char *)n;
    for (size_t i = 0; i + nlen <= hlen; i++)
        if (memcmp(hp + i, np, nlen) == 0)
            return (void *)(uintptr_t)(hp + i);
    return NULL;
}

static int shim_bcmp(const void *a, const void *b, size_t n) {
    return memcmp(a, b, n);
}

static void *shim_dlopen(const char *path, int mode) {
    (void)mode;
    return mb_dyld_dlopen(path);
}

static void *shim_dlsym(void *handle, const char *sym) {
    return mb_dyld_dlsym(handle, sym);
}

static int shim_dlclose(void *handle) {
    return mb_dyld_dlclose(handle);
}

/* ---------------------------------------------------------------- os_log */

struct mb_oslog_handle {
    char *subsystem;
    char *category;
};

static struct mb_oslog_handle g_oslog_default_handle = {
    (char *)"com.apple.os_log", (char *)"default"
};
static void *mb_oslog_default = &g_oslog_default_handle;

static void *shim_os_log_create(const char *subsystem, const char *category) {
    struct mb_oslog_handle *h =
        (struct mb_oslog_handle *)calloc(1, sizeof(*h));
    if (!h) return NULL;
    size_t sl = subsystem ? strlen(subsystem) : 0;
    size_t cl = category ? strlen(category) : 0;
    h->subsystem = (char *)malloc(sl + 1);
    h->category = (char *)malloc(cl + 1);
    if (!h->subsystem || !h->category) {
        free(h->subsystem);
        free(h->category);
        free(h);
        return NULL;
    }
    if (sl) memcpy(h->subsystem, subsystem, sl);
    h->subsystem[sl] = '\0';
    if (cl) memcpy(h->category, category, cl);
    h->category[cl] = '\0';
    return h;
}

static const char *shim_oslog_type_name(uint64_t type) {
    switch (type) {
        case 0: return "default";
        case 1: return "info";
        case 2: return "debug";
        case 16: return "error";
        case 17: return "fault";
        default: return NULL;
    }
}

static void shim_oslog_put(char *out, size_t outsz, size_t *pos, char c) {
    if (*pos + 1 < outsz) out[(*pos)++] = c;
}

static void shim_oslog_puts(char *out, size_t outsz, size_t *pos,
                            const char *s) {
    if (!s) s = "(null)";
    while (*s) shim_oslog_put(out, outsz, pos, *s++);
}

static int shim_oslog_slot(uint64_t sp, size_t *slot, uint64_t *out) {
    uint64_t addr = sp + (uint64_t)(*slot) * 8;
    if (!sp || !mb_shim_abi_guest_readable(addr, 8)) return 0;
    memcpy(out, (const void *)(uintptr_t)addr, sizeof(*out));
    (*slot)++;
    return 1;
}

/* Minimal stack-slot formatter: Apple's arm64 variadic ABI places every
 * variadic argument in an 8-byte slot at the caller SP.  %% %d %i %u %x
 * %X %o %c %s %p %f %g %e, l/ll/z/t/j/h length modifiers and
 * %@ / %{public}@ / %{private}@ / %{sensitive}@ (printed as a C string). */
static void shim_oslog_format(char *out, size_t outsz, const char *fmt,
                              uint64_t sp) {
    size_t pos = 0;
    size_t slot = 0;
    const char *p = fmt ? fmt : "";
    while (*p && pos + 1 < outsz) {
        if (*p != '%') {
            shim_oslog_put(out, outsz, &pos, *p++);
            continue;
        }
        p++;
        if (*p == '%') {
            shim_oslog_put(out, outsz, &pos, '%');
            p++;
            continue;
        }
        if (*p == '{') {
            const char *q = strchr(p, '}');
            if (q) p = q + 1;
        }
        while (*p && strchr("-+ #0", *p)) p++;
        while (*p >= '0' && *p <= '9') p++;
        if (*p == '.') {
            p++;
            while (*p >= '0' && *p <= '9') p++;
        }
        int llen = 0;
        while (*p == 'l') {
            llen++;
            p++;
        }
        if (*p == 'z' || *p == 't' || *p == 'j' || *p == 'h') p++;
        char conv = *p;
        if (!conv) break;
        p++;
        uint64_t v = 0;
        int have = 1;
        if (conv != 'm') have = shim_oslog_slot(sp, &slot, &v);
        if (!have) {
            shim_oslog_put(out, outsz, &pos, '?');
            continue;
        }
        char tmp[96];
        if (conv == 'd' || conv == 'i') {
            long long sv = llen >= 1 ? (long long)v : (long long)(int32_t)v;
            snprintf(tmp, sizeof(tmp), "%lld", sv);
            shim_oslog_puts(out, outsz, &pos, tmp);
        } else if (conv == 'u' || conv == 'x' || conv == 'X' || conv == 'o') {
            unsigned long long uv = llen >= 1
                                        ? (unsigned long long)v
                                        : (unsigned long long)(uint32_t)v;
            if (conv == 'u') snprintf(tmp, sizeof(tmp), "%llu", uv);
            else if (conv == 'x') snprintf(tmp, sizeof(tmp), "%llx", uv);
            else if (conv == 'X') snprintf(tmp, sizeof(tmp), "%llX", uv);
            else snprintf(tmp, sizeof(tmp), "%llo", uv);
            shim_oslog_puts(out, outsz, &pos, tmp);
        } else if (conv == 'c') {
            shim_oslog_put(out, outsz, &pos, (char)(v & 0xff));
        } else if (conv == 's' || conv == '@') {
            shim_oslog_puts(out, outsz, &pos, (const char *)(uintptr_t)v);
        } else if (conv == 'p') {
            snprintf(tmp, sizeof(tmp), "0x%llx", (unsigned long long)v);
            shim_oslog_puts(out, outsz, &pos, tmp);
        } else if (conv == 'f' || conv == 'F' || conv == 'g' ||
                   conv == 'G' || conv == 'e' || conv == 'E') {
            double dv;
            memcpy(&dv, &v, sizeof(dv));
            if (conv == 'f') snprintf(tmp, sizeof(tmp), "%f", dv);
            else if (conv == 'F') snprintf(tmp, sizeof(tmp), "%F", dv);
            else if (conv == 'g') snprintf(tmp, sizeof(tmp), "%g", dv);
            else if (conv == 'G') snprintf(tmp, sizeof(tmp), "%G", dv);
            else if (conv == 'e') snprintf(tmp, sizeof(tmp), "%e", dv);
            else snprintf(tmp, sizeof(tmp), "%E", dv);
            shim_oslog_puts(out, outsz, &pos, tmp);
        } else if (conv == 'm') {
            shim_oslog_puts(out, outsz, &pos, strerror(errno));
        } else {
            shim_oslog_put(out, outsz, &pos, '?');
        }
    }
    if (outsz) out[pos] = '\0';
}

static void shim_oslog_emit_msg(void *log_u, uint64_t type,
                                const char *msg) {
    const char *env = getenv("MB_OSLOG");
    if (env && strcmp(env, "0") == 0) return;
    const struct mb_oslog_handle *h = (const struct mb_oslog_handle *)log_u;
    if (!h) h = &g_oslog_default_handle;
    const char *sub = h->subsystem ? h->subsystem : "";
    const char *cat = h->category ? h->category : "";
    const char *tn = shim_oslog_type_name(type);
    char typebuf[16];
    if (!tn) {
        snprintf(typebuf, sizeof(typebuf), "type%llu",
                 (unsigned long long)(type & 0xff));
        tn = typebuf;
    }
    fprintf(stderr, "mb-oslog: %s: %s: %s: %s\n", sub, cat, tn,
            msg ? msg : "");
    fflush(stderr);
}

static void shim_oslog_emit(void *log_u, uint64_t type, const char *fmt,
                            uint64_t sp) {
    char msg[1024];
    shim_oslog_format(msg, sizeof(msg), fmt, sp);
    shim_oslog_emit_msg(log_u, type, msg);
}

static uint64_t shim_os_log(uint64_t log_u, uint64_t fmt_u) {
    shim_oslog_emit((void *)(uintptr_t)log_u, 0,
                    (const char *)(uintptr_t)fmt_u, t_abi_sp);
    return 0;
}

static uint64_t shim_os_log_with_type(uint64_t log_u, uint64_t type,
                                      uint64_t fmt_u) {
    shim_oslog_emit((void *)(uintptr_t)log_u, type,
                    (const char *)(uintptr_t)fmt_u, t_abi_sp);
    return 0;
}

static uint64_t shim_os_log_impl(uint64_t dso, uint64_t log_u,
                                 uint64_t fmt_u, uint64_t buf,
                                 uint64_t size) {
    (void)dso;
    (void)buf;
    (void)size;
    shim_oslog_emit_msg((void *)(uintptr_t)log_u, 0,
                        (const char *)(uintptr_t)fmt_u);
    return 0;
}

static uint64_t shim_os_log_error_impl(uint64_t dso, uint64_t log_u,
                                       uint64_t fmt_u, uint64_t buf,
                                       uint64_t size) {
    (void)dso;
    (void)buf;
    (void)size;
    shim_oslog_emit_msg((void *)(uintptr_t)log_u, 16,
                        (const char *)(uintptr_t)fmt_u);
    return 0;
}

/* ---------------------------------------------------------------- platform versions */

static void shim_platform_version(uint64_t *major, uint64_t *minor,
                                  uint64_t *patch) {
    uint64_t M = 14, m = 0, pt = 0;
    const char *env = getenv("MB_MACOS_VERSION");
    if (!env || !*env) env = getenv("MB_PLATFORM_VERSION");
    if (env && *env) {
        unsigned long a = 0, b = 0, c = 0;
        if (sscanf(env, "%lu.%lu.%lu", &a, &b, &c) >= 1) {
            M = (uint64_t)a;
            m = (uint64_t)b;
            pt = (uint64_t)c;
        }
    }
    *major = M;
    *minor = m;
    *patch = pt;
}

static int shim_version_at_least(uint64_t major, uint64_t minor,
                                 uint64_t patch) {
    uint64_t cmaj = 0, cmin = 0, cpatch = 0;
    shim_platform_version(&cmaj, &cmin, &cpatch);
    if (major != cmaj) return major < cmaj;
    if (minor != cmin) return minor < cmin;
    return patch <= cpatch;
}

static uint64_t shim_is_platform_version_at_least(uint64_t platform,
                                                  uint64_t major,
                                                  uint64_t minor,
                                                  uint64_t patch) {
    (void)platform;
    return (uint64_t)shim_version_at_least(major, minor, patch);
}

static uint64_t shim_is_os_version_at_least(uint64_t major, uint64_t minor,
                                            uint64_t patch) {
    return (uint64_t)shim_version_at_least(major, minor, patch);
}

/* ---------------------------------------------------------------- guest data symbols */

/* 1 when [addr, addr + len) lies inside one of the libSystem data
 * symbols exposed to the guest from the host binary's .bss/.data (stack
 * guard, dso handle, argv/environ, stdio pointers, os_log_default).
 * The ARM64 engine's mem_ok() only knows guest image/stack mappings;
 * src/arm64.c asks this hook before rejecting a guest access. */
static int shim_guest_data_range(uint64_t addr, size_t len,
                                 const void *base, size_t size) {
    if (!addr || len == 0) return 0;
    uint64_t b = (uint64_t)(uintptr_t)base;
    if (addr < b) return 0;
    uint64_t off = addr - b;
    if (off > size || len > size - off) return 0;
    return 1;
}

int mb_shim_guest_data_ok(uint64_t addr, size_t len) {
    if (shim_guest_data_range(addr, len, &g_stack_chk_guard,
                              sizeof(g_stack_chk_guard))) return 1;
    if (shim_guest_data_range(addr, len, &g_dso_handle,
                              sizeof(g_dso_handle))) return 1;
    if (shim_guest_data_range(addr, len, &mb_nxargc, sizeof(mb_nxargc)))
        return 1;
    if (shim_guest_data_range(addr, len, &mb_nxargv, sizeof(mb_nxargv)))
        return 1;
    if (shim_guest_data_range(addr, len, &mb_progname, sizeof(mb_progname)))
        return 1;
    if (shim_guest_data_range(addr, len, &mb_oslog_default,
                              sizeof(mb_oslog_default))) return 1;
    if (shim_guest_data_range(addr, len, &mb_stdoutp, sizeof(mb_stdoutp)))
        return 1;
    if (shim_guest_data_range(addr, len, &mb_stderrp, sizeof(mb_stderrp)))
        return 1;
    if (shim_guest_data_range(addr, len, &mb_stdinp, sizeof(mb_stdinp)))
        return 1;
    if (shim_guest_data_range(addr, len, &environ, sizeof(environ)))
        return 1;
    return 0;
}

/* ---------------------------------------------------------------- table */

typedef struct { const char *name; void *fn; } shim_entry_t;

#define F(n, f) { n, (void *)(f) }

static const shim_entry_t g_shims[] = {
    /* process */
    F("_exit", shim_exit), F("__Exit", shim_exit), F("exit", shim_exit),
    F("__exit", shim__exit),
    F("_abort", shim_abort),
    F("_getenv", shim_getenv), F("_setenv", shim_setenv), F("_unsetenv", shim_unsetenv),
    F("___error", shim_error),
    F("__error", shim_error),

    /* POSIX I/O */
    F("_write", shim_write), F("_read", shim_read), F("_close", shim_close),
    F("_open", shim_open), F("_lseek", shim_lseek), F("_access", shim_access),
    F("_getpid", shim_getpid),
    F("_fstat", shim_fstat), F("_fstat64", shim_fstat), F("_fstat$INODE64", shim_fstat),
    F("_stat", shim_stat), F("_stat64", shim_stat), F("_stat$INODE64", shim_stat),
    F("_lstat", shim_lstat), F("_lstat64", shim_lstat), F("_lstat$INODE64", shim_lstat),
    F("_mmap", shim_mmap), F("_munmap", shim_munmap), F("_mprotect", shim_mprotect),

    /* memory */
    F("_malloc", shim_malloc), F("_calloc", shim_calloc),
    F("_realloc", shim_realloc), F("_free", shim_free),
    F("_posix_memalign", shim_posix_memalign),
    F("_memcpy", shim_memcpy), F("_memmove", shim_memmove), F("_memset", shim_memset),
    F("_memcmp", shim_memcmp), F("_memchr", shim_memchr),
    F("_bzero", shim_bzero), F("___bzero", shim_bzero),

    /* strings */
    F("_strlen", shim_strlen), F("_strcmp", shim_strcmp), F("_strncmp", shim_strncmp),
    F("_strcpy", shim_strcpy), F("_strncpy", shim_strncpy), F("_strcat", shim_strcat),
    F("_strncat", shim_strncat), F("_strchr", shim_strchr), F("_strrchr", shim_strrchr),
    F("_strstr", shim_strstr), F("_strdup", shim_strdup), F("_strndup", shim_strndup),
    F("_strcasecmp", shim_strcasecmp), F("_strncasecmp", shim_strncasecmp),

    /* stdio */
    F("_printf", shim_printf), F("_fprintf", shim_fprintf), F("_vfprintf", shim_vfprintf),
    F("_sprintf", shim_sprintf), F("_snprintf", shim_snprintf),
    F("_puts", shim_puts), F("_putchar", shim_putchar),
    F("_fputs", shim_fputs), F("_fputc", shim_fputc),
    F("_fwrite", shim_fwrite), F("_fread", shim_fread),
    F("_fopen", shim_fopen), F("_fclose", shim_fclose), F("_fflush", shim_fflush),
    F("_fgets", shim_fgets),

    /* stdlib */
    F("_atoi", shim_atoi), F("_atol", shim_atol), F("_atoll", shim_atoll),
    F("_strtol", shim_strtol), F("_strtoul", shim_strtoul),
    F("_strtoll", shim_strtoll), F("_strtoull", shim_strtoull), F("_strtod", shim_strtod),
    F("_qsort", shim_qsort),

    /* files */
    F("_isatty", shim_isatty), F("_dup", shim_dup), F("_dup2", shim_dup2),
    F("_pipe", shim_pipe), F("_unlink", shim_unlink), F("_rename", shim_rename),
    F("_mkdir", shim_mkdir), F("_rmdir", shim_rmdir), F("_chdir", shim_chdir),
    F("_getcwd", shim_getcwd),

    /* time */
    F("_gettimeofday", shim_gettimeofday), F("_time", shim_time),
    F("_clock_gettime", shim_clock_gettime), F("_nanosleep", shim_nanosleep),
    F("_usleep", shim_usleep), F("_sleep", shim_sleep),
    F("_mach_absolute_time", shim_mach_absolute_time),
    F("_mach_timebase_info", shim_mach_timebase_info),

    /* ids */
    F("_getuid", shim_getuid), F("_geteuid", shim_geteuid),
    F("_getgid", shim_getgid), F("_getegid", shim_getegid),

    /* random */
    F("_arc4random", shim_arc4random), F("_arc4random_uniform", shim_arc4random_uniform),
    F("_arc4random_buf", shim_arc4random_buf),
    /* Agent G: Itanium unwinding API, ObjC personality/exception entries
     * and the ObjC msgsend stub helper symbols.  mb_shim_lookup() is
     * consulted before mb_objc_lookup_symbol(), so these replace the
     * bootstrap's stubs for guest binds. */
    F("_Unwind_RaiseException", _Unwind_RaiseException),
    F("__Unwind_RaiseException", _Unwind_RaiseException),
    F("_Unwind_Resume", _Unwind_Resume),
    F("__Unwind_Resume", _Unwind_Resume),
    F("_Unwind_DeleteException", _Unwind_DeleteException),
    F("__Unwind_DeleteException", _Unwind_DeleteException),
    F("_Unwind_Resume_or_Rethrow", _Unwind_Resume_or_Rethrow),
    F("__Unwind_Resume_or_Rethrow", _Unwind_Resume_or_Rethrow),
    F("_Unwind_ForcedUnwind", _Unwind_ForcedUnwind),
    F("__Unwind_ForcedUnwind", _Unwind_ForcedUnwind),
    F("_Unwind_GetIP", _Unwind_GetIP),
    F("__Unwind_GetIP", _Unwind_GetIP),
    F("_Unwind_GetIPInfo", _Unwind_GetIPInfo),
    F("__Unwind_GetIPInfo", _Unwind_GetIPInfo),
    F("_Unwind_SetIP", _Unwind_SetIP),
    F("__Unwind_SetIP", _Unwind_SetIP),
    F("_Unwind_GetGR", _Unwind_GetGR),
    F("__Unwind_GetGR", _Unwind_GetGR),
    F("_Unwind_SetGR", _Unwind_SetGR),
    F("__Unwind_SetGR", _Unwind_SetGR),
    F("_Unwind_GetCFA", _Unwind_GetCFA),
    F("__Unwind_GetCFA", _Unwind_GetCFA),
    F("_Unwind_GetLanguageSpecificData", _Unwind_GetLanguageSpecificData),
    F("__Unwind_GetLanguageSpecificData", _Unwind_GetLanguageSpecificData),
    F("_Unwind_GetRegionStart", _Unwind_GetRegionStart),
    F("__Unwind_GetRegionStart", _Unwind_GetRegionStart),
    F("_Unwind_GetDataRelBase", _Unwind_GetDataRelBase),
    F("__Unwind_GetDataRelBase", _Unwind_GetDataRelBase),
    F("_Unwind_GetTextRelBase", _Unwind_GetTextRelBase),
    F("__Unwind_GetTextRelBase", _Unwind_GetTextRelBase),
    F("_Unwind_FindEnclosingFunction", _Unwind_FindEnclosingFunction),
    F("__Unwind_FindEnclosingFunction", _Unwind_FindEnclosingFunction),
    F("_Unwind_Backtrace", _Unwind_Backtrace),
    F("__Unwind_Backtrace", _Unwind_Backtrace),
    F("___objc_personality_v0", __objc_personality_v0),
    F("__objc_personality_v0", __objc_personality_v0),
    F("___gxx_personality_v0", __objc_personality_v0),
    F("__gxx_personality_v0", __objc_personality_v0),
    F("_objc_exception_throw", objc_exception_throw),
    F("_objc_exception_rethrow", objc_exception_rethrow),
    F("_objc_begin_catch", objc_begin_catch),
    F("_objc_end_catch", objc_end_catch),
    F("_objc_exception_extract", objc_exception_extract),
    F("_objc_exception_match", objc_exception_match),
    F("_objc_exception_try_enter", objc_exception_try_enter),
    F("_objc_exception_try_exit", objc_exception_try_exit),
    F("_objc_ehtype_vtable", mb_objc_ehtype_vtable),

    /* stack protector */
    F("___stack_chk_fail", shim_stack_chk_fail),

    /* Agent A: Darwin threading, TLV and local Mach IPC ABI bridges. */
    F("_pthread_create", mb_darwin_pthread_create),
    F("_pthread_join", mb_darwin_pthread_join),
    F("_pthread_exit", mb_darwin_pthread_exit),
    F("_pthread_detach", mb_darwin_pthread_detach),
    F("_pthread_self", mb_darwin_pthread_self),
    F("_pthread_equal", mb_darwin_pthread_equal),
    F("_pthread_mutex_init", mb_darwin_pthread_mutex_init),
    F("_pthread_mutex_destroy", mb_darwin_pthread_mutex_destroy),
    F("_pthread_mutex_lock", mb_darwin_pthread_mutex_lock),
    F("_pthread_mutex_trylock", mb_darwin_pthread_mutex_trylock),
    F("_pthread_mutex_unlock", mb_darwin_pthread_mutex_unlock),
    F("_pthread_cond_init", mb_darwin_pthread_cond_init),
    F("_pthread_cond_destroy", mb_darwin_pthread_cond_destroy),
    F("_pthread_cond_wait", mb_darwin_pthread_cond_wait),
    F("_pthread_cond_timedwait", mb_darwin_pthread_cond_timedwait),
    F("_pthread_cond_signal", mb_darwin_pthread_cond_signal),
    F("_pthread_cond_broadcast", mb_darwin_pthread_cond_broadcast),
    F("_pthread_rwlock_init", mb_darwin_pthread_rwlock_init),
    F("_pthread_rwlock_destroy", mb_darwin_pthread_rwlock_destroy),
    F("_pthread_rwlock_rdlock", mb_darwin_pthread_rwlock_rdlock),
    F("_pthread_rwlock_tryrdlock", mb_darwin_pthread_rwlock_tryrdlock),
    F("_pthread_rwlock_wrlock", mb_darwin_pthread_rwlock_wrlock),
    F("_pthread_rwlock_trywrlock", mb_darwin_pthread_rwlock_trywrlock),
    F("_pthread_rwlock_unlock", mb_darwin_pthread_rwlock_unlock),
    F("_pthread_once", mb_darwin_pthread_once),
    F("_pthread_key_create", mb_darwin_pthread_key_create),
    F("_pthread_key_delete", mb_darwin_pthread_key_delete),
    F("_pthread_getspecific", mb_darwin_pthread_getspecific),
    F("_pthread_setspecific", mb_darwin_pthread_setspecific),
    F("__tlv_bootstrap", mb_darwin_tlv_bootstrap),
    F("_mach_msg", mb_darwin_mach_msg),
    F("_mach_port_allocate", mb_darwin_mach_port_allocate),
    F("_mach_port_deallocate", mb_darwin_mach_port_deallocate),
    F("_mach_port_mod_refs", mb_darwin_mach_port_mod_refs),
    F("dyld_stub_binder", mb_darwin_dyld_stub_binder),

    /* Agent A Wave 3: libSystem additions (INT ABI; the by-value CG/CT,
     * libm, os_log and version probes are dispatched through the
     * full-register table above). */
    F("_clock_gettime_nsec_np", shim_clock_gettime_nsec_np),
    F("_getpagesize", shim_getpagesize),
    F("_uname", shim_uname),
    F("_strlcpy", shim_strlcpy),
    F("_strlcat", shim_strlcat),
    F("_strnlen", shim_strnlen),
    F("_strspn", shim_strspn),
    F("_strcspn", shim_strcspn),
    F("_strpbrk", shim_strpbrk),
    F("_memmem", shim_memmem),
    F("_bcmp", shim_bcmp),
    F("_dlopen", shim_dlopen),
    F("_dlsym", shim_dlsym),
    F("_dlclose", shim_dlclose),
    F("_os_log_create", shim_os_log_create),
    F("_os_log", shim_os_log),
    F("_os_log_with_type", shim_os_log_with_type),
    F("_os_log_impl", shim_os_log_impl),
    F("_os_log_error_impl", shim_os_log_error_impl),
    F("___isPlatformVersionAtLeast", shim_is_platform_version_at_least),
    F("___isOSVersionAtLeast", shim_is_os_version_at_least),
};

typedef struct { const char *name; void *addr; } data_sym_t;

int mb_shim_call(void *fn, const uint64_t args[6], uint64_t *ret) {
    if (mb_cf_shim_call(fn, args, ret)) return 1;
    if (mb_appkit_shim_call(fn, args, ret)) return 1;
    if (mb_xpc_shim_call(fn, args, ret)) return 1;
    if (mb_cg_shim_call(fn, args, ret)) return 1;
    if (mb_ct_shim_call(fn, args, ret)) return 1;
    if (t_abi_pending) {
        /* Agent A Wave 3: the ARM64 engine published x0..x7 and d0..d7
         * for this call; route through the full-register ABI table
         * before the legacy x0..x5 shims. */
        mb_shim_abi_v_t abi;
        memset(&abi, 0, sizeof(abi));
        for (size_t i = 0; i < 8; i++) {
            abi.x[i] = t_abi.x[i];
            abi.d[i] = t_abi.d[i];
        }
        if (mb_shim_call_fp(fn, &abi)) {
            t_abi.x[0] = abi.x[0];
            t_abi.x[1] = abi.x[1];
            for (size_t i = 0; i < 4; i++) {
                t_abi.v[i][0] = abi.v[i][0];
                t_abi.v[i][1] = abi.v[i][1];
            }
            t_abi_last_fp =
                mb_shim_abi_for_fn(fn) == MB_SHIM_ABI_FP ? 1 : 0;
            *ret = abi.x[0];
            return 1;
        }
    }
    for (size_t i = 0; i < sizeof(g_shims) / sizeof(g_shims[0]); i++) {
        if (g_shims[i].fn == fn) {
            typedef uint64_t (*generic_fn)(uint64_t, uint64_t, uint64_t,
                                           uint64_t, uint64_t, uint64_t);
            generic_fn f;
            memcpy(&f, &g_shims[i].fn, sizeof(f));
            *ret = f(args[0], args[1], args[2], args[3], args[4], args[5]);
            return 1;
        }
    }
    extern int mb_objc_shim_call(void *fn, const uint64_t args[6],
                                 uint64_t *ret);
    if (mb_objc_shim_call(fn, args, ret)) return 1;
    if (mb_dispatch_shim_call(fn, args, ret)) return 1;
    return 0;
}

void *mb_shim_lookup(const char *name) {
    for (size_t i = 0; i < sizeof(g_shims) / sizeof(g_shims[0]); i++)
        if (strcmp(g_shims[i].name, name) == 0) return g_shims[i].fn;
    void *fp = shim_abi_lookup_fp(name);
    if (fp) return fp;
    void *d = mb_cf_shim_lookup(name);
    if (!d) d = mb_appkit_shim_lookup(name);
    if (!d) d = mb_cg_shim_lookup(name);
    if (!d) d = mb_ct_shim_lookup(name);
    if (d) return d;
    void *dd = mb_dispatch_shim_lookup(name);
    if (dd) return dd;
    void *xpc = mb_xpc_shim_lookup(name);
    if (xpc) return xpc;
    if (strcmp(name, "___stdoutp") == 0) return &mb_stdoutp;
    if (strcmp(name, "___stderrp") == 0) return &mb_stderrp;
    if (strcmp(name, "___stdinp") == 0) return &mb_stdinp;
    if (strcmp(name, "___progname") == 0) return &mb_progname;
    if (strcmp(name, "_NXArgc") == 0) return &mb_nxargc;
    if (strcmp(name, "_NXArgv") == 0) return &mb_nxargv;
    if (strcmp(name, "_os_log_default") == 0) return &mb_oslog_default;
    if (strcmp(name, "___stack_chk_guard") == 0) return &g_stack_chk_guard;
    if (strcmp(name, "___dso_handle") == 0) return &g_dso_handle;
    if (strcmp(name, "_environ") == 0) return &environ;
    void *hio = mb_foundation_io_lookup_symbol(name);
    if (hio) return hio;
    return NULL;
}
