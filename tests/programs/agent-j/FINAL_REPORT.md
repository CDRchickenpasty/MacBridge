# Agent J — Wave 4 guest heap allocator: design, registration and report

Branch: `feat/agent-j-wave4-guest-heap` (off `main` `4bae21b`, tested in the
`MacBridge 5` clone of the project).
Owned files: `src/guest_heap.c`, `src/mb_guest_heap.h`,
`tests/programs/agent-j/*` (this report, `agent_j_test.h`,
`agent_j_heap_test.c`, `agent-j-malloc-shim.c`, `agent-j-memok-heap.c`,
`run-agent-j.sh`, `apply_registration.py`).
No A/B/C/D/E/F/G/H/I file is edited on the branch; shared edits are requests
in `tests/programs/agent-j/apply_registration.py` only.

Status: **allocator, libc malloc shims registration and J tests implemented;
registration script written against `main` `4bae21b`.**  The branch was not
built or executed in this chat (no shell/toolchain is attached to the
session); the verification commands and expected counts are in section 8.
Until agent C's follow-up switches `mb_objc_guest_alloc`, C/H/D/E/I buffers
still live in the old bump arena inside the guest stack window (section 6).

---

## 1. Scope decisions (DJ4.1–DJ4.4, signoff before T4)

| Decision | Chosen option | Rationale |
| --- | --- | --- |
| DJ4.1 allocator design | **(a) size-class free lists over mmap'd chunks** | 16-byte alignment, exact-class reuse for <= 4096-byte blocks, dedicated page-rounded chunks for larger/over-aligned requests, a process-local pthread mutex, bounded metadata (no per-allocation header outside the chunk). Host malloc cannot be exposed safely into the guest address checks and dlmalloc is unnecessary. |
| DJ4.2 mem_ok integration | **(a) `mb_guest_heap_contains(addr, len)` hook called by `mem_ok`** | `apply_registration.py` adds the weak hook to `src/arm64.c` `mem_ok()` after the image-segment and stack-window tests; it accepts the heap's mmap chunks on the main image, worker fake images and nested ObjC-call fake images whose segment arrays were copied before the chunk existed. No image segment is added by J, so `mb_macho_close()` never unmaps heap chunks. |
| DJ4.3 malloc symbol exposure | **shim table entries** (request through `apply_registration.py`, not a direct `shims.c` edit) | `src/shims.c` already registers `_malloc`, `_calloc`, `_realloc`, `_free`, `_posix_memalign` in `g_shims`; the request changes those five function bodies to call the guest heap, leaving `g_shims` symbol names unchanged. `strdup`/host pointers keep the host fallback. |
| DJ4.4 switch C/H allocations | **follow-up, not this wave** | C's `mb_objc_guest_alloc`/`mb_objc_free_raw` and H's NSMutableString growth are in C/H-owned files. Exact patches are quoted in section 6; switching them here would edit C/H files on J's branch. |

No signoff objections were supplied with the brief; T4 proceeded with DJ4.2 (a)
and the 256 KiB chunk / 1 GiB request / no-unmap limits are documented in
COMPATIBILITY.md by the registration request.

---

## 2. T1 inventory — every existing guest-arena allocation site

The old producer is `mb_objc_guest_alloc(size_t)` in `src/objc_runtime.c:554`
(declared `src/objc_internal.h:251`, guest-pointer predicate
`mb_objc_guest_ptr` at `src/objc_runtime.c:581`).  It carves zeroed blocks
from a bump pointer at the bottom of the guest stack window
(`g_arena_heap`/`g_arena_limit`, `src/objc_runtime.c:367`), with no free.
`shim_guest_alloc` does not exist in this tree; every caller is
`mb_objc_guest_alloc`.  There are 39 call sites in 21 source files:

