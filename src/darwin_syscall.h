/*
 * darwin_syscall.h — Darwin (macOS x86-64) syscall compatibility tables and
 * the ptrace-based translator for direct syscall instructions.
 */
#ifndef MB_DARWIN_SYSCALL_H
#define MB_DARWIN_SYSCALL_H

#include <stdint.h>
#include <stddef.h>
#include <sys/types.h>

#define MB_SYS_CLASS_PREFIX 0x02000000ULL

/* Argument translation hints for the tracer. */
#define MB_SYSARG_NONE  0
#define MB_SYSARG_OPEN  1   /* translate Darwin open(2) flags (arg 1) */
#define MB_SYSARG_MMAP  2   /* translate Darwin mmap(2) flags (arg 3) */
#define MB_SYSARG_STAT  4   /* convert Linux struct stat -> Darwin stat64 on exit (arg 1) */

/* Darwin x86-64 syscall number -> Linux x86-64 syscall number.
 * Returns -1 when unknown. `argkind` receives MB_SYSARG_* for argument fixups. */
int mb_darwin_syscall_to_linux(uint64_t darwin_nr, int *argkind);

int mb_open_flags_darwin_to_linux(int dflags);
int mb_mmap_flags_darwin_to_linux(int dflags);
int mb_errno_linux_to_darwin(int lerrno);

/* Convert a Linux x86-64 `struct stat` (144 bytes) to Darwin `struct stat64`
 * (144 bytes), and the reverse for fields we synthesize. */
void mb_convert_linux_stat_to_darwin(const uint8_t linux_stat[144], uint8_t darwin_stat[144]);

/* Trace a forked child that has already stopped itself with raise(SIGSTOP)
 * (or is about to). Translates Darwin direct syscalls, passes Linux syscalls
 * through, and returns the child's exit code in *exit_code (128+signal when
 * killed by a signal). Returns 0 on success, -1 on tracer error. */
int mb_ptrace_run(pid_t pid, int *exit_code, char *err, size_t errlen);

#endif
