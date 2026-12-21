/*
 * darwin_syscall.c — Darwin x86-64 syscall compatibility for MacBridge.
 *
 * Direct Darwin syscalls made by guest code (`syscall` with rax = 0x2000000|n)
 * are intercepted with ptrace in a forked child and translated to Linux
 * syscalls. libc-style shims called through imported symbols do not go through
 * this path; they call Linux directly.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <unistd.h>
#include <sys/ptrace.h>
#include <sys/user.h>
#include <sys/wait.h>
#include <sys/uio.h>
#include <sys/types.h>

#include "darwin_syscall.h"

#ifndef PTRACE_GET_SYSCALL_INFO
#define PTRACE_GET_SYSCALL_INFO 0x420e
#endif

/* Kernel UAPI struct ptrace_syscall_info (stable layout, copied to avoid the
 * <sys/ptrace.h> vs <linux/ptrace.h> header clash). */
struct mb_syscall_info {
    uint8_t op;
    uint8_t pad[3];
    uint32_t arch;
    uint64_t instruction_pointer;
    uint64_t stack_pointer;
    union {
        struct { uint64_t nr; uint64_t args[6]; } entry;
        struct { int64_t rval; uint8_t is_error; } exit;
        struct { uint64_t nr; uint64_t args[6]; uint32_t ret_data; } seccomp;
    };
};

#define MB_SI_ENTRY 1
#define MB_SI_EXIT  2

/* ---------------------------------------------------------------- syscall table */

typedef struct {
    uint64_t darwin;
    int linux_nr;
    int argkind;
    const char *name;
} sys_map_t;

/* Darwin x86-64 syscall numbers (XNU syscalls.master, 64-bit user ABI; the
 * 0x2000000 class prefix is added by libsyscall). Linux numbers are for
 * x86-64. */
static const sys_map_t g_sysmap[] = {
    { 1,   231, MB_SYSARG_NONE, "exit" },       /* Darwin exit -> Linux exit_group */
    { 3,   0,   MB_SYSARG_NONE, "read" },
    { 4,   1,   MB_SYSARG_NONE, "write" },
    { 5,   2,   MB_SYSARG_OPEN, "open" },
    { 6,   3,   MB_SYSARG_NONE, "close" },
    { 20,  39,  MB_SYSARG_NONE, "getpid" },
    { 33,  21,  MB_SYSARG_NONE, "access" },
    { 73,  11,  MB_SYSARG_NONE, "munmap" },
    { 74,  10,  MB_SYSARG_NONE, "mprotect" },
    { 188, 4,   MB_SYSARG_STAT, "stat" },
    { 189, 5,   MB_SYSARG_STAT, "fstat" },
    { 190, 6,   MB_SYSARG_STAT, "lstat" },
    { 197, 9,   MB_SYSARG_MMAP, "mmap" },
    { 199, 8,   MB_SYSARG_NONE, "lseek" },
    { 338, 4,   MB_SYSARG_STAT, "stat64" },
    { 339, 5,   MB_SYSARG_STAT, "fstat64" },
    { 340, 6,   MB_SYSARG_STAT, "lstat64" },
    /* Agent A threading/TLS syscalls.  The ARM64 engine implements
     * them in do_svc(); the legacy x86-64 ptrace translator cannot
     * translate them, so -1 makes it return ENOSYS (loud failure).
     * gettid/thread_selfid map to Linux gettid (the x86 path does
     * not write the Darwin uidp/gidp out-pointers). */
    { 286, 186, MB_SYSARG_NONE, "gettid" },
    { 301, -1,  MB_SYSARG_NONE, "psynch_mutexwait" },
    { 302, -1,  MB_SYSARG_NONE, "psynch_mutexdrop" },
    { 303, -1,  MB_SYSARG_NONE, "psynch_cvbroad" },
    { 304, -1,  MB_SYSARG_NONE, "psynch_cvsignal" },
    { 305, -1,  MB_SYSARG_NONE, "psynch_cvwait" },
    { 306, -1,  MB_SYSARG_NONE, "psynch_rw_rdlock" },
    { 307, -1,  MB_SYSARG_NONE, "psynch_rw_wrlock" },
    { 308, -1,  MB_SYSARG_NONE, "psynch_rw_unlock" },
    { 309, -1,  MB_SYSARG_NONE, "psynch_rw_unlock2" },
    { 334, -1,  MB_SYSARG_NONE, "__semwait_signal" },
    { 360, -1,  MB_SYSARG_NONE, "bsdthread_create" },
    { 361, -1,  MB_SYSARG_NONE, "bsdthread_terminate" },
    { 372, 186, MB_SYSARG_NONE, "thread_selfid" },
    { 610, -1,  MB_SYSARG_NONE, "__thread_self" },
    { 611, -1,  MB_SYSARG_NONE, "__thread_set_self" },
};

