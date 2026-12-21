# Agent F design and contract report — software CoreGraphics + minimal CoreText

Branch: `feat/agent-f-cg-ct` (off `main` 045fc0d; remote `origin` =
`https://github.com/CDRchickenpasty/MacBridge`).  The branch adds only
agent F's owned files plus this registration script and a branch-local
validation workflow; shared files are patched only by
`tests/programs/agent-f/apply_registration.py`.

Status: T1-T7 implemented.  Measured CI results are recorded in section 7
and are updated after every push; they are never inferred from static
counts.

---

## 1. DF-E1..DF-E5 proposals and owner signoff

Signoff recorded before T4: **DF-E1..DF-E5 approved as recommended
(option (a) / own bitmap font / RGBA8888 / present hook / own RGBA image)**.

### DF-E1 — rasterizer feature set

**Proposal: (a) rectangles + lines + cubic beziers, fill + stroke, alpha
blending.**  Rationale: the mission needs more than the AppKit label's
5x7 text; Cocoa drawing code commonly fills/strokes rects and paths and
uses alpha.  A pixel-center scanline fill with non-zero winding, cubic
flattening and round-stroke expansion is small, deterministic and fully
owned; each primitive gets pixel tests.  Option (b) rects only would
leave `CGPath` curves and strokes untested and force a later rewrite.
Owner signoff: approved.

### DF-E2 — text/font

**Proposal: (a) own 5x7 ASCII bitmap glyph table with CTFont/CTLine
wrappers (no FreeType).**  Rationale: no external dependency, works in
freestanding guest code and host tests, and matches agent D's existing
label font so AppKit and CoreText render the same shapes.  Non-ASCII
code points map to `?`; no shaping is claimed.  Owner signoff: approved.

### DF-E3 — color space

**Proposal: RGBA8888 only; no ICC/CMYK.**  Rationale: the AppKit X11
backend is 24/32-bit RGB under Xvfb; all tests can assert exact bytes.
Owner signoff: approved.

### DF-E4 — integration with agent D

**Proposal: publish `mb_cg.h` / `mb_ct.h` and a host present hook;
request that D's `x11_backend`/AppKit call it for a CG-backed view; do
not edit D files.**  Rationale: D owns `src/appkit/*`, `src/app_bundle.c`,
`mb_appkit.h` and `mb_cf.h`; a hook struct (`mb_cg_present_hook_t`,
`mb_cg_set_present_hook`, `mb_cg_get_present_hook`, `mb_cg_present`) lets
D blit the context buffer when it is ready without ABI churn or a D edit
in this wave.  Owner signoff: approved.

### DF-E5 — CGImage

**Proposal: own RGBA buffer + draw; no compressed formats.**  Rationale:
the image test can create a 2x2 RGBA pattern, overwrite the source to
prove a copy, and assert exact scaled pixels; PNG/JPEG decoders are out
of scope.  Owner signoff: approved.

---

## 2. T3 export manifest

Headers: `src/mb_cg.h`, `src/mb_ct.h` (the latter includes the former).
Every export is a plain host C function with SysV x86-64 ABI, and every
Mach-O import is the clang-emitted `_<name>` form.  `mb_shim_lookup`
returns the host address; `mb_shim_call` forwards x0..x5 and RAX.

**ABI rule:** the guest shim dispatch carries only six integer/pointer
words and an integer/pointer RAX result, so every `CGFloat` argument is
passed by pointer (`const CGPoint *`, `const CGRect *`,
`const CGColorComponents *`, `const CGFloat *`); every `CGFloat` output is
an out-parameter pointer.  Rectangles are pointer-form like agent D's
`NSRect` convention.  Geometry is Quartz user space (origin bottom-left,
+y up, one unit per pixel); storage is RGBA8888 premultiplied, row 0 top,
bytes R,G,B,A.  The pixel buffer is borrowed from the caller.

### `mb_cg.h` — symbols and Mach-O imports

