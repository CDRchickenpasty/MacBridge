# Agent B ↔ Agent C ObjC loader contract

Agent B (dyld loader) resolves ObjC metadata for every loaded image after
fixups. C owns the runtime registration routine (DC-E5):

```c
int mb_objc_register_image(void *handle_or_img);
```

- Returns `MB_OK` (0), or a negative `MB_ERR_*` for an invalid handle or a
  metadata failure.
- `handle_or_img` is the canonical dyld handle: `NULL` means the main image, or
  an `mb_image_t *` from `mb_dyld_image_at()`, `mb_dyld_main_image()` or
  `mb_dyld_dlopen()`.
- The routine registers that image's `__objc_classlist`, `__objc_protolist`,
  `__objc_catlist`, `__objc_selrefs` and `__objc_methname` with the runtime
  and enqueues its `+load` methods.
- It is idempotent per image: a second call must not duplicate class,
  protocol, category or `+load` entries, and it must be safe after
  `mb_objc_bootstrap()` has already registered the main image.
- It does not execute guest code; the ARM64 engine's hook protocol drives
  `+load`/`+initialize`/`dealloc` after all images are registered.
- Section pointers come from B's `mb_dyld_objc_sections` /
  `mb_dyld_get_section`; list counts are pointer counts and `__objc_methname`
  is a byte count. Missing sections are NULL/0, not errors.

B calls `mb_objc_register_image` after all fixups for every image in
dependency-first order (main last), and after fixups for newly linked dlopen
images. Until C merges DC-E5, B guards the call with `__has_include("mb_objc.h")`
and a weak fallback; the call site is marked
`/* weak fallback marker: agent-c mb_objc_register_image */`. Existing `mb_dyld.h` exports
are unchanged; B does not add a public `mb_dyld_register_objc_image` unless
needed. D can consume dylib ObjC classes through C's runtime once this
registration path is active.