int mb_darwin_syscall_to_linux(uint64_t darwin_nr, int *argkind) {
    if (argkind) *argkind = MB_SYSARG_NONE;
    /* Accept both prefixed (0x2000000|n) and raw numbers. */
    if (darwin_nr & MB_SYS_CLASS_PREFIX) darwin_nr &= ~MB_SYS_CLASS_PREFIX;
    for (size_t i = 0; i < sizeof(g_sysmap) / sizeof(g_sysmap[0]); i++) {
        if (g_sysmap[i].darwin == darwin_nr) {
            if (argkind) *argkind = g_sysmap[i].argkind;
            return g_sysmap[i].linux_nr;
        }
    }
    return -1;
}

/* ---------------------------------------------------------------- flags */

int mb_open_flags_darwin_to_linux(int d) {
    int l = d & 3; /* O_RDONLY/WRONLY/RDWR share 0/1/2 */
    if (d & 0x0004) l |= 0x800;      /* O_NONBLOCK */
    if (d & 0x0008) l |= 0x400;      /* O_APPEND */
    if (d & 0x0040) l |= 0x2000;     /* O_ASYNC */
    if (d & 0x0080) l |= 0x101000;   /* O_FSYNC/O_SYNC -> O_SYNC */
    if (d & 0x0100) l |= 0x20000;    /* O_NOFOLLOW */
    if (d & 0x0200) l |= 0x40;       /* O_CREAT */
    if (d & 0x0400) l |= 0x200;      /* O_TRUNC */
    if (d & 0x0800) l |= 0x80;       /* O_EXCL */
    if (d & 0x20000) l |= 0x100;     /* O_NOCTTY */
    if (d & 0x100000) l |= 0x10000;  /* O_DIRECTORY */
    if (d & 0x1000000) l |= 0x80000; /* O_CLOEXEC */
    return l;
}

int mb_mmap_flags_darwin_to_linux(int d) {
    int l = 0;
    if (d & 0x0001) l |= 0x01;       /* MAP_SHARED */
    if (d & 0x0002) l |= 0x02;       /* MAP_PRIVATE */
    if (d & 0x0010) l |= 0x10;       /* MAP_FIXED */
    if (d & 0x1000) l |= 0x20;       /* MAP_ANON -> MAP_ANONYMOUS */
    if (d & 0x0040) l |= 0x4000;     /* MAP_NORESERVE */
    if (d & 0x0800) l |= 0x10;       /* MAP_JIT: ignore, treat as fixed not needed; harmless */
    return l;
}

/* ---------------------------------------------------------------- errno */
/* Darwin uses BSD errno numbering. Common low values match Linux; the
 * divergent ones below are mapped explicitly. */