| C export | Mach-O import | Purpose |
|---|---|---|
| `CGContextCreateWithBitmap` | `_CGContextCreateWithBitmap` | create context over caller RGBA buffer |
| `CGContextGetPixels` | `_CGContextGetPixels` | borrowed pixel pointer |
| `CGContextGetBytesPerRow` | `_CGContextGetBytesPerRow` | row stride |
| `CGContextGetWidth` / `CGContextGetHeight` | `_CGContextGetWidth` / `_CGContextGetHeight` | dimensions for present/back-end |
| `CGContextRelease` | `_CGContextRelease` | release context/path (not the buffer) |
| `CGContextSetRGBFillColor` | `_CGContextSetRGBFillColor` | pointer to RGBA components |
| `CGContextSetRGBStrokeColor` | `_CGContextSetRGBStrokeColor` | pointer to RGBA components |
| `CGContextSetFillColorWithColor` / `CGContextSetStrokeColorWithColor` | matching `_...` | apply a `CGColorRef` |
| `CGContextSetAlpha` | `_CGContextSetAlpha` | pointer to global alpha |
| `CGContextSetLineWidth` | `_CGContextSetLineWidth` | pointer to width |
| `CGContextFillRect` / `CGContextStrokeRect` / `CGContextClearRect` | matching `_...` | pointer to `CGRect` |
| `CGContextMoveToPoint` / `CGContextAddLineToPoint` | matching `_...` | pointer to `CGPoint` |
| `CGContextAddCurveToPoint` | `_CGContextAddCurveToPoint` | three `CGPoint` pointers (cp1, cp2, end) |
| `CGContextClosePath` | `_CGContextClosePath` | close current subpath |
| `CGContextFillPath` / `CGContextStrokePath` | matching `_...` | paint and consume current path |
| `CGColorCreateRGBA` / `CGColorRelease` | matching `_...` | +1 color / release |
| `CGImageCreateWithRGBA` / `CGImageRelease` | matching `_...` | own RGBA copy / release |
| `CGContextDrawImage` | `_CGContextDrawImage` | destination rect pointer + image |
| `mb_cg_set_present_hook` / `mb_cg_get_present_hook` / `mb_cg_present` | matching `_...` | D integration hook (host) |

### `mb_ct.h` — symbols and Mach-O imports

| C export | Mach-O import | Purpose |
|---|---|---|
| `CGFontCreateWithName` / `CGFontRelease` / `CGFontGetGlyphForChar` | matching `_...` | base font + glyph ID |
| `CTFontCreateWithName` | `_CTFontCreateWithName` | name + pointer to size |
| `CTFontRelease` / `CTFontGetGlyphForChar` | matching `_...` | release / glyph ID |
| `CTLineCreateWithString` | `_CTLineCreateWithString` | font + NUL-terminated UTF-8 |
| `CTLineRelease` | `_CTLineRelease` | release line |
| `CTLineDraw` | `_CTLineDraw` | context, line, pointer to baseline origin |
| `CTLineGetTypographicBounds` | `_CTLineGetTypographicBounds` | out pointers ascent/descent/leading/width |

Wiring-only exports (not in the guest shim tables):
`mb_cg_shim_lookup`, `mb_cg_shim_call`, `mb_ct_shim_lookup`,
`mb_ct_shim_call`; inserted into `src/shims.c` by the registration
script alongside `mb_cf_*` / `mb_appkit_*` and before the legacy
`g_shims` loop.

No data symbols are added (all are functions).  No changes are made to
`src/arm64.c`, `src/dyld*`, `src/objc_*`, `src/foundation/*`,
`src/cf/*`, `src/appkit/*`, `src/app_bundle.c`, `src/main.c` or the
syscall table.

---

## 3. T1 symbol inventory (clang surface for simple drawing/text)

A minimal program:

```c
CGContextRef ctx = CGContextCreateWithBitmap(64, 64, 256, fb);
CGRect r = CGRectMake(4, 4, 20, 10);
CGContextSetRGBFillColor(ctx, &(CGColorComponents){1, 0, 0, 1});
CGContextFillRect(ctx, &r);
CGPoint p = { 8, 8 };
CGContextMoveToPoint(ctx, &p);
CGContextAddLineToPoint(ctx, &(CGPoint){ 32, 8 });
CGContextStrokePath(ctx);
CTFontRef f = CTFontCreateWithName("Helvetica", &(CGFloat){ 7.0 });
CTLineRef l = CTLineCreateWithString(f, "Hello");
CGPoint o = { 8, 16 };
CTLineDraw(ctx, l, &o);
```

