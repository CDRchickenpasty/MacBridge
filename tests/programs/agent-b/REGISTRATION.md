# Agent B registration requests (self-contained; not applied here)

Branch `feat/agent-b-dyld` keeps its new modules compiled through
`src/dyld.c` (`#include "dyld_load_commands.c"` etc.) so the existing
`Makefile` and `tests/run.sh` build lists need no edits. The blocks below
are the registration requests for the shared files owned by the integrator.

## tests/run.sh

Inside the `if is_x86_64; then` block, after the `hello_bind stdout exact`
check, add the agent B suite. Its script calls `make` itself and builds the
ARM64 guest binaries with clang + ld64.lld, so gate on those tools being
present.

```bash
  # ---- agent B dyld: image graph, two-level symbols, rpath, weak, ObjC sections
  if command -v "${CLANG:-clang}" >/dev/null 2>&1 &&
     command -v "${LD64_LLD:-ld64.lld}" >/dev/null 2>&1; then
    if AGENT_B_GATE_JIT=1 bash "$HERE/tests/programs/agent-b/run-agent-b.sh" \
         > "$BUILD/agent-b.log" 2>&1; then
      ok "agent B dyld suite (image graph, symbols, fixups, ObjC sections)"
    else
      bad "agent B dyld suite (see build/agent-b.log)"
    fi
  else
    skip "agent B dyld tests (clang/ld64.lld not installed)"
  fi
```

Do not add entries for `tests/programs/agent-b/*` to
`tests/programs.manifest`: `scripts/build-clang-programs.sh` only looks at
`tests/programs/$base.c` and `tests/run.sh` expects `OK $base`; the agent B
binaries are dylib+bundle layouts built by their own script, so the manifest
loop is not the right owner. If a single manifest is required later, extend
the build script to accept subdirectory bases and emit the matching
`OK agent-b-...` names.

## ARCHITECTURE.md — image graph section

Add a "dyld image graph" section after the module list:

```markdown
## dyld image graph (agent B, `src/dyld.c`, `src/mb_dyld.h`)

`mb_link_image()` parses load commands again (sections, LC_RPATH,
LC_ID_DYLIB, LC_BUILD_VERSION, LC_DYSYMTAB), builds an image graph of the
main executable and its LC_LOAD_*/LC_REEXPORT_DYLIB/LC_LOAD_WEAK_DYLIB
dependencies, resolves @rpath/@loader_path/@executable_path, and loads
each dependency before the images that depend on it. Binding is eager
(DB1 c), symbol matching is name-only (DB2 a), and only standalone dylib
files are read (DB3 b): a shared-cache-only path is an explicit error
quoting the path. Exported dylib segments are appended to the main
image's segment table so the existing ARM64 engine can execute and read
cross-image code without changes to `arm64.c`.

`src/dyld_load_commands.c` re-parses load commands (macho.c keeps only
segments/dylib names); `src/dyld_symbols.c` resolves two-level ordinals,
self/main/flat/weak lookups, re-exports, weak definitions and reserved
_OBJC_CLASS_$_/_OBJC_METACLASS_$_ names; `src/dyld_rebase.c` applies
LC_DYLD_INFO rebases and checks chained pointer sections;
`src/dyld_bind.c` eagerly applies normal, weak and lazy binds plus
LC_DYLD_CHAINED_FIXUPS; `src/dyld_objc_sections.c` exposes
__objc_classlist/__objc_selrefs/__objc_protolist/__objc_methname to C.
dlopen/dlsym/dlclose are the host API; dlclose is a documented no-op:
images stay mapped for the process lifetime.
```

## ROADMAP.md

Keep milestone 3 "in development"; append to its Notes column:

`dyld image graph, eager binds, two-level/reexport/weak symbols and ObjC section exposure (agent B)`

Do not mark ObjC runtime or Foundation implemented: only the C-facing
section readout is exposed; the runtime remains agent C's.

## COMPATIBILITY.md — load command matrix

Add these rows to the compatibility table:

| load command | support |
| --- | --- |
| `LC_LOAD_DYLIB`, `LC_LOAD_WEAK_DYLIB` | loaded; weak missing resolves NULL, strong missing is an error with quoted path |
| `LC_REEXPORT_DYLIB` | loaded; re-exported symbols resolve through the re-export (test proven) |
| `LC_LOAD_UPWARD_DYLIB`, `LC_LAZY_LOAD_DYLIB` | parsed and loaded eagerly; missing weak/lazy dependency resolves NULL |
| `LC_ID_DYLIB` | install-name matching/deduplication |
| `LC_RPATH` | @rpath expansion with @executable_path/@loader_path |
| `LC_BUILD_VERSION` / `LC_VERSION_MIN_*` | parsed and recorded; symbol matching is name-only (versions not compared) |
| `LC_DYLD_INFO(_ONLY)` | rebase/bind/weak/lazy streams applied eagerly; types 1/2/3; `BIND_OPCODE_THREADED` is an explicit error |
| `LC_DYLD_CHAINED_FIXUPS` | pointer formats `DYLD_CHAINED_PTR_64` and `_64_OFFSET`; imports formats 1/2/3; multi-start is an explicit error |
| `LC_DYLD_EXPORTS_TRIE` | export lookup incl. re-export terminals |
| `LC_SYMTAB` / `LC_DYSYMTAB` | defined-symbol fallback / pointer sections for self-check and ObjC readout |
| `dyld_shared_cache` dylibs | standalone files only; explicit error quoting the path (DB3 b) |
| dlclose | no-op; images stay mapped and handles remain usable |

## CHANGELOG.md

Under Unreleased/Added:

```markdown
- dyld: image graph loader with eager binding, two-level namespace and
  weak/re-export symbol resolution, @rpath/@loader_path/@executable_path,
  LC_DYLD_INFO + chained-fixups applications, ObjC section exposure
  (classlist/selrefs/protolist/methname), and host dlopen/dlsym/dlclose
  (agent B; tests/programs/agent-b/run-agent-b.sh).
```

## Optional separate compilation (Makefile / tests/run.sh build())

The branch ships `src/dyld_load_commands.c`, `src/dyld_symbols.c`,
`src/dyld_rebase.c`, `src/dyld_bind.c`, `src/dyld_objc_sections.c` as
unity-included modules. To compile them separately, add those five files
to `SRCS` in `Makefile` and to the `gcc` command in `tests/run.sh`, then
remove the five `#include "dyld_*.c"` lines near the middle of
`src/dyld.c`. Nothing else changes.