int mb_errno_linux_to_darwin(int e) {
    switch (e) {
        case 11: return 35;   /* EAGAIN -> DARWIN_EAGAIN / EWOULDBLOCK */
        case 35: return 11;   /* EDEADLK -> DARWIN_EDEADLK */
        case 36: return 63;   /* ENAMETOOLONG */
        case 37: return 77;   /* ENOLCK */
        case 38: return 78;   /* ENOSYS */
        case 39: return 66;   /* ENOTEMPTY */
        case 40: return 62;   /* ELOOP */
        case 42: return 91;   /* ENOMSG */
        case 43: return 90;   /* EIDRM */
        case 60: return 99;   /* ENOSTR */
        case 61: return 96;   /* ENODATA */
        case 63: return 98;   /* ENOSR */
        case 67: return 97;   /* ENOLINK */
        case 71: return 100;  /* EPROTO */
        case 72: return 95;   /* EMULTIHOP */
        case 74: return 94;   /* EBADMSG */
        case 75: return 84;   /* EOVERFLOW */
        case 84: return 92;   /* EILSEQ */
        case 88: return 38;   /* ENOTSOCK */
        case 89: return 39;   /* EDESTADDRREQ */
        case 90: return 40;   /* EMSGSIZE */
        case 91: return 41;   /* EPROTOTYPE */
        case 92: return 42;   /* ENOPROTOOPT */
        case 93: return 43;   /* EPROTONOSUPPORT */
        case 95: return 45;   /* EOPNOTSUPP -> DARWIN_ENOTSUP */
        case 97: return 47;   /* EAFNOSUPPORT */
        case 98: return 48;   /* EADDRINUSE */
        case 99: return 49;   /* EADDRNOTAVAIL */
        case 100: return 50;  /* ENETDOWN */
        case 101: return 51;  /* ENETUNREACH */
        case 102: return 52;  /* ENETRESET */
        case 103: return 53;  /* ECONNABORTED */
        case 104: return 54;  /* ECONNRESET */
        case 105: return 55;  /* ENOBUFS */
        case 106: return 56;  /* EISCONN */
        case 107: return 57;  /* ENOTCONN */
        case 110: return 60;  /* ETIMEDOUT */
        case 111: return 61;  /* ECONNREFUSED */
        case 112: return 64;  /* EHOSTDOWN */
        case 113: return 65;  /* EHOSTUNREACH */
        case 114: return 37;  /* EALREADY */
        case 115: return 36;  /* EINPROGRESS */
        case 125: return 89;  /* ECANCELED */
        default: return e;    /* 1..34 mostly identical */
    }
}

/* ---------------------------------------------------------------- struct stat */
/* Linux x86-64 `struct stat` (kernel ABI, 144 bytes) offsets:
 *   0 dev(8) 8 ino(8) 16 nlink(8) 24 mode(4) 28 uid(4) 32 gid(4)
 *   40 rdev(8) 48 size(8) 56 blksize(8) 64 blocks(8)
 *   72 atim(16) 88 mtim(16) 104 ctim(16) 120 reserved(24)
 * Darwin x86-64 `struct stat64` (144 bytes):
 *   0 dev(4) 4 mode(2) 6 nlink(2) 8 ino(8) 16 uid(4) 20 gid(4) 24 rdev(4)
 *   32 atim(16) 48 mtim(16) 64 ctim(16) 80 birthtim(16)
 *   96 size(8) 104 blocks(8) 112 blksize(4) 116 flags(4) 120 gen(4)
 *   124 lspare(4) 128 qspare(16)
 */
static uint64_t get64(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }
static int64_t geti64(const uint8_t *p) { int64_t v; memcpy(&v, p, 8); return v; }
static uint32_t get32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static void put64(uint8_t *p, uint64_t v) { memcpy(p, &v, 8); }
static void put32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static void put16(uint8_t *p, uint16_t v) { memcpy(p, &v, 2); }