emits undefined Mach-O symbols for exactly the functions used
(`_CGContextCreateWithBitmap`, `_CGContextSetRGBFillColor`,
`_CGContextFillRect`, `_CGContextMoveToPoint`, `_CGContextAddLineToPoint`,
`_CGContextStrokePath`, `_CTFontCreateWithName`,
`_CTLineCreateWithString`, `_CTLineDraw`) and the inline helpers
(`CGPointMake`/`CGRectMake`/`CGColorComponentsMake`) expand in place.
The full table above is the superset needed by the in-scope tests.
`-undefined dynamic_lookup` imports are resolved by the shim tables;
no Darwin libCoreGraphics/libCoreText dylib is needed.

---

## 4. Design summary

### Rasterizer (`src/cg/*`)

- **Context**: `CGContextCreateWithBitmap` validates `width/height > 0`,
  `bytes_per_row >= width*4` (0 selects tight `width*4`) and a non-NULL
  caller buffer; the buffer is borrowed.  Defaults: black opaque fill and
  stroke, global alpha 1, line width 1.  `CGContextRelease` frees path
  storage and the context, never the pixel buffer.
- **Alpha**: colors are straight RGBA; global alpha multiplies color
  alpha.  Source is premultiplied, then source-over blended into the
  premultiplied RGBA8888 destination.  Each byte is quantized with
  round-half-up (`floor(v*255 + 0.5)`).  `ClearRect` zeroes the rect
  without blending.  `SetAlpha` clamps to [0,1]; `SetLineWidth` treats
  non-positive/NaN as 0 (no stroke).
- **Rects**: standardized (negative width/height), clipped; a pixel is
  covered when its center `(x+0.5, y+0.5)` maps into the rectangle under
  the bottom-left CG convention: `min_x <= x_c < max_x`,
  `min_y <= y_c < max_y`.  `FillRect`/`StrokeRect` do not touch the
  current path.  `StrokeRect` builds a closed 4-point path from the
  standardized rect and uses the same stroke expansion as `StrokePath`
  without altering the current path.
- **Paths**: subpaths store a current point and closed flag.  A missing
  current point makes `AddLineToPoint` act as `MoveToPoint` and
  `AddCurveToPoint` start at the first control point.  Closing then
  adding a line starts a new subpath at the closed start point.
- **Cubic beziers**: recursive de Casteljau subdivision; flatness is the
  max distance of both control points from the chord; tolerance 0.25
  user units (pixels), maximum depth 16.  The flattened point is then
  appended to the subpath.
- **Fill**: non-zero winding scanline.  For each pixel row the scanline
  is the pixel-center height; edges are half-open in y
  (`y0 <= yc < y1` or `y1 <= yc < y0`), intersections are computed and
  insertion-sorted, then winding accumulates while `x_int <= x_c`.
  Non-zero pixels are blended.  Subpaths are implicitly closed for fill;
  opposite-winding subpaths cut holes.  `FillPath` consumes the path.
- **Stroke expansion**: the current line width defines half width;
  each flattened segment becomes an oriented quad, and every vertex
  (endpoints included) gets a 16-sided disc.  All pieces are appended
  with positive orientation so overlapping quads/discs union under the
  non-zero fill.  This gives round joins and round caps.  `StrokePath`
  consumes the path; width <= 0 paints nothing but still consumes it.
  Rect stroke uses the same expansion.
- **Images**: `CGImageCreateWithRGBA` copies rows (`bytes_per_row == 0`
  selects tight `width*4`) and owns the copy.  `DrawImage` maps the
  rectangle with nearest-neighbor sampling; the image top row maps to
  the top of the rect (`t = (rect.y1 - y_c) / h`); a NULL rect draws at
  (0,0) at the image's pixel size; global alpha scales the premultiplied
  image alpha before source-over blending.
- **Present hook**: process-global host callback; `mb_cg_present(ctx)`
  calls it only when installed with `MB_CG_PRESENT_HOOK_ABI` and returns
  1, else 0.  The module never calls the hook implicitly.  The hook must
  use host function addresses and a live static hook struct.

### Text (`src/ct/*`)

- `ct_glyphs.c` owns the classic 5-column 5x7 font for ASCII 0x20..0x7E
  (95 glyphs, bit 0 = top row).  Glyph IDs are 1..95; 0 (missing) and
  any out-of-range ID resolve to the `?` glyph.