| Owner | File:line | Function / use |
| --- | --- | --- |
| C | `src/objc_runtime.c:406` | `mb_objc_alloc_raw()`: every ObjC object allocation (`MB_OBJ_HDR + instanceSize + extra`); `mb_objc_free_raw()` (`:455-470`) skips `in_stack`/`in_arena` then host-`free`s, so arena objects are never reclaimed |
| C | `src/objc_runtime.c:554` | `mb_objc_guest_alloc()` itself (the bump arena producer) |
| C | `src/objc_runtime.c:581` | `mb_objc_guest_ptr()`: range test used by `shim_free` and `mb_objc_free_raw` |
| C | `src/objc_properties.c:168` | `class_copyPropertyList()` guest array (comment `:166-167` says guest code frees it; `shim_free` skips it) |
| C | `src/objc_properties.c:856` | `mb_objc_prop_struct_get()`: 16-byte guest return slot trampoline |
| C | `src/objc_blocks.c:160` | `_Block_object_assign()` byref copy (`mb_byref_hdr_t`) |
| C | `src/objc_fastenum.c:47` | `mb_fe_mutations_word()` mutation word |
| C | `src/objc_fastenum.c:67`, `:92` | `mb_fe_array_batch()` / `mb_fe_dict_batch()` guest item batches (16 objects) |
| E | `src/libdispatch/dispatch.c:300` | `dq_prime_arena()` one 32-byte guest object (primes the arena before worker callbacks) |
| H | `src/foundation/nsstring.c:46` | `mb_nsstring_new_owned()`: `len + 1` byte immutable string buffer |
| H | `src/foundation/ns_mutable_string.c:41` | `mb_mstr_new_cap()`: initial buffer (`16..1 MiB`) |
| H | `src/foundation/ns_mutable_string.c:60` | `mb_mstr_reserve()`: growth buffer; old buffer is left behind (comment `:8-9`) |
| H | `src/foundation/ns_keyed_archiver.c:1013` | `enc_state_of()`: `enc_state_t` archive state |
| H | `src/foundation/ns_keyed_unarchiver.c:79` | `dec_state_of()`: `dec_state_t` decoder state |
| H | `src/foundation/ns_keyed_unarchiver.c:684` | `NSKeyedUnarchiver_decodeObjectForKey:`-style data key buffer |
| H | `src/foundation/ns_keyed_unarchiver.c:971`, `:1004` | top-level/free-top `dec_state_t` allocations |
| H | `src/foundation/ns_keyed_unarchiver.c:1015-1016` | `keys`/`objs` guest arrays for the top-level keyed unarchive |
| H | `src/foundation/ns_value.c:199`, `:204`, `:225`, `:229`, `:246`, `:250`, `:271`, `:275` | NSValue: type string + bytes buffers for `valueWithBytes:`, pointer, `NSRange` factories |
| H | `src/foundation/nsdata.c:55` | `dataWithBytes:` buffer |
| H | `src/foundation/ns_regex.c:146` | regex pattern guest copy |
| H | `src/foundation/ns_url.c:37` | `url_dup_guest()` URL/path copy |
| H | `src/foundation/ns_url_session.c:97` | `http_dup_guest()` HTTP header/URL copy |
| H | `src/foundation/ns_index_set.c:122` | `NSIndexSet` range array |
| H | `src/foundation/ns_date_formatter.c:133` | date format pattern copy |
| H | `src/foundation/ns_locale.c:80` | locale identifier copy |
| H | `src/foundation/ns_timezone.c:99` | timezone name copy |
| H | `src/foundation/ns_process_info.c:132` | process arguments/environment string block |
| H docs | `src/mb_foundation_io.h:22-23`, `src/mb_keyed_archiver.h:43` | contract comments: guest-visible buffers come from `mb_objc_guest_alloc` |
| D | `src/appkit/*`, `src/app_bundle.c`, `src/cg/*` | no direct `mb_objc_guest_alloc` calls; D uses host `calloc`/`malloc` for its objects (via the ObjC bridge it reaches C's allocator only through `objc_alloc_raw`, already listed above) |
| E | `src/libdispatch/dispatch.c:45` | `extern void *mb_objc_guest_alloc(size_t n);` declaration (only use is `dq_prime_arena`; `mb_dq_job`/queue objects are host `calloc`) |

The guest stack window is created by `mb_build_stack()` in `src/macho.c:588`
(`size_t total = 16384` at `:591`, bounds stored at `:635-636`), and
`mem_ok()` (`src/arm64.c:79-85`) accepted only image segments plus that
window.  The arena starts at `lo + 0x400` and ends at `hi - 0x1000`
(`src/objc_runtime.c:558-566`).

---

## 3. T2 — allocator implementation (`src/guest_heap.c`, `src/mb_guest_heap.h`)

Public API (see `src/mb_guest_heap.h` for the full contract):

```c
void *mb_guest_alloc(size_t size);
void *mb_guest_calloc(size_t count, size_t size);
void *mb_guest_realloc(void *ptr, size_t size);
void mb_guest_free(void *ptr);
int   mb_guest_posix_memalign(void **memptr, size_t alignment, size_t size);
size_t mb_guest_heap_usable_size(const void *ptr);
void  mb_guest_heap_stats(mb_guest_heap_stats_t *out);
int   mb_guest_heap_contains(const void *ptr, size_t len);
void  mb_guest_heap_report(void);
```

- Every block starts with a 64-byte `mb_gh_hdr_t` immediately before the
  payload: `magic` (`MBGHLIVE`/`MBGHFREE`), `block`, `payload`, `cap`, `req`,
  free-list `next`, `cls`, `flags`.  Payload is 16-byte aligned; `cap` is a
  multiple of 16.  `req` is the requested byte count used for
  `in_use_bytes`; `cap` is the usable payload size.
- 40 size classes (`MB_GH_NCLASSES = 40`): 16..256 in 16-byte steps
  (classes 0–15), 320..1024 in 64-byte steps (classes 16–27), 1280..4096 in
  256-byte steps (classes 28–39).  Class blocks are carved from 256 KiB
  `mmap` chunks (`MB_GH_CHUNK_SIZE`) and freed to the per-class free list.
- Requests > 4096 bytes and `posix_memalign` alignments > 16 get a dedicated
  page-rounded `mmap` chunk; freed dedicated blocks go to one large free list
  and are reused for any later large request that fits `cap` (and, for an
  over-aligned request, whose payload is aligned enough).  Repeated large
  alloc/free therefore stops growing the chunk count.
- `mb_guest_free(NULL)` and foreign pointers are no-ops; a second free of a
  live header (magic `MBGHFREE`, matching payload/block) bumps
  `double_frees`; `mb_guest_free` on a live block updates `in_use_bytes`,
  `frees`, marks `magic = MBGHFREE` and pushes the header on its class or
  large list.
- `mb_guest_realloc`: `NULL` -> `mb_guest_alloc`; `size == 0` -> free + NULL;
  if the new rounded capacity fits `h->cap` it updates `h->req` and returns
  the same pointer; otherwise it allocates a new block, copies
  `min(old req, new size)` bytes, frees the old block and returns the new
  one.  A pointer outside the heap gets a fresh block without copying
  (documented).
- `mb_guest_calloc` checks `count != 0 && size > SIZE_MAX / count` and zeroes
  `count * size` bytes.
- `mb_guest_posix_memalign` rejects NULL `memptr`, non-power-of-two
  alignments and alignments smaller than `sizeof(void *)` with `EINVAL`;
  returns `ENOMEM` when out of memory or above the 1 GiB per-request cap.
- `mb_guest_heap_stats` returns `in_use_bytes`, `chunk_bytes`, `chunks`,
  `allocs`, `frees`, `reallocs`, `peak_in_use_bytes`, `double_frees` under
  the allocator mutex.
- `mb_guest_heap_contains(p, len)` accepts `[p, p + len)` when it lies wholly
  in one mapped chunk (`len == 0` checks only that `p` is inside a chunk);
  overflow/range crossing returns 0.  It is the hook for `mem_ok()` and for
  the libc free/realloc routing.
- An `atexit` handler prints
  `guest-heap: in_use_bytes=... chunks=... chunk_bytes=... allocs=...
  frees=... reallocs=... peak_in_use_bytes=... double_frees=...` to stderr
  when `MB_GUEST_HEAP_REPORT` is set and not `0` (used by the leak check).

Limits (honest): one pthread mutex; chunks are never unmapped or shrunk
before process exit; class blocks only reuse their own class; one request <=
1 GiB; a pointer outside the heap passed to `mb_guest_realloc` loses its old
bytes; an unknown pointer passed to `mb_guest_free` is ignored.  The heap
is only accepted by `mem_ok()` once the arm64.c registration hook is applied
(section 5).

---

## 4. T3 — libc malloc shim registration

The request in `apply_registration.py` edits only these five function bodies
in `src/shims.c` (the `g_shims` names stay `_malloc`, `_calloc`, `_realloc`,
`_free`, `_posix_memalign`):

- `shim_malloc(n)` -> `mb_guest_alloc(n)`;
- `shim_calloc(a, b)` -> `mb_guest_calloc(a, b)`;
- `shim_realloc(p, n)` -> NULL allocates; heap pointer ->
  `mb_guest_realloc`; old ObjC arena pointer -> fresh `mb_guest_alloc` (no
  size recorded); other host pointer -> host `realloc`;
- `shim_free(p)` -> NULL returns; heap pointer -> `mb_guest_free`; old ObjC
  arena pointer (`mb_objc_guest_ptr`) -> skip as before; other host pointer
  -> host `free`;
- `shim_posix_memalign(p, align, n)` -> `mb_guest_posix_memalign`.

It also adds `#include "mb_guest_heap.h"` and adds
`"$HERE/src/guest_heap.c"` to the mb-loader gcc line and to the two
host-test gcc lines that also compile `src/shims.c` (the ObjC bridge host
check and agent D's IMP-returns host test).

---

## 5. T4 — `mem_ok` acceptance path

`apply_registration.py` inserts the weak hook after the stack-window test in
`src/arm64.c` `mem_ok()`:

```c
extern int mb_guest_heap_contains(const void *ptr, size_t len)
    __attribute__((weak));
if (mb_guest_heap_contains &&
    mb_guest_heap_contains((const void *)(uintptr_t)addr, len))
    return 1;
```

The weak hook covers the main image, agent A worker fake images and agent C
nested guest-call fake images whose segment arrays were copied before a heap
chunk existed; it keeps trees without `src/guest_heap.c` linking
(`__attribute__((weak))`, same pattern as `mb_shim_enter` at
`src/arm64.c:609`).  Every engine path that checks guest readable memory uses
this `mem_ok()`: interpreter loads/stores (`load_bytes`/`store_bytes`), the
PC check, syscall buffers, `mb_shim_abi_guest_readable()` (used by A's
by-value CG/CT adapters) and `stat_to_guest`.

The hook is placed after the image and stack-window checks so normal
image/stack loads do not take the heap mutex.  Registration is idempotent by
the marker `mb_guest_heap_contains((const void *)(uintptr_t)addr, len)`.  J
does not append image segments, so `mb_macho_close()` does not unmap the
heap chunks at exit (the allocator owns its mmap chunks for the process
lifetime).

---

## 6. T5 — switching C/H allocations (documented follow-ups, exact lines)

These files belong to C/H; they are **not** edited on this branch and not
patched by `apply_registration.py`.  They remain on the old bump arena
(`mb_objc_guest_alloc`) until the follow-ups land.

### 6.1 Agent C — `src/objc_runtime.c` `mb_objc_guest_alloc` (lines 551-579)

Current code (quoted):

```c
/* Guest-visible bump arena at the bottom of the guest stack. The interpreter's
 * mem_ok only accepts image and stack addresses, so C strings and NSData
 * bytes returned to guest code must live here rather than in host malloc. */
void *mb_objc_guest_alloc(size_t n) {
    n = (n + 15) & ~(size_t)15;
    if (!n) n = 16;
    mb_objc_lock();
    if (!g_arena_heap) {
        uint64_t lo = 0, hi = 0;
        mb_stack_bounds(&lo, &hi);
        ...
    }
    ...
    mb_objc_unlock();
    ...
    return calloc(1, n);
}
```

Follow-up: `#include "mb_guest_heap.h"` in `src/objc_runtime.c` (or
`objc_internal.h`) and replace the whole body with:

```c
void *mb_objc_guest_alloc(size_t n) {
    return mb_guest_alloc(n);
}
```

**Important lock note:** call `mb_guest_alloc` *without* holding
`mb_objc_lock()`.  `mb_objc_lock()` wraps a non-recursive
`pthread_mutex_init(&p->lock, NULL)` (`src/thread.c:660`), and the heap
takes its own allocator mutex inside `mb_guest_alloc`; dropping the
`mb_objc_lock()`/`mb_objc_unlock()` calls in the replacement keeps the lock
order heap-only and avoids holding the ObjC runtime lock across a guest
allocation (no J code takes `mb_objc_lock()`).  After this switch the state
at `src/objc_runtime.c:364-367` (`g_arena_heap`, `g_arena_limit`,
`g_arena_lo`, `g_arena_hi`) becomes unused and should be removed (or kept
only behind a compatibility alias).

### 6.2 Agent C — `mb_objc_free_raw` and `mb_objc_guest_ptr`

Current `mb_objc_free_raw` (lines 463-470):

```c
uint64_t lo = 0, hi = 0;
mb_stack_bounds(&lo, &hi);
int in_stack = lo && (uintptr_t)raw >= lo && (uintptr_t)raw < hi;
int in_arena = g_arena_lo && (uintptr_t)raw >= g_arena_lo &&
               (uintptr_t)raw < g_arena_hi;
if (!in_stack && !in_arena)
    free(raw);
```

After switching `mb_objc_guest_alloc`, replace those lines with:

```c
mb_guest_free(raw);
```

(`raw = obj - MB_OBJ_HDR` is the exact pointer returned by
`mb_objc_guest_alloc`, so `mb_guest_free(raw)` is the matching free; host
objects allocated by other C paths still use their own host `free`.)

Current `mb_objc_guest_ptr` (lines 581-584):

```c
int mb_objc_guest_ptr(const void *p) {
    uintptr_t a = (uintptr_t)p;
    return g_arena_lo && a >= g_arena_lo && a < g_arena_hi;
}
```

Replace with:

```c
int mb_objc_guest_ptr(const void *p) {
    return mb_guest_heap_contains(p, 1);
}
```

`shim_free` in `src/shims.c` now checks `mb_guest_heap_contains(p, 1)` first
and then `mb_objc_guest_ptr(p)`, so the order keeps working both before and
after C's switch; old-arena pointers are skipped (now reclaimed only if C
also frees old arena buffers explicitly) and new-heap pointers are freed by
`mb_guest_free`.

Callers that automatically move to the heap when C switches (no caller file
edits): all rows in the T1 inventory owned by C, H and E that call
`mb_objc_guest_alloc` directly (`objc_properties.c:168,856`,
`objc_blocks.c:160`, `objc_fastenum.c:47,67,92`, `libdispatch/dispatch.c:300`,
all `src/foundation/*.c` sites, and `mb_objc_alloc_raw` at
`objc_runtime.c:406`).  `mb_objc_prop_struct_get` (`objc_properties.c:852-861`)
allocates a fresh 16-byte slot per call for the guest return trampoline;
after the switch those slots are heap blocks that nothing frees (one block
per struct-property getter call), so C should either keep it on a static
16-byte slot or accept the growth as a follow-up item.

### 6.3 Agent H — NSMutableString growth

Current comments and calls in `src/foundation/ns_mutable_string.c`:

- lines 6-9: `Buffers live in the guest stack arena (bump allocated; the
  arena lives for the process, so replacing a buffer leaves the old one in
  place).`
- line 41 (`mb_mstr_new_cap`): `char *buf = (char *)mb_objc_guest_alloc(cap);`
- lines 51-67 (`mb_mstr_reserve`): computes `need`, doubles `cap` up to
  `1u << 20`, then line 60:
  `char *nb = (char *)mb_objc_guest_alloc(cap);` copies
  `s->length` bytes and line 64-65 updates `s->utf8 = nb; s->cap = ...;`
  without freeing the old buffer.

After C's 6.1 switch, H's growth loop automatically allocates from the
guest heap, but each growth still leaves the old buffer alive.  H follow-up
in `mb_mstr_reserve` (exact lines 60-65): save the old pointer before the
assignment, then free it after copying:

```c
char *old = s->utf8;
char *nb = (char *)mb_objc_guest_alloc(cap);
if (!nb) return -1;
if (old && s->length) memcpy(nb, old, s->length);
nb[s->length] = '\0';
s->utf8 = nb;
s->cap = (uint32_t)cap;
mb_guest_free(old);   /* no-op for pointers outside the guest heap */
```

`mb_guest_free(old)` is safe both before and after C's switch (unknown
old-arena pointers are ignored).  The `mb_mstr_new_cap` initial buffer (line
41) and the immutable string buffer `mb_nsstring_new_owned` (`nsstring.c:46`)
are still only freed when the string is destroyed, and today's
`mb_nsstring_cleanup` (`nsstring.c:71-86`) only clears the pointer; H/C can
add `mb_guest_free` there in the same follow-up so repeated
`stringWithFormat:`/`appendString:` loops do not grow chunks indefinitely.
The dedicated guest test for an append loop without arena growth is pending
these two switches (`agent-j-objc-strings`, not claimed yet).

