# MacBridge compatibility database

Legend: **tested** = executed on real x86-64 Linux; **implemented (untested)** =
written, needs a host run; **missing** = not available (loader reports it).

## Loader / Mach-O

| Feature | Status | Notes |
|---|---|---|
| Thin 64-bit x86-64 Mach-O | implemented (untested) | MH_MAGIC_64 |
| Universal (fat) binaries | implemented (untested) | selects x86-64 slice; arm64-only → exit 125 |
| LC_SEGMENT_64 mapping | implemented (untested) | MAP_FIXED_NOREPLACE; zero-fill BSS |
| LC_MAIN entry | implemented (untested) | entryoff resolved via file range; `argc/argv/envp/apple` in rdi/rsi/rdx/rcx |
| LC_UNIXTHREAD entry | implemented (untested) | x86_THREAD_STATE64 (flavor 4, count 42) restored |
| LC_SYMTAB | implemented (untested) | for export/diagnostic lookup |
| Malformed input rejection | implemented (untested) | exit 126/124/125 distinct codes |
| Dylib loading (DYLD_LIBRARY_PATH) | implemented (untested) | libSystem via shims |
| Rebase opcodes | implemented (untested) | slide 0; validated and counted |
| Bind / lazy / weak bind opcodes | implemented (untested) | pointer + absolute32 types |
| Chained fixups | implemented (untested) | DYLD_CHAINED_PTR_64 and PTR_64_OFFSET formats |
| Export trie | implemented (untested) | reexport flags not followed |
| Thread-local variables | missing | reported as normal bind behavior for now |
| ObjC metadata (__objc_classlist) | missing | needed for Milestone 5 |
| arm64 slice execution | missing | exit 125 until Milestone 7 DBT |

## Darwin syscalls (direct `syscall`, class 0x2000000)

| Syscall | Status | Notes |
|---|---|---|
| exit (1) | implemented (untested) | → Linux exit_group |
| read (3) / write (4) | implemented (untested) | |
| open (5) | implemented (untested) | flag translation |
| close (6) | implemented (untested) | |
| getpid (20) | implemented (untested) | |
| access (33) | implemented (untested) | |
| munmap (73) | implemented (untested) | |
| mprotect (74) | implemented (untested) | |
| fstat/stat/lstat (188–190) | implemented (untested) | 144-byte struct stat64 conversion |
| mmap (197) | implemented (untested) | flag translation |
| lseek (199) | implemented (untested) | |
| stat64/fstat64/lstat64 (338–340) | implemented (untested) | |
| everything else | missing | ENOSYS (78) with CF set |

## libSystem shims (Mach-O name → host function)

Implemented (untested): `_write _read _close _open _lseek _access _getpid _fstat
_stat _lstat _mmap _munmap _mprotect _exit _abort _getenv _setenv _unsetenv
___error _malloc _calloc _realloc _free _posix_memalign _memcpy _memmove _memset
_memcmp _memchr _bzero _strlen _strcmp _strncmp _strcpy _strncpy _strcat _strncat
_strchr _strrchr _strstr _strdup _strndup _strcasecmp _strncasecmp _printf _fprintf
_vfprintf _sprintf _snprintf _puts _putchar _fputs _fputc _fwrite _fread _fopen
_fclose _fflush _fgets _atoi _atol _atoll _strtol _strtoul _strtoll _strtoull
_strtod _qsort _isatty _dup _dup2 _pipe _unlink _rename _mkdir _rmdir _chdir _getcwd
_gettimeofday _time _clock_gettime _nanosleep _usleep _sleep _mach_absolute_time
_mach_timebase_info _getuid _geteuid _getgid _getegid _arc4random _arc4random_uniform
_arc4random_buf ___stack_chk_fail`, data `___stdoutp ___stderrp ___stdinp ___progname
_NXArgc _NXArgv _environ`.

Notable missing: pthread, getdirentries/opendir, getopt, sigaction, poll/select,
ioctl, locale, error/strerror, perror, fcntl, flock, readlink/realpath, glob/fnmatch,
stdio vfprintf beyond basics, C++ runtime (libc++), Swift runtime, ObjC runtime,
Foundation, AppKit, CoreGraphics, CoreAnimation, CoreAudio, and the rest of Cocoa.
