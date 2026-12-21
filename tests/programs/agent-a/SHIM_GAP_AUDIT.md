# Agent A Wave 3 — T1 libSystem shim gap audit

Branch `feat/agent-a-shim-abi` (off `054dec2`).  This is the T1 audit behind
DA3.4: which libSystem imports a real Apple-linked arm64 ObjC app needs,
which ones `mb_shim_lookup()` / `mb_shim_call()` already resolve on main
`054dec2`, and which are added by this wave.

There is no Apple-linked binary or SDK in the repository, so the "needed"
column is a **curated** list of the usual libSystem imports of Apple
Objective-C/Cocoa command-line and GUI apps (from the linked symbol set of
an Apple arm64 app: libSystem stub bindings, libobjc, CoreFoundation
bridges, libm and os_log).  It is explicitly not a measurement of a
specific Apple binary; real-app coverage stays a documented gap.

Legend: **yes** = resolved on `054dec2` (`g_shims`, a framework shim table,
data symbol or the ObjC/CF/AppKit/dispatch/XPC tables), **gap** = not
resolved on `054dec2`, **added** = resolved by this wave (A's adapter
table or `g_shims`), **deferred** = still a gap after this wave.

## Process, memory and strings

| symbol | currently shimmed | needed for Apple-linked ObjC app |
|---|---|---|
| `_exit`, `_exit`, `_abort`, `_getenv`, `_setenv`, `_unsetenv`, `___error` | yes | yes |
| `_malloc`, `_calloc`, `_realloc`, `_free`, `_posix_memalign` | yes | yes |
| `_memcpy`, `_memmove`, `_memset`, `_memcmp`, `_memchr`, `_bzero` | yes | yes |
| `_strlen`, `_strcmp`, `_strncmp`, `_strcpy`, `_strncpy`, `_strcat`, `_strncat`, `_strchr`, `_strrchr`, `_strstr`, `_strdup`, `_strndup`, `_strcasecmp`, `_strncasecmp` | yes | yes |
| `_strlcpy`, `_strlcat` | gap | yes — added (INT shims) |
| `_strnlen`, `_strspn`, `_strcspn`, `_strpbrk` | gap | yes — added (INT shims) |
| `_memmem`, `_bcmp` | gap | common — added (INT shims) |
| `_qsort`, `_atoi`, `_atol`, `_atoll`, `_strtol`, `_strtoul`, `_strtoll`, `_strtoull`, `_strtod` | yes | yes |
| `___stack_chk_fail`, `___stack_chk_guard` | yes | yes |

## POSIX I/O, files and time

