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

void mb_shims_set_args(int argc, char **argv) {
    mb_nxargc = argc;
    mb_nxargv = argv;
    if (argc > 0) mb_progname = argv[0];
}

__attribute__((constructor))
static void shims_ctor(void) {
    mb_stdoutp = stdout;
    mb_stderrp = stderr;
    mb_stdinp = stdin;
}

void mb_shims_init(void) {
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

static void shim_stack_chk_fail(void) { abort(); }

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
};

typedef struct { const char *name; void *addr; } data_sym_t;

int mb_shim_call(void *fn, const uint64_t args[6], uint64_t *ret) {
    if (mb_xpc_shim_call(fn, args, ret)) return 1;
    if (mb_cf_shim_call(fn, args, ret)) return 1;
    if (mb_appkit_shim_call(fn, args, ret)) return 1;
    if (mb_cg_shim_call(fn, args, ret)) return 1;
    if (mb_ct_shim_call(fn, args, ret)) return 1;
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
    if (strcmp(name, "_environ") == 0) return &environ;
    void *hio = mb_foundation_io_lookup_symbol(name);
    if (hio) return hio;
    return NULL;
}
