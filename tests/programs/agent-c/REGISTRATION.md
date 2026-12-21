# Agent C registration requests (ObjC runtime + minimal Foundation)

Executable form: `tests/programs/agent-c/apply_registration.py` (`--check` dry run).
The agent C branch only adds owned files; shared files are edited only by the
script. Every edit is idempotent and each anchor must occur exactly once,
otherwise the script fails loudly.

## Code / shared-file requests

| File | Anchor | Change |
| --- | --- | --- |
| `Makefile` | unique line starting `SRCS := ` | append `$(wildcard src/objc_*.c) $(wildcard src/foundation/*.c)` as a continuation |
| `Makefile` | unique line starting `HDRS := ` | append `$(wildcard src/mb_*.h) $(wildcard src/objc_*.h)` and `$(wildcard src/foundation/*.h)` |
| `Makefile` | `@mkdir -p build/obj` | `@mkdir -p $(dir $@)` so `build/obj/foundation/*.o` can be created |
| `tests/run.sh` | line `"$HERE/src/macho.c" "$HERE/src/dyld.c" "$HERE/src/shims.c" \` | add `"$HERE"/src/objc_*.c "$HERE"/src/foundation/*.c \` (disjoint from agent A's `"$HERE/src/darwin_syscall.c"` line anchor) |
| `tests/run.sh` | `  # ---- compiled ARM64 Mach-O programs (Clang + LLVM ld64.lld)` | insert the agent C suite hook before it: runs `tests/programs/agent-c/run-agent-c.sh`, parses its `RESULT` lines and calls `ok`/`bad` per check and per `JIT differential` comparison |
| `src/main.c` | `#include "arm64.h"` + `static void usage(void)` | add `#include "mb_objc.h"` and `lookup_shim()` (`mb_shim_lookup` then `mb_objc_lookup_symbol`) |
| `src/main.c` | `ctx.lookup_shim = mb_shim_lookup;` | `ctx.lookup_shim = lookup_shim;` |
| `src/main.c` | `mb_shims_init();` + `mb_shims_set_args(...)` | call `mb_objc_bootstrap(&image)` before shims init (returns error → exit code mapping) |
| `src/shims.c` | end of `mb_shim_call` (after `g_shims` loop, `return 0;`) | fall back to `mb_objc_shim_call(fn, args, ret)` |
| `src/shims.c` | `static void shim_free(void *p) { free(p); }` | skip guest-arena pointers via `mb_objc_guest_ptr(p)` (class_copyPropertyList arrays live in the guest arena so guest code can read them) |
| `src/arm64.c` | `uint64_t ret = 0;` + `if (!mb_shim_call(...)) {` in `do_branch` | insert a weak `mb_shim_enter(c->sp)` call before the shim call so direct `_NSLog` calls read stack-passed varargs (marker-based; no decoder/syscall changes) |

`tests/run.sh` anchor contexts (agent C hook is the comment line
`  # ---- compiled ARM64 Mach-O programs (Clang + LLVM ld64.lld)`):

```
  # ---- compiled ARM64 Mach-O programs (Clang + LLVM ld64.lld)   <- agent C inserts before this line
  ...
  # ---- syscall translation: hello writes 14 bytes; ...         <- agent A inserts before this line
  ...
  out=$("$BIN" "$FIX/hello_bind" 2>/dev/null); rc=$?              <- agent B inserts after this block's fi
  ...
```

Agent A's add-block anchors on the `darwin_syscall` build line and the
syscall-translation comment; agent B's suite hook anchors on the hello_bind
`fi` tail. All three anchors are disjoint and order-independent.

Counts contributed by the hook: 17 guest tests + the NSLog deterministic
digest = 18 checks (`ok "agent C: ..."`) and 17 interp/JIT comparisons
(`ok "JIT differential <name> == interpreter"`), i.e. +35 to `Passed` and
+17 comparisons in the standard `tests/run.sh` summary (the same way `run_diff`
counts a JIT differential success as one PASS).

## Not needed

- `tests/programs.manifest`: the agent-c runner compiles its own `.m` tests
  with `-fobjc-arc`; no `.c` guest program is added to the manifest.
- `src/darwin_syscall.c` `g_sysmap`: no new Darwin syscalls, so none of agent
  A's keys (286, 301–309, 334, 360, 361, 372, 610, 611) are added or touched.
- `src/arm64.c`: no decoder/syscall changes; the guest `objc_msgSend` stub
  lives in `tests/programs/agent-c/objc_msgsend_stub.S`.  The only request is
  the marker-based weak `mb_shim_enter(c->sp)` hook in `do_branch` for
  stack-passed `_NSLog` varargs (optional: without it the shim falls back to
  x1..x5 and test binaries use the guest `_NSLog` trampoline).

## Dependency contracts

- Agent B `src/mb_dyld.h` (present on the updated main): `mb_dyld_objc_sections`
  (0 = MB_OK, list counts are pointer-entry counts, cstring count is bytes from
  `__TEXT,__objc_methname`) and `mb_dyld_get_section` (1 = present, 0 = absent).
  `objc_class_register.c` switches to them via `__has_include("mb_dyld.h")` (sets
  `MB_DYLD_OBJC_SECTIONS_AVAILABLE`); the local Mach-O scan and the
  `/* stub marker: agent-b mb_dyld_objc_sections */` marker remain for a tree
  without the header.
- Agent A `src/mb_thread.h` (present on the updated main): the refcount
  table, weak table and autorelease pool are serialised through one
  `mb_pthread_mutex_t` (`mb_pthread_once` + `mb_pthread_mutex_lock/unlock`)
  when `__has_include("mb_thread.h")` is true (`objc_runtime.c` lock helpers,
  used from `objc_runtime.c` and `objc_arc.c`). The no-op single-threaded
  fallback compiles only when the header is absent and is marked
  `/* stub marker: agent-a mb_pthread_* */`.

## Docs

`apply_registration.py` also inserts/updates:

- `ARCHITECTURE.md`: "Objective-C runtime and minimal Foundation (agent C)"
  and "Objective-C language gaps (agent C)" before `## Design rules`.
- `ROADMAP.md`: milestone 5 row → in development (language gaps summary);
  next work item 5 → in-tree runtime, remaining gaps listed.
- `COMPATIBILITY.md`: `| ObjC metadata |` row → CI-tested; agent C matrix
  section appended after `CoreAudio, Metal.`; status rows updated for
  `@property` synthesis, blocks, protocols, associated objects,
  NSMutableString, stack-passed NSLog varargs, weak concurrency and
  `register_image` (idempotent on a tree that already has the previous
  agent C section).
- `CHANGELOG.md`: agent C entry under `## 0.3.6 (in development)`, the
  language-gaps entries and the updated known-gaps list (idempotent).

The validation recipe (no committed workflow): on a checkout of the base tree,
run `python3 tests/programs/agent-a/apply_registration.py --check .` /
`apply_registration.py .`, the same for agent B, then
`python3 tests/programs/agent-c/apply_registration.py --check` and
`python3 tests/programs/agent-c/apply_registration.py`, build with
`make CFLAGS="-std=gnu11 -O2 -g -Wall -Wextra -Werror -Wno-unused-parameter"`,
and run `tests/programs/agent-c/run-agent-c.sh` + `tests/run.sh`. This is how
the 135/0/0/45 run and the agent-c 10/0/0 run were verified; the temporary
`.github/workflows/agent-c-objc.yml` was removed before merge so nothing runs
duplicate validation on main.
