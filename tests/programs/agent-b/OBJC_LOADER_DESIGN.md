# Agent B follow-up — ObjC loader resolution + chained fixups gaps

Branch: `feat/agent-b-objc-loader` off main `045fc0d`. Scope: ObjC metadata
registration across all loaded images and the remaining chained-fixups gaps.
Owner signoff on DB-E1..DB-E4 is required before T4-T5 (hard stop); this
document records T1 inventory, T2 design and T3 contract.

## T1 inventory

### Where B loads images (`src/dyld.c`)

- `dyld_load_node()` opens, parses, maps, appends each dependency to the main
  image's segment table and recurses through `dyld_load_deps()`.
- `dyld_link_pending()` builds the dependency-first `g_dyld.order[]` (main last),
  applies `dyld_link_node_fixups()` (rebase, normal/weak/lazy bind, chained
  fixups, self-check) to each node, then applies collected weak binds.
- `mb_dyld_dlopen()` loads a root, calls `dyld_link_pending()` for the new
  subgraph and returns the node image; repeated dlopen of a linked path returns
  the same image without re-linking.
- `mb_link_image()` is called from `src/main.c`; after it returns, main.c calls
  C's `mb_objc_bootstrap(&image)` (main image only), then
  `mb_objc_image_has_classes(&image)` and AppKit bridge install. There is no
  ObjC registration of LC_LOAD_* / dlopen images today.
- `dyld_link_node_fixups()` is the natural post-fixup hook; `dyld_link_pending()`
  is the all-images-collected point; dlopen needs the same hook for newly
  linked nodes only.

### What C's runtime expects (`src/objc_class_register.c`, `objc_internal.h`)

- `mb_objc_objc_sections(img, ...)` adapts `mb_dyld_objc_sections` and only
  returns classlist/selrefs/protolist/cstring; `mb_objc_find_macho_section(img,
  seg, sect, ...)` adapts `mb_dyld_get_section`, so `__objc_catlist` is already
  readable through the generic contract.
- `mb_objc_install_class_registration(img)` reads classlist for that image,
  registers class info and calls `mb_objc_selreg_rewrite_selrefs(img)`.
- `mb_objc_attach_categories()` and `mb_objc_collect_loads()` hard-code
  `mb_objc_bootstrap_image()` (the main image) and read only its
  `__objc_catlist` / `__objc_classlist`. `mb_objc_collect_loads()` orders
  classes by superclass depth then name, and `mb_objc_try_hook()` queues
  `+load`/`+initialize`/`dealloc` for the ARM64 engine hook protocol.
- `mb_objc_bootstrap(img)` currently does: runtime init → selref rewrite →
  install class registration → attach categories → collect loads. It is called
  once for the main image from main.c (and app_bundle.c); dylib metadata is
  never registered.
- C's per-image API `mb_objc_register_image(void *handle_or_img)` is not present
  on main `045fc0d` (C prompt DC-E5). The call must therefore be weak/guarded
  until C lands it; C's bootstrap remains for the main image and must be
  idempotent with any B-side main registration.

### ObjC metadata in dylibs

- `__objc_classlist` (pointers to class objects), `__objc_protolist`,
  `__objc_catlist` (categories targeting classes in main or another dylib),
  `__objc_selrefs` and `__DATA,__objc_classrefs` (selref rewrite), and the
  `__TEXT,__objc_methname` cstring pool. All are obtainable now via
  `mb_dyld_objc_sections`/`mb_dyld_get_section` for any `mb_image_t *`.
- Pointers inside these sections are fixed by B's rebase/bind/chained-fixup
  passes before registration; `mb_dyld_get_section` returns mapped runtime
  addresses after slides.
- `_OBJC_CLASS_$_*` / `_OBJC_METACLASS_$_*` names resolve through the ObjC
  runtime lookup path (`mb_objc_lookup_symbol`); B's symbol resolver already
  treats missing reserved names as NULL rather than errors.

### Fixups gaps in `src/dyld_bind.c` / `src/dyld_rebase.c`

- `DYLD_CHAINED_PTR_START_MULTI` (0x8000) is currently an explicit error:
  `... multi-start chain (page_start 0x%x) unsupported`.
- Pointer formats currently accepted are 1 and 6 only (`ptr_format != 1 && != 6`
  is an error). MachO.h defines `DYLD_CHAINED_PTR_ARM64E=1`, `PTR_64=2`,
  `PTR_64_OFFSET=6`, plus 32-bit/arm64e/kernel variants. The existing tests
  and gen-fixtures use format 1 as the legacy PTR_64 layout; format 6 is
  PTR_64_OFFSET. Actual PTR_64 is 2 and must be added.
- `symbols_format != 0` is an explicit error; MachO.h defines 0 uncompressed
  and 1 zlib compressed.
- `BIND_OPCODE_THREADED` (0xd0) is an explicit error; LC_DYLD_INFO rebase
  types 2/3 are explicit errors (DB-E3 says keep).
- `max_valid_pointer`, `chainStride` (4 for PTR_64 formats, 8 for arm64e) and
  `DYLD_CHAINED_PTR_START_LAST` (0x8000 on the final multi-start entry) are
  the relevant multi-start format details.