- `CGFont` stores a copied name (all names select the same bitmap face);
  `CGFontGetGlyphForChar` returns 1..95 for printable ASCII, else 0.
- `CTFont` owns a `CGFont` and an integer pixel scale:
  `scale = max(1, floor(size/7))`, clamped to 64; NULL, non-positive or
  NaN size uses 7.0 (scale 1).  Reference-counted for CTLine ownership.
- `CTLineCreateWithString` decodes UTF-8 (invalid/truncated sequences
  consume one byte and yield U+FFFD), copies glyph IDs, and retains the
  font.  Every scalar (including non-ASCII) occupies one cell; non-ASCII
  / invalid maps to glyph ID 0, drawn as `?`.
- `CTLineDraw` iterates cells; each set glyph bit fills a
  `scale x scale` rectangle at
  `x = origin.x + cell*6*scale + col*scale`,
  `y = origin.y + (6 - row)*scale` with the context's current fill
  color/global alpha (via `CGContextFillRect`).  Baseline is
  `origin.y`; no text matrix/rotation.
- `CTLineGetTypographicBounds` writes ascent `7*scale`, descent
  `scale`, leading `2*scale`, width `count*6*scale` (includes trailing
  spacing); NULL out pointers and NULL lines are allowed (zeros).
  Measurement is fixed-cell, not ink bounds.

### Present-hook contract for D (proposal only; no D files edited)

`mb_cg.h` publishes:

```c
#define MB_CG_PRESENT_HOOK_ABI 1U
typedef struct mb_cg_present_hook {
    uint32_t abi_version; uint32_t reserved;
    void (*present)(void *user, CGContextRef ctx);
} mb_cg_present_hook_t;
void mb_cg_set_present_hook(const mb_cg_present_hook_t *hook, void *user);
const mb_cg_present_hook_t *mb_cg_get_present_hook(void **user_out);
int  mb_cg_present(CGContextRef ctx);
```