---

## 7. T6 — tests

All J test files live under `tests/programs/agent-j/`.

- **Host unit test** `agent_j_heap_test.c` (linked with `src/guest_heap.c`):
  - `agent-j-heap-stress`: 10,000 allocations of 16..2048 bytes, contents
    checked, even half freed and the same classes reallocated (5,000 more),
    verifying no new chunk is created (`second.chunks <= mid.chunks`),
    surviving and reused contents, `in_use_bytes` back to the baseline,
    `allocs - frees` balance, peak >= 4 MiB, chunk growth <= 128, no double
    frees.
  - `agent-j-heap-alignment`: 0..64-byte allocations all 16-byte aligned and
    usable-sized; `posix_memalign` at 8/16/32/64/256/4096 with sizes
    1/15/16/17/100; invalid 0/3/12/4 alignments and NULL memptr return
    `EINVAL`; all freed and `in_use_bytes` restored.
  - `agent-j-heap-realloc`: grow 32 -> 4096 and shrink -> 16 preserve bytes,
    `realloc(NULL, n)`, `realloc(p, 0)`, `calloc` zeroing and multiplication
    overflow, 200 iterations of 64 KiB alloc (odd ones grown to 128 KiB)
    with chunk growth <= 8 and no leak.
  - `agent-j-heap-stats`: `in_use_bytes`/`allocs`/`frees` deltas, `contains`
    on a live pointer / length 0 / huge length / NULL / string literal /
    stack address, usable size, double free counted without double
    accounting, NULL free, usable size 0 after free.
  - `agent-j-heap-leak-stats`: `in_use_bytes == 0` after every test.