## T2 design — DB-E1..DB-E4 proposals (owner signoff required)

### DB-E1 ObjC image registration order — propose (b)

Collect all images, complete every image's fixups, then register every image
in dependency-first `g_dyld.order[]` (dependencies before main), then let C's
runtime queue/execute `+load`. Rationale: this matches dyld ordering and keeps
all ObjC section pointers valid before any C metadata parser reads them; `+load`
runs only after all metadata is registered, and C's existing superclass-depth
sort applies within the queued set. `+load` execution itself stays in C/runtime
(the engine hook protocol); B does not execute guest code during linking.
Idempotency: `mb_objc_register_image` must be safe to call twice per image;
B calls it once per image after linking and again only for newly linked dlopen
nodes. Main is registered by B at the end of `mb_link_image`; main.c's later
`mb_objc_bootstrap(&image)` must tolerate the already-registered main and not
duplicate `+load` (C contract). dlopen repeated returns the existing image and
does not re-register; a new dlopen registers its new dependency-first subgraph.
Errors from `mb_objc_register_image` are reported with the image path and
returned as the loader error (no silent success).

### DB-E2 Chained fixups scope — propose (a)

Implement multi-start page chains (0x8000), `DYLD_CHAINED_PTR_64` (/2),
`DYLD_CHAINED_PTR_64_OFFSET` (/6) and keep 1 as the legacy PTR_64 layout alias
used by existing fixtures; imports formats 1/2/3; `symbols_format` 0 and 1
(zlib; self-contained inflate in owned code). Explicit errors quoting image
path + `LC_DYLD_CHAINED_FIXUPS` for arm64e/32-bit/auth pointer formats (3, 4,
5, 7, 8, 9, 10, 11, 12), unknown import/symbol formats and malformed
multi-start lists. Chain stride remains 4 for PTR_64 formats and 8 for arm64e;
only formats actually supported are claimed.

### DB-E3 LC_DYLD_INFO rebase types 2/3 and BIND_OPCODE_THREADED — propose keep errors

Keep explicit quoted errors for rebase types 2/3 and `BIND_OPCODE_THREADED`
(arm64e deferred). No new arm64e/threaded claims in this follow-up.

### DB-E4 Lazy binding / version compare / shared cache — propose keep deferred

Keep eager binding (no lazy stub work), name-only version matching, and
standalone-dylib loading (shared-cache paths still explicit quoted errors).
No feature scope expansion beyond DB-E1/DB-E2.

### Per-image registration sequence

1. `dyld_load_node()` loads/maps all dependencies (cycles reused) as today.
2. `dyld_link_pending()` topo-orders all nodes and calls
   `dyld_link_node_fixups()` for each unlinked node.
3. After the fixup loop (and weak bind application), call
   `dyld_register_objc_images(order)` for all nodes in dependency-first order;
   skip nothing (main last). If C API is unavailable, the weak fallback returns
   success and records `/* weak fallback marker: agent-c mb_objc_register_image */`.
4. `mb_dyld_dlopen()` runs the same sequence for its newly linked subgraph,
   registering only nodes not previously registered (track a node flag) or
   calling the idempotent C API again; repeated dlopen of an already-linked
   image registers nothing.
5. Return/fail with the first C registration error, quoting the image path.

### +load ordering and idempotency

C's runtime queues `+load` methods; B's registration order is dependency-first
with main last so C's collection order is deterministic (dylibs before main,
superclass depth within an image). B never executes guest `+load` code during
linking; the ARM64 engine hook protocol in C runs them. Re-registration of an
image must not duplicate class/protocol/category entries or `+load` queue
entries; C's `mb_objc_register_image` owns the per-image seen set (or B tracks
`objc_registered` on the node as a first guard). dlopen after main registers
the new image and its dependencies; main is not re-registered.

## T3 published contract — C's `mb_objc_register_image`

Coordination note for agent C (DC-E5); no shared file edits:

```c
/* C exposes, returns MB_OK (0) or a negative MB_ERR_* code.
 * handle_or_img: NULL means the main image, or any mb_image_t * handle from
 * mb_dyld_image_at()/mb_dyld_main_image()/mb_dyld_dlopen() (canonical ABI).
 * Registers that image's __objc_classlist, __objc_protolist,
 * __objc_catlist, __objc_selrefs and __objc_methname with the runtime and
 * enqueues its +load methods. Idempotent per image: a second call must not
 * duplicate classes, categories, protocols or +load entries, and must be safe
 * after mb_objc_bootstrap() has already registered the main image. Does not
 * execute guest code. Invalid handle returns a negative MB_ERR_*. */
int mb_objc_register_image(void *handle_or_img);
```

B calls this after all fixups for each image in dependency-first order
(main last), and after fixups for newly linked dlopen images. Until C lands
it, B uses a weak fallback guarded by `__has_include("mb_objc.h")` and marks
the call site `/* weak fallback marker: agent-c mb_objc_register_image */`; when the header
is absent the call is compiled out with the same marker. Existing
`mb_dyld.h` API remains stable; no new B export is required.