Integration request for D (deferred to D's files): install a static
`mb_cg_present_hook_t` with `mb_cg_set_present_hook(&hook, window)` once
the X11 display exists; in `mb_x11_redraw_window`, if the window is
CG-backed, fill/clear a context over a window-sized RGBA8888 buffer and
call `mb_cg_present(ctx)` (or call `present` directly).  The callback
reads `CGContextGetPixels`, `CGContextGetWidth/Height/BytesPerRow`,
converts premultiplied RGBA to the X11 visual (for Xvfb 24/32-bit:
flip vertically and swizzle to BGRX, optionally unpremultiply) and blits
with `XPutImage`/`XCreateImage`.  The hook runs on the X11 run-loop
thread; no X11 calls are made by the CG module itself.

---

## 5. Implementation files | lines

Owned source/headers:

| File | Lines | Role |
|---|---:|---|
| `src/mb_cg.h` | 260 | CG contracts, geometry/color types, present hook, shim table declarations |
| `src/mb_ct.h` | 103 | CT contracts, CGFont/CTFont/CTLine, shim table declarations |
| `src/cg/cg_context.c` | 315 | context lifecycle/state, rect fill/clear, alpha blend, present hook, CG shim dispatch |
| `src/cg/cg_path.c` | 438 | path API, bezier flatten, scanline fill, round stroke expansion, rect stroke |
| `src/cg/cg_color.c` | 33 | `CGColor` create/release and color setters |
| `src/cg/cg_image.c` | 117 | `CGImage` copy/release and nearest-neighbor draw |
| `src/ct/ct_font.c` | 122 | CGFont/CTFont and CT shim dispatch |
| `src/ct/ct_line.c` | 119 | UTF-8 decode, CTLine draw and typographic bounds |
| `src/ct/ct_glyphs.c` | 71 | own 5x7 ASCII bitmap glyph table |

Test and registration files (all under `tests/programs/agent-f/`):

| File | Lines | Role |
|---|---:|---|
| `agent_f_test.h` | 82 | guest pixel/count/FNV helpers |
| `agent-f-cg-rect.c` | 55 | guest: rect fill/clear/getters/invalid contexts |
| `agent-f-cg-line.c` | 72 | guest: horizontal/vertical/diagonal strokes |
| `agent-f-cg-bezier.c` | 54 | guest: cubic curve fill + path consumption |
| `agent-f-cg-fill-stroke.c` | 94 | guest: non-zero hole fill + polyline stroke |
| `agent-f-cg-alpha.c` | 61 | guest: premultiplied alpha/global alpha/CGColor setter |
| `agent-f-cg-image.c` | 62 | guest: image copy/top-row mapping/alpha |
| `agent-f-ct-text.c` | 103 | guest: H/HH/scale2/non-ASCII bitmap text |
| `agent-f-ct-measure.c` | 104 | guest: glyph IDs and typographic bounds |
| `cg_host_test.c` | 441 | host pixel assertions for all of the above + present hook |
| `apply_registration.py` | 451 | idempotent shared-file registration |

Branch-local validation workflow: `.github/workflows/agent-f-cg-ct.yml`
(new file, branch-only; not a shared-file edit; removable at merge).

---

## 6. Tests and expected registration effect

- **Host** `cg-host-test` (gcc, not shipped): invalid context arguments;
  getters/default stride; fill/clear rect pixel patterns and counts;
  standardized negative rect; horizontal/vertical/diagonal strokes and
  round caps; `StrokeRect` outline; bezier inside/outside/curve-vs-chord
  probes; opposite-winding hole count 55; polyline count 13; path
  consumption; alpha steps `(128,0,0,128)`, `(64,0,128,192)`,
  `(32,128,64,224)`, `(88,160,48,232)`; alpha-0 no-op; image copy with
  overwritten source, 2x2→4x4 top-row mapping and alpha over blue;
  `CTFont`/`CTLine` H/HH/scale 2/non-ASCII counts 17/34/68/9 and metric
  checks; present-hook install/get/invoke/clear.
- **Guest** eight compiled ARM64 Mach-O programs (manifest entries O2)
  run through the existing clang loop in `tests/run.sh`: each is run by
  `run_output` (marker `OK agent-f-...`) and by `run_diff` (interpreter
  vs `MB_JIT=1` identical output and rc).  Each program also prints an
  FNV-1a checksum of its final pixel buffer (`OK <name> fnv=<hex>`), so
  the interp/JIT comparison covers the whole buffer, not only probes.
  The measure program mixes glyph IDs and bounds into its FNV hash.
- Registration adds: +1 host PASS; +8 clang output PASS; +8 interpreter
  PASS and +8 JIT-differential comparison PASS = **+17 PASS and +8
  comparisons**.  Expected branch gate: `Passed >= 174`, JIT differential
  lines `>= 61`, 0 failed, 0 skipped (base 157/53 + 17/8).

---

## 7. CI result (branch-local)

Measured on `feat/agent-f-cg-ct` at code/registration commit `b61472b`
(workflow run https://github.com/CDRchickenpasty/MacBridge/actions/runs/50712383975,
job 156485579371, conclusion **success**).  The branch-only validation
workflow used for these measurements was removed before opening the PR;
shared `ci.yml` on the PR is the merge gate for the unmodified branch.

- `Apply agent F registration and check idempotence`: success. `--check`
  before apply was clean, apply patched all anchors, `--check` after apply
  reported only `already applied`, and a second apply changed nothing.
- `Build loader and run full test suite` (base 045fc0d + registration,
  Xvfb `:99`, `MB_APPKIT_TESTS=1`, gcc/Clang + ld64.lld): **Passed: 174
  Failed: 0 Skipped: 0**, JIT differential comparisons **61** (gate
  `>= 61`).  Host `cg-host-test` printed `OK cg-host-test` and the host
  block reported `PASS: CoreGraphics/CT host pixel checks`.  All eight
  agent-f guest tests built and passed their output check and their
  interpreter/JIT differential (including the FNV checksum output); the
  four baseline benchmark diffs and existing A-D tests remained green.
- `Fresh-base registration check (045fc0d)`: checked out
  `045fc0d3d086505faef8bf8e0d392fcbae0868bc`, copied only agent F's
  owned files, ran `apply_registration.py --check`, apply, and `--check`
  again (all anchors applied/idempotent), built TestApp.app and ran the
  complete suite: **Passed: 174 Failed: 0 Skipped: 0**, comparisons 61.

Comparison with the branch baseline: base 045fc0d is **157 PASS / 53
comparisons**; agent F adds **+17 PASS** (1 host + 8 clang output + 8
interpreter/differential PASS lines) and **+8 comparisons** (one per
agent-f guest test), i.e. **174 / 61, 0 fail, 0 skip**, meeting the
`>=157+N / >=53+M` branch gate.  Major/minor: host pixel assertions
(fill/clear/alpha/stroke/bezier/hole/image/CT text and bounds/present
hook) all passed; text metrics passed (H 17 px, HH 34 px, scale-2 H 68
px, non-ASCII fallback 9 px; bounds 7/1/2/6 at scale 1 and 14/2/4/12 at
scale 2); the present hook contract passed install/get/invoke/clear on
the host.  No failures or skips are hidden: the gate requires exact
`0` failed and `0` skipped.

Final validation on code commit `8ae476a` (run
https://github.com/CDRchickenpasty/MacBridge/actions/runs/50712823614,
job 156487055356): **success**.  That run adds a gcc + clang `-Werror`
build step before the same suite; both compilers are warning-clean, the
branch suite again reports 174/0/0 and 61 comparisons, and the
fresh-base check passes.  (The doc-only commit after it does not change
code or registration.)

### Merge-eligibility close-out measurements

- **PR #19** (https://github.com/CDRchickenpasty/MacBridge/pull/19,
  `feat/agent-f-cg-ct` → `main`, head `3f9f0e0`): shared `ci.yml`
  **15 passed / 0 failed / 0 skipped**.  Clang + LLVM ARM64 job:
  `Passed: 157 Failed: 0 Skipped: 0`, 53 JIT differentials; pinned
  fresh-tree run `156/0/0`, 53 differentials; benchmark speedup 11.34x.
  Branch diff is additions-only (21 files: the F-owned sources, headers,
  tests/design and `apply_registration.py`), with the branch-only
  workflow removed.
