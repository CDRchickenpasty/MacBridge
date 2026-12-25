# Wave 3 — Apple-linked binaries (agent B)

Branch: `feat/agent-b-wave3-apple` off `main` `054dec2`.
Owner signoff: DB3.1 A (load-time map, `MB_REPLACE_PREFIX`/`MB_DYLD_MAP`),
DB3.2 A (all listed replacement dylibs, fallback B if infeasible), DB3.3 A
(PTR formats 2/3/4/5 + multi-start, non-arm64e), DB3.4 A (`__objc_stubs` is
normal clang 15+ 16-byte stubs), DB3.5 A (shared-cache-only paths stay an
explicit "not provided" error).

## T1 — Apple ld feature matrix and install-name list

| Apple ld / Mach-O feature | Status on main | Wave 3 handling |
| --- | --- | --- |
| Chained fixups `DYLD_CHAINED_PTR_64` (2), `_64_OFFSET` (6) | implemented | unchanged; existing fixture coverage |
| `DYLD_CHAINED_PTR_32` (3) | unsupported | 32-bit chain entries, bind bit 31, ordinal 20, addend 6, 26-bit vmaddr target; `max_valid_pointer` non-pointer bias restored |
| `DYLD_CHAINED_PTR_32_CACHE` (4) | unsupported | 32-bit rebase-only, 30-bit target + 2-bit next; target is an offset from the image base (the image acts as its own cache; no shared-cache parser) |
| `DYLD_CHAINED_PTR_32_FIRMWARE` (5) | unsupported | 32-bit rebase-only, 26-bit vmaddr target + 6-bit next |
| ARM64E pointer formats (1/7/9/12) | format 1 legacy fixture alias only | formats 7/9/12 remain explicit quoted errors; arm64e execution out of scope |
| Multi-start page chains (`DYLD_CHAINED_PTR_START_MULTI` 0x8000) | supported for 64-bit | supported for 32-bit PTR_32 too; overflow index bounds-checked |
| `DYLD_CHAINED_IMPORT` formats 1/2/3 | implemented | unchanged; works with 32-bit and 64-bit chains |
| `__objc_stubs` | unhandled section | parsed/exposed as 16-byte clang 15+ stubs calling `objc_msgSend`; `mb_dyld_objc_stubs` returns data/size/stub_size, `mb_dyld_get_section` finds it; C runtime resolves |
| `__objc_classrefs`, `__objc_superrefs` | only generic `get_section` | exposed via `mb_dyld_objc_refs` as mapped pointer sections; missing = NULL/0 |
| `__objc_selrefs` / `__objc_classlist` / `__objc_protolist` / `__objc_methname` | implemented | unchanged; tests extended |
| `LC_DYLD_EXPORTS_TRIE` edge shapes | implemented (NUL-terminated variable-length edges, re-export terminals, stub+resolver) | reused by replacement dylibs with long/prefix-sharing symbol sets; tests resolve re-export terminals through lookup_shim |
| `LC_BUILD_VERSION` platform/tools | parsed platform/minos/sdk, ntools fit checked | tool records stored (`MB_DYLD_MAX_TOOLS` = 16), exact cmdsize check, platform 1..12 validated (platform 13 explicit quoted error) |
| `LC_VERSION_MIN_*` | parsed/recorded | unchanged; name-only symbol matching (DB2) |
| Weak imports / weak dylibs / weak definitions | implemented | unchanged; weak missing Apple dependency resolves NULL with log |
| `LC_RPATH` into SDK frameworks | @rpath/@loader_path/@executable_path | unchanged; direct Apple framework install names intercepted before @rpath resolution |
| `LC_LOAD_UPWARD_DYLIB`, `LC_LAZY_LOAD_DYLIB`, `LC_REEXPORT_DYLIB` | parsed/loaded | unchanged |
| `LC_SYMTAB` / `LC_DYSYMTAB` / `LC_DYLD_INFO(_ONLY)` | implemented | unchanged |
| Shared-cache extraction | none | not added (DB3.5); unknown Apple system paths are explicit `not provided` errors |

### Install-name list

Provided (load-time map, DB3.1 A):