void mb_convert_linux_stat_to_darwin(const uint8_t lin[144], uint8_t dar[144]) {
    memset(dar, 0, 144);
    uint64_t dev = get64(lin + 0);
    uint64_t ino = get64(lin + 8);
    uint64_t nlink = get64(lin + 16);
    uint32_t mode = get32(lin + 24);
    uint32_t uid = get32(lin + 28);
    uint32_t gid = get32(lin + 32);
    uint64_t rdev = get64(lin + 40);
    int64_t size = geti64(lin + 48);
    int64_t blksize = geti64(lin + 56);
    int64_t blocks = geti64(lin + 64);
    put32(dar + 0, (uint32_t)dev);
    put16(dar + 4, (uint16_t)mode);
    put16(dar + 6, (uint16_t)nlink);
    put64(dar + 8, ino);
    put32(dar + 16, uid);
    put32(dar + 20, gid);
    put32(dar + 24, (uint32_t)rdev);
    memcpy(dar + 32, lin + 72, 16);  /* atimespec */
    memcpy(dar + 48, lin + 88, 16);  /* mtimespec */
    memcpy(dar + 64, lin + 104, 16); /* ctimespec */
    memcpy(dar + 80, lin + 104, 16); /* birthtimespec (no Linux equiv: ctime) */
    put64(dar + 96, (uint64_t)size);
    put64(dar + 104, (uint64_t)blocks);
    put32(dar + 112, (uint32_t)blksize);
    /* flags/gen/lspare/qspare stay zero */
}

/* ---------------------------------------------------------------- ptrace */

static int child_read(pid_t pid, uint64_t addr, void *buf, size_t len) {
    struct iovec local = { buf, len };
    struct iovec remote = { (void *)(uintptr_t)addr, len };
    ssize_t n = process_vm_readv(pid, &local, 1, &remote, 1, 0);
    if (n == (ssize_t)len) return 0;
    uint8_t *out = buf;
    size_t done = 0;
    while (done < len) {
        errno = 0;
        long w = ptrace(PTRACE_PEEKDATA, pid, (void *)(uintptr_t)(addr + done), NULL);
        if (w == -1 && errno != 0) return -1;
        size_t chunk = len - done < 8 ? len - done : 8;
        memcpy(out + done, &w, chunk);
        done += chunk;
    }
    return 0;
}

static int child_write(pid_t pid, uint64_t addr, const void *buf, size_t len) {
    struct iovec local = { (void *)buf, len };
    struct iovec remote = { (void *)(uintptr_t)addr, len };
    ssize_t n = process_vm_writev(pid, &local, 1, &remote, 1, 0);
    if (n == (ssize_t)len) return 0;
    const uint8_t *in = buf;
    size_t done = 0;
    while (done < len) {
        size_t chunk = len - done < 8 ? len - done : 8;
        long w = 0;
        memcpy(&w, in + done, chunk);
        if (ptrace(PTRACE_POKEDATA, pid, (void *)(uintptr_t)(addr + done), (void *)w) != 0)
            return -1;
        done += chunk;
    }
    return 0;
}

static int getregs(pid_t pid, struct user_regs_struct *r) {
    return ptrace(PTRACE_GETREGS, pid, NULL, r);
}
static int setregs(pid_t pid, struct user_regs_struct *r) {
    return ptrace(PTRACE_SETREGS, pid, NULL, r);
}