- **F-only tree** (`045fc0d` + F, scratch copy): `--check` #1 lists the
  exact `would patch` lines for Makefile SRCS/HDRS, tests/run.sh build /
  ObjC host-check / agent F hook, build-clang-programs fallback,
  manifest entries, shims includes/lookup/call, the additive `ci.yml`
  Python syntax line, and the four docs blocks, ending with
  `registration check passed (dry run)`.  Apply #1 then `--check` #2 and
  apply #2 report only `ok ... (already applied)`;
  **Passed: 174 Failed: 0 Skipped: 0**, **61 comparisons**.
- **Integrated tree** (`045fc0d` + A/B/C/D/F, scratch copy on a separate
  branch): A/B/C/D scripts applied, then F `--check` #1 listed the same
  anchors; F apply #1, `--check` #2 and apply #2 were all idempotent;
  no duplicate blocks (8 `agent-f-` manifest entries; `cg_context.c` once
  in Makefile and three times in tests/run.sh; one each for
  `mb_cg_shim_lookup`, `mb_ct_shim_lookup`, `mb_cg_shim_call`,
  `mb_ct_shim_call`, the host block and the COMPAT section).  Result:
  **Passed: 209 Failed: 1 Skipped: 0**, **75 comparisons** (A/B/C/D
  folding reconciles with the expected 210/75 once D's own
  `agent-d-imp-returns-test` host-check build is fixed).  That single
  failure is D's host test build in the scratch integrated overlay, not an
  F test: all eight F guest tests, their 61 JIT differentials and the F
  host test passed; the scratch workflow is not part of this PR diff.

## 8. Known gaps

**ABI limitation (prominent):** the guest shim dispatch forwards only
x0-x5 and RAX.  All `CGFloat`/`CGPoint`/`CGRect`/`CGColorComponents`
arguments and `CGFloat` outputs are **pointer-form only**; Apple's real
CoreGraphics HFA / v0-v3 ABI (by-value `CGRect`/`CGPoint`, `double`
arguments/returns in d0-d3/v0-v3) is **not yet adapted**.  The present
hook is **host-side only and never invoked implicitly**; D must wire and
call it later.

- No anti-aliasing/subpixel coverage; no clipping paths, CTM/affine
  transforms, gradients, shadows, dash/miter/bevel caps, even-odd fill
  rule or blend modes beyond source-over.
