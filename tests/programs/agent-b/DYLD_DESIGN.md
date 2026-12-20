# Agent B — dyld image graph, symbols, fixups, ObjC sections

Date: 2026-12-20. Branch: `feat/agent-b-dyld` off `main`. Owner signoff:
DB1 (c) eager binding, DB2 (a) name-only matching, DB3 (b) standalone dylib
files only, and dlclose no-op were confirmed by the owner; T4-T9 follow them.

## T1 — load-command / opcode coverage matrix

| load command (value) | current support on main | gap before T4 |
| --- | --- | --- |
| `LC_SEGMENT_64` (0x19) | parsed by macho.c: segments, file ranges, mapping | none for scanning; sections are re-parsed from the file by dyld_load_commands.c (macho.c keeps no sections) |
| `LC_LOAD_DYLIB` (0x0c) | name/timestamp/version stored in `img->dylibs[]` | kind is lost; no ordinal, no path resolution, no loading of dependencies |
| `LC_LOAD_WEAK_DYLIB` (0x80000018) | parsed identically to `LC_LOAD_DYLIB` | must stay distinct: missing file is not an error and weak imports resolve NULL |
| `LC_REEXPORT_DYLIB` (0x8000001f) | parsed identically to `LC_LOAD_DYLIB` | must load and re-export symbols (test proves it); otherwise documented gap |
| `LC_LOAD_UPWARD_DYLIB` (0x80000023) | **not parsed** | gap: if present, report known gap / load like a normal dependency only if test proves it |
| `LC_LAZY_LOAD_DYLIB` (0x20) | **not parsed** | gap: info-log; rare in ARM64 output |
| `LC_ID_DYLIB` (0x0d) | **not parsed** | needed for install-name matching, self-references, `@rpath` dedup |
| `LC_RPATH` (0x8000001c) | **not parsed** | needed for `@rpath` expansion; multiple entries order matters |
| `LC_BUILD_VERSION` (0x32) | **not parsed** (`LC_VERSION_MIN_MACOSX` 0x24 also ignored) | needed for DB2 (recorded, name-only match); invalid cmdsize errors |
| `LC_DYLD_INFO` (0x22) / `LC_DYLD_INFO_ONLY` (0x80000022) | parsed (offsets/sizes stored) | opcodes processed; SET_TYPE_IMM values other than pointer must be explicit errors/known gap |
| `LC_DYLD_CHAINED_FIXUPS` (0x80000034) | parsed (offset/size stored) | pointer formats 1/6 handled; multi-start (0x8000) is an explicit error; other formats error with quoted path+cmd |
| `LC_DYLD_EXPORTS_TRIE` (0x80000033) | parsed (offset/size stored) | trie lookup exists; reexports return 0 (gap) unless added |
| `LC_SYMTAB` (0x02) | parsed (symoff/nsyms/stroff/strsize) | defined-symbol lookup exists; no two-level/ordinal awareness (bind side handles that) |
| `LC_DYSYMTAB` (0x0b) | **not parsed** | needed for self-check of pointer sections and `_OBJC_CLASS_$_` symbol origin |
| `LC_MAIN` (0x80000028) | parsed by macho.c | our parser records it, does not map it |
| `LC_UNIXTHREAD` (0x05) / `LC_THREAD` (0x04) | parsed by macho.c | our parser records it, does not map it |
| `LC_UUID`, `LC_DATA_IN_CODE`, ... | some ignored | unrecognised commands are info-logged when verbose and listed in KNOWN GAPS; never silently dropped |

### Bind opcode coverage

| opcode | meaning | support |
| --- | --- | --- |
| 0x00 | DONE | terminates normal/weak stream; resets lazy entry (eagerly processes every lazy entry) |
| 0x10 | SET_DYLIB_ORDINAL_IMM | recorded; used for two-level lookup |
| 0x20 | SET_DYLIB_ORDINAL_ULEB | recorded; range-checked |
| 0x30 | SET_DYLIB_SPECIAL_IMM | 0 = self, 0xF = main executable, 0xE = flat fallback, 1..0xD = negative ordinals (unused, info/gap) |
| 0x40 | SET_SYMBOL_TRAILING_FLAGS_IMM | name + weak-import/non-weak-definition flags |
| 0x50 | SET_TYPE_IMM | type 1 pointer and type 2 absolute32 applied; other types error with quoted path+cmd |
| 0x60 | SET_ADDEND_SLEB | applied for pointer binds |
| 0x70 | SET_SEGMENT_AND_OFFSET_ULEB | validated against segments |
| 0x80 | ADD_ADDR_ULEB | applied |
| 0x90 | DO_BIND | applied, ordinal-aware, weak/strong missing reporting |
| 0xA0 | DO_BIND_ADD_ADDR_ULEB | applied; next offset = 8 + uleb |
| 0xB0 | DO_BIND_ADD_ADDR_IMM_SCALED | applied; next offset = 8 + imm*8 |
| 0xC0 | DO_BIND_ULEB_TIMES_SKIPPING_ULEB | applied (count bounded) |
| 0xD0 | THREADED | **not supported**: explicit error with quoted path+cmd (`BIND_OPCODE_THREADED` is arm64e/threaded bind metadata) |