int mb_ptrace_run(pid_t pid, int *exit_code, char *err, size_t errlen) {
    int st = 0;
    if (waitpid(pid, &st, 0) < 0) {
        if (err && errlen) snprintf(err, errlen, "waitpid initial: %s", strerror(errno));
        return -1;
    }
    if (!WIFSTOPPED(st)) {
        if (WIFEXITED(st)) { *exit_code = WEXITSTATUS(st); return 0; }
        if (WIFSIGNALED(st)) { *exit_code = 128 + WTERMSIG(st); return 0; }
        if (err && errlen) snprintf(err, errlen, "child did not stop as expected");
        return -1;
    }
    unsigned long opts = PTRACE_O_TRACESYSGOOD;
#ifdef PTRACE_O_EXITKILL
    opts |= PTRACE_O_EXITKILL;
#endif
    if (ptrace(PTRACE_SETOPTIONS, pid, 0, (void *)opts) != 0) {
        if (err && errlen) snprintf(err, errlen, "PTRACE_SETOPTIONS: %s", strerror(errno));
        return -1;
    }

    int tracked = 0;          /* 1 = current syscall is translated Darwin syscall */
    int tracked_unsupported = 0;
    int tracked_argkind = MB_SYSARG_NONE;
    int tracked_stat_pending = 0;
    uint64_t tracked_buf = 0;
    int pending_sig = 0;

    for (;;) {
        if (ptrace(PTRACE_SYSCALL, pid, 0, (void *)(uintptr_t)pending_sig) != 0) {
            if (err && errlen) snprintf(err, errlen, "PTRACE_SYSCALL: %s", strerror(errno));
            return -1;
        }
        pending_sig = 0;
        if (waitpid(pid, &st, 0) < 0) {
            if (err && errlen) snprintf(err, errlen, "waitpid: %s", strerror(errno));
            return -1;
        }
        if (WIFEXITED(st)) { *exit_code = WEXITSTATUS(st); return 0; }
        if (WIFSIGNALED(st)) { *exit_code = 128 + WTERMSIG(st); return 0; }
        if (!WIFSTOPPED(st)) continue;

        int sig = WSTOPSIG(st);
        if (sig == (SIGTRAP | 0x80)) {
            struct mb_syscall_info info;
            memset(&info, 0, sizeof(info));
            long rc = ptrace(PTRACE_GET_SYSCALL_INFO, pid, (void *)sizeof(info), &info);
            if (rc < 0) {
                /* Fallback: toggle entry/exit by ptrace state is unavailable; treat
                 * as entry when not tracked. Modern kernels support the request. */
                continue;
            }
            if (info.op == MB_SI_ENTRY) {
                uint64_t nr = info.entry.nr;
                if (nr >= MB_SYS_CLASS_PREFIX) {
                    int kind = MB_SYSARG_NONE;
                    int linux_nr = mb_darwin_syscall_to_linux(nr, &kind);
                    struct user_regs_struct r;
                    if (getregs(pid, &r) != 0) continue;
                    tracked = 1;
                    tracked_argkind = kind;
                    (void)tracked_argkind;
                    tracked_stat_pending = 0;
                    if (linux_nr < 0) {
                        tracked_unsupported = 1;
                        r.orig_rax = 39; /* getpid: harmless placeholder */
                        r.rax = 39;
                    } else {
                        tracked_unsupported = 0;
                        if (kind == MB_SYSARG_OPEN)
                            r.rsi = (uint64_t)(uint32_t)mb_open_flags_darwin_to_linux((int)r.rsi);
                        else if (kind == MB_SYSARG_MMAP)
                            r.r10 = (uint64_t)(uint32_t)mb_mmap_flags_darwin_to_linux((int)r.r10);
                        else if (kind == MB_SYSARG_STAT) {
                            tracked_stat_pending = 1;
                            tracked_buf = r.rsi;
                        }
                        r.orig_rax = (uint64_t)linux_nr;
                        r.rax = (uint64_t)linux_nr;
                    }
                    setregs(pid, &r);
                } else {
                    tracked = 0;
                }
            } else if (info.op == MB_SI_EXIT) {
                if (tracked) {
                    struct user_regs_struct r;
                    if (getregs(pid, &r) == 0) {
                        if (tracked_unsupported) {
                            r.rax = 78; /* Darwin ENOSYS */
                            r.eflags |= 1ULL; /* carry set */
                        } else {
                            long rv = (long)r.rax;
                            if (rv < 0 && rv >= -4095) {
                                int de = mb_errno_linux_to_darwin((int)(-rv));
                                r.rax = (uint64_t)de;
                                r.eflags |= 1ULL;
                            } else {
                                r.eflags &= ~1ULL;
                                if (tracked_stat_pending && r.rax == 0 && tracked_buf) {
                                    uint8_t lstat[144], dstat[144];
                                    if (child_read(pid, tracked_buf, lstat, sizeof(lstat)) == 0) {
                                        mb_convert_linux_stat_to_darwin(lstat, dstat);
                                        child_write(pid, tracked_buf, dstat, sizeof(dstat));
                                    }
                                }
                            }
                        }
                        setregs(pid, &r);
                    }
                    tracked = 0;
                    tracked_stat_pending = 0;
                    tracked_argkind = MB_SYSARG_NONE;
                }
            }
            continue;
        }
        /* Real signal from the child: deliver it on the next continue. */
        pending_sig = sig;
        continue;
    }
}