| Apple install name | Target |
| --- | --- |
| `/usr/lib/libSystem.B.dylib`, `/usr/lib/libSystem.dylib` | libSystem shim table (no file read) |
| `/usr/lib/libobjc.A.dylib`, `/usr/lib/libobjc.dylib` | `libobjc.A.dylib` replacement |
| `/System/Library/Frameworks/Foundation.framework/Versions/{C,A}/Foundation`, `.../Foundation.framework/Foundation` | `Foundation` replacement |
| `/System/Library/Frameworks/AppKit.framework/Versions/{C,A}/AppKit`, `.../AppKit.framework/AppKit` | `AppKit` replacement |
| `/System/Library/Frameworks/CoreFoundation.framework/Versions/{A,C}/CoreFoundation`, `.../CoreFoundation.framework/CoreFoundation` | `CoreFoundation` replacement |
| `/System/Library/Frameworks/CoreGraphics.framework/Versions/{A,C}/CoreGraphics`, `.../CoreGraphics.framework/CoreGraphics` | `CoreGraphics` replacement |
| `/System/Library/Frameworks/CoreText.framework/Versions/{A,C}/CoreText`, `.../CoreText.framework/CoreText` | `CoreText` replacement |
| `/usr/lib/system/libdispatch.dylib`, `/usr/lib/libdispatch.dylib`, `/System/Library/Frameworks/Dispatch.framework/...` | `libdispatch.dylib` replacement |
| `/System/Library/Frameworks/Security.framework/Versions/{A,C}/Security`, `.../Security.framework/Security` | `Security` replacement (empty export trie; no Security API in this wave) |
| Other `/usr/lib/...` or `/System/Library/...` paths | out of scope: explicit `not provided` error naming quoted path + framework (DB3.5) |
| Bare/non-Apple paths, `/usr/local`, `/opt`, `/Library`, `@rpath`, `@loader_path`, `@executable_path` | normal standalone file resolution |

`MB_REPLACE_PREFIX` (or `MB_REPLACEMENTS_DIR`) changes the replacement
directory; `MB_DYLD_MAP="apple=path;apple=shim;apple=missing"` overrides
entries. Default prefix search: `<mb-loader dir>/replacements`,
`<mb-loader dir>/../share/macbridge/replacements`,
`~/.local/share/macbridge/replacements`, `/usr/local/share/macbridge/replacements`,
`/usr/local/lib/macbridge/replacements`.

## T3 — export manifest and replacement dylib list

`mb_dyld.h` additions: `mb_dyld_map_kind_t`, `mb_dyld_install_name_map_t`,
`mb_dyld_install_name_map()`, `mb_dyld_objc_refs()`,
`mb_dyld_objc_stubs()`, `mb_dyld_supports_objc_stubs()`. No existing ABI
changed (`mb_dyld_objc_sections`, `mb_dyld_get_section`, `mb_dyld_dlopen`,
`mb_dyld_dlsym`, `mb_dyld_dlclose`, `mb_dyld_lookup`, `mb_dyld_lookup_flat`
keep their signatures).

Replacement dylibs generated by `src/replacements/gen_replacements.py`
(thin ARM64 MH_DYLIB, install name = Apple path, `LC_LOAD_DYLIB
/usr/lib/libSystem.B.dylib` ordinal 1, export trie with
`EXPORT_SYMBOL_FLAGS_REEXPORT` terminals to ordinal 1; actual symbol counts
are written to `build/replacements/exports.txt` on every test run):