- RGBA8888 only; no ICC/CMYK/color spaces, compressed image formats,
  interpolation, or premultiplied↔straight conversion API.
- Text uses one own 5x7 ASCII bitmap face for every font name; non-ASCII
  and invalid UTF-8 become `?`; no shaping, ligatures, bidi, kerning,
  tracking, attributed strings, CTRun/CTFrame/CTFramesetter, font
  metrics beyond fixed-cell bounds, or anti-aliased text.
- All `CGFloat` arguments/outputs are pointer-form because the current
  `mb_shim_call` forwards only x0..x5/RAX; Apple by-value CGRect/double
  ABIs (HFA/v0-v3) are not directly bindable without an adapter.
- The present hook is host-side only, never called implicitly, and D's
  X11 backend still draws with its own 5x7 font until the proposed
  integration lands; no D file was edited.
- No CoreGraphics/CoreText framework dylibs or ObjC classes; symbols
  exist only through the mb-loader shim tables.  `CFRelease` on CG
  objects is not toll-free; use the module's Release calls.

## 9. apply_registration.py requests

`python3 tests/programs/agent-f/apply_registration.py [--check] [root]`
is idempotent and fails loudly on moved anchors.  It performs:

1. `Makefile`: adds `src/cg/*.c` + `src/ct/*.c` to `SRCS` (before
   `src/main.c`) and `src/mb_cg.h` / `src/mb_ct.h` to `HDRS`; ensures the
   `$(dir $@)` object rule.
2. `tests/run.sh`: adds the same sources to `build()` and to the ObjC
   bridge host-check gcc line; inserts the host `cg-host-test` block
   before the final summary (after D's AppKit block).  The host block
   emits one PASS.
3. `tests/programs.manifest`: appends the eight `O2` guest entries.
4. `scripts/build-clang-programs.sh`: adds the `tests/programs/agent-f/`
   source fallback after the existing `agent-a` fallback.
5. `src/shims.c`: includes `mb_cg.h`/`mb_ct.h`; adds
   `mb_cg_shim_lookup`/`mb_ct_shim_lookup` to `mb_shim_lookup` and
   `mb_cg_shim_call`/`mb_ct_shim_call` to `mb_shim_call`.
6. `.github/workflows/ci.yml`: **additive/non-gating only** — appends
   `tests/programs/agent-f/apply_registration.py` to the Python syntax
   line via a line transform that tolerates other scripts on the same
   line.  It does **not** rewrite the clang-arm64 pass/comparison gates.
   The coordinator must update those gates after folding A/B/C/D/F to the
   measured integrated totals (expected 210 PASS / 75 comparisons; the
   pinned-base step is separate).
7. Docs: ARCHITECTURE CG/CT section, COMPATIBILITY CG/CT table,
   CHANGELOG 0.3.6 entry, ROADMAP milestone 6 note.

No edits are made to `src/appkit/*`, `src/cf/*`, `src/app_bundle.c`,
`mb_appkit.h`, `mb_cf.h`, `src/objc_*`, `src/foundation/*`, `arm64.c`,
`thread*`, `mach_ipc.c`, `dyld*` or other agents' files.  The
branch-only `.github/workflows/agent-f-cg-ct.yml` was removed before
the PR; no shared file is modified on the branch.

## 10. Downstream readiness

- **D/X11 present hook**: `mb_cg_present_hook_t`, `mb_cg_set_present_hook`,
  `mb_cg_get_present_hook`, `mb_cg_present` are exported and tested on
  the host.  D's `x11_backend.c` can install a host hook, create a
  context over its window buffer, and blit via `mb_cg_present`; no ABI
  change is needed.  Until then D's own 5x7 renderer remains unchanged.
- **AppKit/ObjCApp**: CG/CT exports resolve through `mb_shim_lookup`
  because `src/shims.c` now checks the CG/CT tables before data symbols;
  `src/app_bundle.c`'s combined lookup calls `mb_shim_lookup` first, so
  .app bundles resolve them too.  A standard ObjC/Cocoa app can create a
  bitmap context, draw CG paths/rects/images, create CT fonts/lines and
  draw text; it must use the pointer-form ABI declared in `mb_cg.h` /
  `mb_ct.h` (the inline Make helpers and compound-literal pointers are
  the intended call style).