### Rebase opcode coverage

| opcode | meaning | support |
| --- | --- | --- |
| 0x00 | DONE | stops |
| 0x10 | SET_TYPE_IMM | pointer applied; absolute32/rel32 explicit gap error if encountered |
| 0x20 | SET_SEGMENT_AND_OFFSET_ULEB | applied |
| 0x30 | ADD_ADDR_ULEB | applied |
| 0x40 | ADD_ADDR_IMM_SCALED | applied |
| 0x50 | DO_REBASE_IMM_TIMES | applied (counts + writes) |
| 0x60 | DO_REBASE_ULEB_TIMES | applied (count bounded) |
| 0x70 | DO_REBASE_ADD_ADDR_ULEB | applied |
| 0x80 | DO_REBASE_ULEB_TIMES_SKIPPING_ULEB | applied (count bounded) |

### Chained fixups coverage

| item | support |
| --- | --- |
| header imports formats 1, 2, 3; formats 0/4+ | 1/2/3 parsed; others error with quoted path+cmd |
| `DYLD_CHAINED_PTR_64` (1), `_64_OFFSET` (6) | applied; `next` stride 4 bytes; binds via imports table; rebases target 36 bits + high8 (+ image base for offset format) |
| other pointer formats (arm64e 2/3/7/9/12/13) | explicit error with quoted path+cmd; arm64e or x86_64 pointers not claimed |
| `DYLD_CHAINED_PTR_START_NONE`, single starts | supported |
| `DYLD_CHAINED_PTR_START_MULTI` (0x8000) | explicit error with quoted path+cmd |
| symbols_format 0 compressed pool | supported; other formats explicit error |
| self-check | every chain terminated by next==0, all DO_BIND / DO_REBASE opcodes applied, pointer sections (from LC_DYSYMTAB) contain no remaining raw chained words |

## T2 — design (owner signoff requested)

### DB1 — rebase/bind strategy: (c) eager resolution

Load-time eager binding is the recommendation. Every `DO_BIND` (normal,
weak, and every lazy entry) is applied before guest execution starts; no
lazy stub trampoline or guest `dyld_stub_binder` call is needed. Rationale:
the ARM64 engine only knows the main image and shims (no dyld stub helper);
eager binding maps cleanly onto `mb_shim_call` and loaded dylibs. Trade-off:
future version-skewed binaries that rely on lazy symbol resolution at first
call would get all symbols resolved at startup (slower load, earlier missing
symbols). `BIND_OPCODE_THREADED` (0xD0), used by arm64e threaded binds,
is an explicit error and a known gap; not needed for arm64 binaries.

### DB2 — symbol versioning: (a) name-only match

`LC_BUILD_VERSION` (platform, minos, sdk, tools) and `LC_VERSION_MIN_*`
are parsed and stored but not compared against symbol versions. Symbols
match by exact name only (`_OBJC_CLASS_$_`/`_OBJC_METACLASS_$_` names are
reserved and resolved after normal lookup through loaded images; missing
reserved ObjC names are returned as NULL without a missing-symbol error so
the runtime in agent C can supply them). Risk: Darwin versioned aliases such
as `_foo$INODE64` and compatibility symbols (`_foo$UNIX2003`) are separate
names; a dylib that only exports a versioned name where an executable expects
another will show as a missing symbol rather than a semantic mismatch. Future
Foundation version skew may require (b), which is deliberately deferred.

### DB3 — dyld_shared_cache: (b) standalone dylib files only