| File | Install name | Export whitelist source |
| --- | --- | --- |
| `libobjc.A.dylib` | `/usr/lib/libobjc.A.dylib` | `S(...)` entries in `src/objc_runtime_dylib_bootstrap.c` (C's runtime surface; future C additions picked up from the same table) |
| `Foundation` | `/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation` | Foundation classes in `src/foundation/foundation_init.c` + `ns_foundation_classes.c` + agent H `NS*_class` declarations, `_NSLog`, `IO_SYM` H symbols, NSOperation/NSOperationQueue |
| `AppKit` | `/System/Library/Frameworks/AppKit.framework/Versions/C/AppKit` | `AK_F`/`AK_D` entries + `g_appkit_classes` in `src/appkit/ns_object_stub.c` and `create_appkit_class` names |
| `CoreFoundation` | `/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation` | `CF_F`/`CF_D` in `src/cf/cf_string.c` |
| `CoreGraphics` | `/System/Library/Frameworks/CoreGraphics.framework/Versions/A/CoreGraphics` | `CG_F` in `src/cg/cg_context.c` |
| `CoreText` | `/System/Library/Frameworks/CoreText.framework/Versions/A/CoreText` | `CT_F` in `src/ct/ct_font.c` |
| `libdispatch.dylib` | `/usr/lib/system/libdispatch.dylib` | `DF` in `src/libdispatch/dispatch.c`, dispatch globals, NSOperation classes |
| `Security` | `/System/Library/Frameworks/Security.framework/Versions/A/Security` | empty whitelist (no Security API implemented this wave) |

Resolution order: load-time install-name map (override, table, Apple
missing) -> `dyld_load_deps` loads replacement before dependents ->
`dyld_reexport_lookup` sees the replacement's libSystem.B dependency as
`DYLD_DEP_SHIM` -> `ctx.lookup_shim` (`mb_shim_lookup`, then
`mb_objc_lookup_symbol`). No duplicate definitions: replacement dylibs export
only re-export terminals (no addresses/code), the host shim table owns the
implementations, and a flat lookup checks shims before images.

## Design summary

- `src/dyld_install_names.c` (new, unity-included by `src/dyld.c`): table +
  env overrides; `MISSING` for unknown Apple system paths and for a known
  replacement whose file is absent; error `"<requester>": <cmd> "<path>":
  not provided (framework "<name>"[; replacement dylib "<path>" missing])`.
- `mb_dyld_dlopen` accepts Apple install names: replacement returns the
  loaded image (existing node deduplicated by resolved path/install name);
  libSystem returns a stable shim pseudo-node whose `dlsym` uses
  `lookup_shim`; missing Apple paths return NULL with the same quoted error.
- `src/dyld_bind.c`: formats 3/4/5 4-byte walker, 32-bit writes, PTR_32
  non-pointer bias, 32-bit self-check bit 31, multi-start works for all
  formats (4-byte stride). Formats 7/9/12 error explicitly.
- `src/dyld_load_commands.c`: stores section reserved1/2/3, build tool
  records; exact `LC_BUILD_VERSION` cmdsize and platform 1..12 validation.
- `src/dyld_objc_sections.c`: adds `__objc_classrefs`/`__objc_superrefs` and
  `__objc_stubs` readout; missing sections remain NULL/0.
- `src/dyld_symbols.c`: shim pseudo-node lookup path for dlsym/flat lookup.
- Replacement generator writes each dylib with install name, libSystem.B
  dependency, export trie, `LC_DYLD_EXPORTS_TRIE`, `LC_BUILD_VERSION`, and
  linker symlinks (`libFoundation.dylib`, ...). No A/C/D/E/F/G/H/I source is
  edited.

## Fixture provenance and known gaps

- No real Apple-built binary (Apple clang + Apple ld + macOS SDK) is
  available in this Linux workspace. All fixtures are synthetic:
  `apple-objc-main` / `apple-objc` are built with `clang -target
  arm64-apple-macosx11` and `ld64.lld` against the generated replacement
  dylibs; `apple-objc-main`, `apple-missing-main`, `apple-sections.dylib`,
  `apple-bad-platform.dylib`, `apple-bad-buildsize.dylib` and the chained
  fixups fixtures are hand-crafted Mach-O files. Do not read this as proof
  that an actual Apple-built binary runs.
- arm64e formats 7/9/12 are explicit errors; arm64e execution is out of
  scope.
- Formats 4/5 are implemented with the 32-bit entry layouts; their adapted
  runtime-pointer follow-up is synthetic (no real shared-cache/firmware
  image fixture exists in this workspace).
- Security replacement is an empty shell: the install name maps, any
  Security import is an unresolved symbol (not implemented).
- Shared-cache extraction is deferred (DB3.5): every Apple path not in the
  install-name table is an explicit `not provided` error.
- C Wave 3's new class_addMethod/swizzle/sync/KVO/KVC symbols are included
  automatically only if they are present in C's `S(...)` lookup table on the
  merged base; this branch is off `054dec2` and does not edit C's files.

## Wave 4 — real Apple fixture contract and framework shells (DB4.1–DB4.4 A)

Owner signoff: DB4.1 A (framework shells load; call-time explicit
not-implemented diagnostic + exit 127), DB4.2 A (real fixture env contract),
DB4.3 A (structured explicit error for arm64e chained formats 7/9/12),
DB4.4 A (all eight framework shells).

### Framework shells

`src/replacements/gen_replacements.py` emits thin ARM64 MH_DYLIB shells for
CoreServices, IOKit, QuartzCore, Metal, CoreAnimation, AVFoundation, CoreData
and WebKit. Install names: `/System/Library/Frameworks/<F>.framework/Versions/
{A,C}/<F>` and `/System/Library/Frameworks/<F>.framework/<F>` map to the
replacement file. Each shell has:

- the Apple install name (`LC_ID_DYLIB`) and a libSystem.B re-export trie as
  before (so no duplicate host shim definitions are shadowed);
- a curated common-entry whitelist (functions and ObjC class symbols) written
  to `build/replacements/shells.txt`; every whitelisted symbol re-exports to
  libSystem.B and, when `lookup_shim` has no host implementation, resolves
  through the shell's `__TEXT,__mb_shell` table to a guest ARM64 stub;
- a stub that writes `MacBridge: framework shell <Framework>: <symbol> not
  implemented` to stderr and exits 127 (DB4.1 A). Whitelisted ObjC class
  symbols resolve to the same stub address; calling them as C functions gives
  the diagnostic, while using the value as a real class object is a known gap;
- `Security` stays the Wave 3 empty replacement (no Security API claimed).

Whitelists cover common entries only. Symbols not listed remain unresolved
(link/load error), not silent; no CoreServices/IOKit/QuartzCore/Metal/
CoreAnimation/AVFoundation/CoreData/WebKit API is claimed implemented.
`MB_DYLD_MAP` overrides remain documented via the install-name table.

### Chained fixups formats 7/9/12 (DB4.3 A)

`dyld_apply_chained_fixups` checks `starts_in_segment` size/page bounds
before reporting unsupported formats, then emits a structured quoted error:
`"<path>": LC_DYLD_CHAINED_FIXUPS pointer format 9
(DYLD_CHAINED_PTR_ARM64E_USERLAND) is arm64e and not supported (arm64e
execution is out of scope)`. Truncated headers/starts payloads produce
structured errors and do not crash.

### Real Apple fixture contract (DB4.2 A)

- Place owner-built fixtures under `tests/fixtures/apple/` (committed by the
  fixtures-only PR; do not edit the binaries):
  `hello-apple` (CLI, links Foundation/CoreFoundation/libobjc.A/libSystem.B)
  and `SampleAppleApp.app` (bundle, adds AppKit, binary Info.plist).
- Default discovery in `tests/programs/agent-b/run-agent-b.sh`: when
  `MB_APPLE_FIXTURE` is unset it runs any present
  `tests/fixtures/apple/hello-apple` and `SampleAppleApp.app`. Set
  `MB_APPLE_FIXTURE=<path>` to run one explicit executable or `.app`.
  `MB_APPLE_FIXTURE_EXPECT=<substring>` is optional. `.app` runs under
  Xvfb with `MB_APPKIT_AUTOTERMINATE_MS` (default 2000) and a 20 s timeout.
  Default discovery prints an attributed SKIP when the tree lacks the A/C
  Wave 4 runtime shims (`___stack_chk_guard` / `___CFConstantStringClassReference`);
  set `MB_APPLE_FIXTURE_STRICT=1` to force the run anyway.
- Success: interpreter rc 0 and JIT rc 0, identical combined stdout/stderr,
  and the optional expected substring present. Any failure records rc and
  output; never claim success without running the real fixture.
- When no real fixture is present, the suite prints
  `SKIP: real Apple fixture (MB_APPLE_FIXTURE unset ...)`; synthetic
  clang/ld64.lld and hand-crafted fixtures remain the default.
- `MB_APPLE_DYLIB_FIXTURE=<path>` (plus optional
  `MB_APPLE_DYLIB_SYMBOL=<mangled symbol>`) loads a real Apple-built dylib
  through the dyld graph and checks `mb_dyld_lookup`/`mb_dyld_dlsym` on the
  real export trie/re-export; unset prints a SKIP with attribution.
- Provenance helper `tests/programs/agent-b/check-apple-fixture.sh` runs
  `file`, `lipo -archs` and `otool -L` when available (rejects fat/wrong-arch,
  Swift, `@rpath`/`@loader_path`/`@executable_path`, third-party paths;
  warns when a tool is missing) and parses the Mach-O header directly for
  thin ARM64. Structural/tool checks are best effort and do not prove Apple
  compiler identity.
- Runner helper: `tests/programs/agent-b/run-apple-fixture.sh <path>`.
  Manual dispatch: `MB_APPLE_FIXTURE=tests/fixtures/apple/hello-apple bash
  tests/programs/agent-b/run-agent-b.sh` from the repo root; CI uses the
  existing `workflow_dispatch` trigger and default discovery.

### Real fixture binding support (agent B, Wave 4)

- CoreFoundation replacement whitelist includes the Apple clang
  constant-string isa data symbols `___CFConstantStringClassReference` and
  `__CFConstantStringClassReference`; the re-export terminal reaches
  `lookup_shim` -> `mb_objc_lookup_symbol` (agent C Wave 4) which returns
  the `NSConstantString` class object.
- For reserved ObjC metadata names (`_OBJC_CLASS_$_*`,
  `_OBJC_METACLASS_$_*`) imported from a dependency whose replacement trie
  has no entry, `dyld_resolve_ordinal` falls back to `lookup_shim` before
  treating the reserved name as an allowed NULL. Real Apple binaries bind
  Foundation classes (for example `NSDictionary` and `NSConstantArray`)
  through CoreFoundation's re-export surface.
- Observed on a scratch overlay with the A/C Wave 4 commits:
  `SampleAppleApp.app` runs to exit 0 in interpreter and JIT (auto-timer
  terminate); `hello-apple` resolves all imports and reaches `NSLog`, then
  crashes in `mb_format_build_core` because Apple's default
  `-fconstant-cfstrings` 32-byte `__cfstring` layout (`isa`, flags,
  `cString`, length) differs from Foundation's `{isa, utf8, length}`
  `mb_string_t` — recorded as the next C gap, not fixed here (no C edits).