- **Guest test** `agent-j-malloc-shim.c` (manifest `agent-j-malloc-shim O2`):
  1,024 calls to `_malloc` (16..256 bytes), alignment and contents, free odd
  half and reallocate through `_malloc`, `_realloc` grow/shrink bytes,
  `_calloc` zeroing, `_posix_memalign(64)` alignment, bad `_posix_memalign`
  rejection, all freed; prints `OK agent-j-malloc-shim`.
- **Guest test** `agent-j-memok-heap.c` (manifest `agent-j-memok-heap O2`):
  eight 300 KiB `_malloc` blocks (each larger than the ~16 KiB guest stack
  window and in its own chunk), every 4 KiB page's first/last byte written
  and read under `mem_ok`, `_realloc` to 512 KiB with old page-edge
  contents checked, a 2048-byte size-class block written/read, everything
  freed; prints `OK agent-j-memok-heap`.
- **Leak check**: `run-agent-j.sh` reruns both guest tests with
  `MB_GUEST_HEAP_REPORT=1 MB_JIT=0` and requires
  `guest-heap: in_use_bytes=0 chunks=...` in the captured stderr.
- Both guest tests run under interpreter (`MB_JIT=0`) and JIT (`MB_JIT=1`)
  with identical output and marker (`RESULT guest ... eq=yes marker=yes`).