Dependencies are opened only as standalone Mach-O files. `libSystem.B.dylib`
is satisfied by the shim table (no file read). Any other file whose magic is
not Mach-O/fat (or a path that names the shared cache, e.g. contains
`dyld_shared_cache`) produces an explicit error quoting the path and the
command; no shared-cache extraction is claimed. Rationale: parsing the macOS
shared cache is a separate project; most external test dylibs and framework
builds are standalone files. Risk: real `/usr/lib/libobjc.A.dylib` and
Foundation binaries from a stock macOS may be shared-cache-only, so those
dependencies report the explicit shared-cache error until a future parser.

### Image graph data structure

`mb_dyld_node_t` (heap): stable `mb_image_t *img` (owned for dylibs, borrowed
for main), load/install name, resolved path, kind, weak flag, `slide`, parsed
load-command metadata (`LC_ID_DYLIB`, `LC_RPATH[]`, `LC_BUILD_VERSION`,
`LC_DYLD_INFO`, `LC_SYMTAB`, `LC_DYSYMTAB`, sections), ordinal-indexed
dependency edges, reexport edges, and a topological index. `g_dyld` keeps an
append-only node array (main at index 0), a dependency-first order vector, and
`unhandled` command counts. Segments of every loaded dylib are appended (copied)
to the main image's `img->segs` array so the existing ARM64 engine (`seg_exec`,
`mem_ok`, `mb_addr_in_image`) can execute and read dylib code/data without
changing `arm64.c`; the dylib's original segment entries are marked
`mapped=0` after appending so `mb_macho_close` does not double-unmap.

### Two-level namespace symbol resolution

For a bind with ordinal O in image I: O = 0 → I itself; O = 0xF → main
executable; O = 0xE → flat search across all images (shim table first, then
EVERY image in load order); negative special ordinals are unsupported and
error/log; 1 ≤ O ≤ ndylibs(I) → dependency I->deps[O-1] (weak edge ⇒ missing
file means all its binds resolve NULL). Search that single dependency's
`LC_DYLD_EXPORTS_TRIE` and `LC_SYMTAB` defined symbols, then follow its
`LC_REEXPORT_DYLIB` dependencies depth-first (only for reexports). No
fallback to other images except for ordinal 0 (self): self lookup checks I's
own exports, then its reexports, then the flat space? dyld's self ordinal
looks in the image and its re-exports. `_OBJC_CLASS_$_`/`_OBJC_METACLASS_$_`
not found => reserved (NULL for this stage, no missing error; runtime in C).
Weak imports / weak dylibs missing => 0, counted and debug-logged; strong
missing => collected once in `ctx->missing[]` and reported as one consolidated
`MB_ERR_SYMBOL` error.

### @rpath / @loader_path / @executable_path

Expansion applies to dependency install names and to rpath entries themselves,
left to right. `@loader_path` = directory of the loading image's resolved
path; `@executable_path` = directory of the main executable (or of the caller
of `mb_dyld_dlopen` when no main exists); `@rpath/rest` = try each `LC_RPATH`
entry of the loading image in command order after expanding its directives,
then `rest` relative to it. Bare names: each `DYLD_LIBRARY_PATH` component,
then the name itself. Missing strong dependency is a hard error quoting both
the command (`LC_LOAD_DYLIB` etc.) and the path; weak dependency logs at
debug and continues. Cycles are detected with DFS colours and broken
deterministically (the back edge is kept for lookup, loading order = first
visit) with an info log; no infinite recursion. Resolved canonical paths are
deduplicated and nodes are reused by install name as well.

### Rebase/bind sequencing