| symbol | currently shimmed | needed for Apple-linked ObjC app |
|---|---|---|
| `_write`, `_read`, `_close`, `_open`, `_lseek`, `_access`, `_getpid` | yes | yes |
| `_fstat`, `_stat`, `_lstat` (+ `64`/`$INODE64` spellings) | yes | yes |
| `_mmap`, `_munmap`, `_mprotect` | yes | yes |
| `_isatty`, `_dup`, `_dup2`, `_pipe`, `_unlink`, `_rename`, `_mkdir`, `_rmdir`, `_chdir`, `_getcwd` | yes | yes |
| `_gettimeofday`, `_time`, `_clock_gettime`, `_nanosleep`, `_usleep`, `_sleep` | yes | yes |
| `_mach_absolute_time`, `_mach_timebase_info` | yes | yes |
| `_clock_gettime_nsec_np` | gap | common (monotonic ns) — added |
| `_getpagesize` | gap | yes — added (host page size, see known gaps) |
| `_uname` | gap | yes — added (Darwin `utsname` 5×256 layout) |
| `_sysctl`, `_sysctlbyname` | gap | common hardware/SDK probes — deferred |
| `_fcntl`, `_ioctl`, `_poll`, `_select`, `_getdirentries64`, `_opendir`/`_readdir` | gap | common in file/dir code — deferred |
| `_posix_spawn*`, `_execve`, `_fork`, `_waitpid` | gap | common in process-spawning apps — deferred |
| `_sigaction`, `_sigprocmask`, `_sigaltstack`, `_raise`, `_kill` | gap | crash/signal handling — deferred |
| `_dlopen`, `_dlsym`, `_dlclose` | gap | plugin loading — added (B's `mb_dyld_*` dyld) |
| `_dlerror` | gap | paired with dlopen — deferred |
| `_NSGetExecutablePath`, `_NSGetArgc`/`_NSGetArgv` | gap (`_NXArgc`/`_NXArgv` data only) | yes in CLI apps — deferred |

## stdio and formatting

| symbol | currently shimmed | needed for Apple-linked ObjC app |
|---|---|---|
| `_printf`, `_fprintf`, `_vfprintf`, `_sprintf`, `_snprintf`, `_puts`, `_putchar`, `_fputs`, `_fputc`, `_fwrite`, `_fread`, `_fopen`, `_fclose`, `_fflush`, `_fgets` | yes | yes |
| `_asprintf`, `_vasprintf`, `_sscanf`, `_fscanf`, `_vprintf` | gap | common — deferred |
| `_stdin`/`_stdout`/`_stderr` (`___stdinp`, `___stdoutp`, `___stderrp` data) | yes | yes |

## Threading, TLS and local Mach IPC (agent A wave 1/2)

| symbol | currently shimmed | needed for Apple-linked ObjC app |
|---|---|---|
| `_pthread_create`/`_join`/`_exit`/`_detach`/`_self`/`_equal` | yes | yes |
| `_pthread_mutex_*`, `_pthread_cond_*`, `_pthread_rwlock_*`, `_pthread_once`, `_pthread_key_*`, `_pthread_get/setspecific` | yes | yes |
| `_pthread_mutexattr_*`, `_pthread_condattr_*`, `_pthread_attr_*`, `_pthread_setname_np`, `_pthread_threadid_np` | gap | common in CF/ObjC/FOUNDATION — deferred |
| `__tlv_bootstrap` | yes | yes |
| `_mach_absolute_time`, `_mach_timebase_info` | yes | yes |
| `_mach_msg`, `_mach_port_allocate`, `_mach_port_deallocate`, `_mach_port_mod_refs` | yes | yes |
| `_os_unfair_lock_lock`/`_trylock`/`_unlock` | gap | pervasive in Apple frameworks — deferred (future ticket) |
| cross-process (task) ports, port sets, OOL descriptors | gap | deferred (DA-E3) |

## libm (floating-point shims)

| symbol | currently shimmed | needed for Apple-linked ObjC app |
|---|---|---|
| `_sin`, `_cos`, `_tan`, `_asin`, `_acos`, `_atan`, `_atan2` | gap | yes — added as MB_SHIM_ABI_FP shims |
| `_sinh`, `_cosh`, `_tanh`, `_asinh`, `_acosh`, `_atanh` | gap | yes — added |
| `_sqrt`, `_pow`, `_exp`, `_exp2`, `_expm1`, `_log`, `_log2`, `_log10`, `_log1p`, `_cbrt`, `_hypot` | gap | yes — added |
| `_fabs`, `_floor`, `_ceil`, `_round`, `_trunc`, `_fmod`, `_remainder`, `_fmin`, `_fmax`, `_copysign`, `_ldexp`, `_frexp`, `_modf`, `_scalbn`, `_nan` | gap | yes — added |
| `_sinf`/`_cosf`/`_sqrtf`/`_powf` and the rest of the `f`/`l` variants | gap | common — deferred (single-precision needs s-register adapters) |

## os_log family (libsystem_trace)

| symbol | currently shimmed | needed for Apple-linked ObjC app |
|---|---|---|
| `_os_log`, `_os_log_with_type` | gap | yes — added (stack-slot varargs to stderr) |
| `_os_log_create` | gap | yes — added |
| `_os_log_impl`, `_os_log_error_impl` | gap | emitted by `os_log()` macros in Apple binaries — added (format only, binary arg buffer not decoded) |
| `_os_log_default` (data symbol) | gap | yes — added |
| `_os_log_debug_impl`/`_os_log_fault_impl`, `_os_log_send_and_complain`, `os_log_type_enabled` | gap | deferred |
| real syslog / Console.app delivery | gap | out of scope; stderr only |

## Runtime version probes and error/SDK checks

| symbol | currently shimmed | needed for Apple-linked ObjC app |
|---|---|---|
| `___isPlatformVersionAtLeast` | gap | yes (clang `__builtin_available`) — added |
| `___isOSVersionAtLeast` | gap | yes (older availability checks) — added |
| `___error` | yes | yes |
| `_getenv`, `_os_log` based SDK probes | partial | the rest of the probes are plain libc calls already covered |

## Runtime tables already present (other agents; not re-audited here)

| family | provider on `054dec2` |
|---|---|
| Objective-C runtime, Foundation, `NSLog` | agent C/H (`src/objc_*.c`, `src/foundation/`) |
| CF, AppKit, X11 backend, `.app` loader | agent D (`src/cf/`, `src/appkit/`, `src/app_bundle.c`) |
| libdispatch / GCD, NSOperationQueue | agent E (`src/libdispatch/`, `src/foundation/ns_operation_queue.c`) |
| CoreGraphics / CoreText pointer-form core | agent F (`src/cg/`, `src/ct/`, `mb_cg.h`, `mb_ct.h`) |
| Itanium unwinder | agent G (`src/unwind.c`) |
| dyld image graph, `dlopen` family | agent B (`src/dyld*.c`, `mb_dyld.h`) |
| XPC / CFMessagePort | agent I (`src/xpc/`) |

## Wave 3 additions in this branch (13 names plus families above)

* MB_SHIM_ABI_FP adapters (Apple by-value **and** legacy pointer-form
  register shapes): `_CGContextFillRect`, `_CGContextStrokeRect`,
  `_CGContextClearRect`, `_CGContextDrawImage`,
  `_CGContextSetRGBFillColor`, `_CGContextSetRGBStrokeColor`,
  `_CGContextSetAlpha`, `_CGContextSetLineWidth`,
  `_CGContextMoveToPoint`, `_CGContextAddLineToPoint`,
  `_CGContextAddCurveToPoint`, `_CTFontCreateWithName`, `_CTLineDraw`,
  `_CTLineGetTypographicBounds`, plus the context pass-through wrappers
  `_CGContextCreateWithBitmap` and `_CGContextRelease`.
* MB_SHIM_ABI_FP libm table (31 functions) and the private
  `_mb_shim_test_fp` / `_mb_shim_test_x01` probes.
* INT shims in `g_shims`: `_clock_gettime_nsec_np`, `_getpagesize`,
  `_uname`, `_strlcpy`, `_strlcat`, `_strnlen`, `_strspn`, `_strcspn`,
  `_strpbrk`, `_memmem`, `_bcmp`, `_dlopen`, `_dlsym`, `_dlclose`,
  `_os_log_create`, `_os_log`, `_os_log_with_type`, `_os_log_impl`,
  `_os_log_error_impl`, `___isPlatformVersionAtLeast`,
  `___isOSVersionAtLeast`; data symbol `_os_log_default`.