- `run-agent-j.sh` emits `RESULT` lines; `apply_registration.py` parses them
  in the `tests/run.sh` hook exactly like the agent C/E/H hooks.

---

## 8. T7 — registration script, expected counts and verification

Run on `main` `4bae21b` (or the coordinator's integrated tree):

```bash
python3 tests/programs/agent-j/apply_registration.py --check .
python3 tests/programs/agent-j/apply_registration.py .
python3 tests/programs/agent-j/apply_registration.py --check .   # all already applied
python3 tests/programs/agent-j/apply_registration.py .            # no patched lines
make clean && make
make test
```

Registration edits (all anchored, idempotent, --check capable):

1. `Makefile`: `src/guest_heap.c` inserted in the unique `SRCS :=` line before
   `src/main.c`; `$(wildcard src/mb_*.h)` already covers `src/mb_guest_heap.h`.
2. `tests/run.sh`: `"$HERE/src/guest_heap.c"` added to the mb-loader build
   line and to the two host-test gcc lines that compile `src/shims.c` (ObjC
   bridge host check and agent D IMP-returns host test); the agent J hook is
   inserted before the final summary.
3. `tests/programs.manifest`: `agent-j-malloc-shim O2` and
   `agent-j-memok-heap O2` under an Agent J header.
4. `scripts/build-clang-programs.sh`: agent-j source fallback after the
   agent-i fallback, and `-fno-vectorize -fno-slp-vectorize` for agent-j
   sources (scalar byte loops only on the shared arm64 engine, like
   agent-f).
5. `src/shims.c`: include; `shim_malloc`/`shim_calloc`/`shim_realloc`/
   `shim_free`/`shim_posix_memalign` bodies routed through the heap.
6. `src/arm64.c`: weak `mb_guest_heap_contains()` hook in `mem_ok()`.
7. `COMPATIBILITY.md`: appended "Guest heap (agent J Wave 4)" section with
   memory limits; `CHANGELOG.md`: 0.3.6 entry inserted before
   `## 0.3.5 (in development)`.

Counts (on `main` `4bae21b` baseline **421 passed / 159 comparisons / 0
failed / 0 skipped**):

| Contribution | Checks | Comparisons |
| --- | ---: | ---: |
| `run-agent-j.sh` host RESULT lines (stress, alignment, realloc, stats, leak-stats) | 5 | 0 |
| `run-agent-j.sh` guest hook (2 tests x (PASS + JIT differential)) | 4 | 2 |
| `run-agent-j.sh` leak check RESULT | 1 | 0 |
| manifest loop (`run_output` + `run_diff` for 2 O2 programs) | 4 | 2 |
| **N_J / M_J total** | **14** | **4** |

Expected after applying the registration on a tree with clang/ld64.lld:
**435 passed / 0 failed / 0 skipped, 163 PASS "JIT differential" lines**
(421+14 / 159+4).  Without clang (host-only job) J still contributes 5 host
+ 1 leak checks and the hook's guest lines are skipped, so CI's clang-arm64
job is the full 435/163 gate.

**Shared `ci.yml` note:** `.github/workflows/ci.yml` line 127 currently
checks `test "$(grep -c 'PASS.*JIT differential' clang-program-tests.log)"
-eq 159` and line 126 checks `$2 >= 421`.  Once J's registration adds 4
differential lines, the coordinator must update that assertion to
`-eq 163` (or `-ge 163`) when folding Wave 4; `apply_registration.py` leaves
`ci.yml` untouched to avoid conflicting with the other parallel Wave 4
registration scripts.

**Verification honesty:** this branch was authored in a session without a
shell/toolchain, so `make`, `make test`, `apply_registration.py --check` and
the guest runs were **not executed here**.  What was checked by inspection:
all registration anchors occur exactly once in the `4bae21b` files; the test
and script outputs are expected to match the count table above; the
registration script prints `ok ... (already applied)` on a second run.  The
first integrator run should capture the real numbers and fix any anchor drift
loudly (the script exits non-zero when an anchor count is not 1).

---

## 9. Remaining gaps / follow-up list (honest)

- C's `mb_objc_guest_alloc`/`mb_objc_guest_ptr`/`mb_objc_free_raw`
  (section 6.1/6.2) and H's NSMutableString reserve/string cleanup (6.3)
  are follow-ups in C/H-owned files; until they land, ObjC objects, strings,
  keyed-archive state, fast-enumeration batches, property-list arrays,
  struct-get slots and NSProcessInfo strings still come from the old bump
  arena in the stack window and are **not reclaimed** (only guest `_malloc`
  family blocks use the new heap and are reclaimed).
- `agent-j-objc-strings` (NSMutableString append loop without arena growth)
  is pending those switches and is not claimed.
- Guest heap acceptance depends on the `src/arm64.c` `mem_ok()` hook added
  by `apply_registration.py`; a tree with the shims patch but without that
  hook would fail `mem_ok` on heap addresses.  The registration script
  applies both together and fails loudly if the arm64.c anchor moved.
- Chunks are never unmapped/shrunk before exit (they belong to the process
  for its lifetime; `mb_macho_close()` does not touch them).
- `posix_memalign` / large allocation reuse is one large free list (linear
  scan), fine for tests but not a general-purpose performance allocator.