DFS loads all images first (discovery order = image order: main 0, dependencies
depth-first in command order). Then a dependency-first topological order is
computed (post-order on the dependency graph; cycles cut via DFS colours, the
cycle's back edge is ignored for ordering only). Every image applies its
rebase stream, then normal binds, weak binds, lazy binds, then chained fixups,
all before the dependent image is linked; the main executable is linked last.
This ensures exported data in a dependency is already slid and its own fixups
are applied before any dependent binds to it. Eager application of every lazy
entry makes the ordering safe without stubs.

### ObjC section readout contract for C

`mb_dyld_objc_sections(handle_or_img, &classlist, &classlist_count,
&selrefs, &selrefs_count, &protolist, &protolist_count, &cstring,
&cstring_count)` accepts NULL (main image) or any `mb_image_t *` handle from
`mb_dyld_dlopen` or `mb_dyld_image_at`. It returns 0 on success or a
negative `MB_ERR_*` on an invalid handle. Missing sections are not errors:
their pointer is NULL and count is 0. For `__DATA,__objc_classlist`,
`__DATA,__objc_selrefs`, `__DATA,__objc_protolist`, the pointer is the
mapped section address and the count is `section.size / sizeof(void *)` (entry
count); pointers inside are runtime (slid) addresses after fixups. For
`__TEXT,__objc_methname`, the pointer is the mapped section address and the
count is `section.size` bytes. Other exposed names: `__objc_cstring` is read
from `__TEXT,__objc_methname`; class list may be in `__DATA_CONST` on newer
linkers, where we look first (we search any segment for the section name).
`mb_dyld_get_section` returns 1 when found (fills data/size), 0 when absent,
and a negative error only for an invalid handle.

### dlopen/dlclose semantics proposal

`mb_dyld_dlopen` accepts only an absolute path (`/...`; `@` forms are left
for the owner to expand), opens, maps, builds a node for any exports, links
its fixups eagerly, and returns the stable `mb_image_t *` handle.
`mb_dyld_dlsym` looks in that image's exports (and reexports); no fallback
to other images. dlclose: **no-op proposal** — the image stays mapped and its
node remains in the graph because other images may already hold pointers into
it, the engine holds `ctx->img` segments that cannot be shrunk safely before
exit, and we have no reference counting for bound target addresses.
Documented for the owner; deferred unload would need per-image reference
counts and GOT-slot tracking.

### Owner decisions requested

DB1: (c) eager. DB2: (a) name-only. DB3: (b) standalone files only.
dlclose: no-op. All four were confirmed by the owner (see top).

## Implementation notes and known gaps (T4-T9)

- `src/dyld.c` includes the five owned modules (unity build). `dyld_map_dylib()`
  maps standalone dylibs itself and slides them when their preferred range is
  free/zero (ld64.lld 21 ignores `-image_base`, so test dylibs come out at base
  0 and exercise the slide path). Slid dylib segments are converted to runtime
  vmaddrs and appended to the main image's segment table for the existing ARM64
  engine; nlist/export addresses add the node slide/run-time base.
- Export tries are parsed with NUL-terminated, arbitrarily long edge substrings
  (the real Mach-O format), matching lld and dyld. Re-export terminals carry an
  ordinal and optional original name.
- Chained fixups accept `DYLD_CHAINED_PTR_64` (1) and `_64_OFFSET` (6),
  imports formats `DYLD_CHAINED_IMPORT` (1), `_ADDEND` (2), `_ADDEND64` (3),
  and special ordinals in both 8-bit (0xFD/FE/FF) and 16-bit (0xFFFD/FE/FF)
  forms. `BIND_OPCODE_THREADED` and multi-start page chains are explicit
  quoted errors.
- LC_DYLD_INFO rebase types 2/3 (TEXT_ABSOLUTE32/TEXT_PCREL32) are explicit
  errors; pointer (1) is applied. Bind types pointer, absolute32 and pcrel32
  are applied. Lazy bind streams are applied eagerly (all entries).
- `LC_LOAD_UPWARD_DYLIB` and `LC_LAZY_LOAD_DYLIB` are parsed and loaded
  eagerly; no plug-in/upward special search semantics are claimed.
  `LC_REEXPORT_DYLIB` symbol forwarding is covered by the agent-b-reexport
  test. `LC_BUILD_VERSION`/`LC_VERSION_MIN_*` are parsed and recorded but not
  compared (DB2 a).
- Shared-cache-only dylibs are not parsed: a missing or non-Mach-O dependency
  is an error quoting the path and load command. `libSystem.B.dylib` is the
  shim table, not a file read; the test-only lld `dyld_stub_binder` input is a
  literal-symbol dylib named `/usr/lib/libSystem.B.dylib`, treated as a shim
  and resolved through a local eager-binding fallback (never called).
- Chained self-check scans non-lazy/lazy/mod-init pointer sections for a set
  bind bit (63) after fixups; chain walks terminate at next==0, and an
  unfixed bind or a raw chained word with bit 63 set is reported. Bits 51..62
  are not used as a post-fixup signal because slid dylibs may live above 2^47.
- `mb_dyld_dlopen` requires an absolute path; dlclose is a no-op (images stay
  mapped and handles remain valid). `mb_dyld_reset()` explicitly frees the
  graph for host tests.
- Verification: branch run is gated on the interpreter because base main has
  the pre-existing PR #6 JIT W^X page fault; the verified-base job at e401b8a
  gates the full 99/32 baseline and the interpreter/JIT differentials.

