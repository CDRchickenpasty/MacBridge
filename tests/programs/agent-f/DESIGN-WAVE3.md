# Agent F Wave 3 design report — real fonts, moderate CG/CT

Branch: `feat/agent-f-wave3-cg-ct` (off `origin/main` `054dec2`).  This
report records the DF3.1..DF3.6 scope proposals and signoff, the T1
inventory, the T3 manifest/ABI, then the design summary.  Measured CI
results are recorded in section 7 after a pushed run; they are never
inferred from static counts.

---

## 1. DF3.1..DF3.6 proposals and owner signoff

Signoff recorded before implementation: **DF3.1 (a), DF3.2 (c), DF3.3 (a),
DF3.4 (a), DF3.5 (a), DF3.6 (a) approved as recommended.**

### DF3.1 — real font rendering

**Proposal: (a) own TrueType `glyf` subset parser + antialiased glyph
outline rasterizer.**  Rationale: no dependency, deterministic bytes,
works in host tests and the freestanding guest.  Supported sfnt tables:
`head`, `maxp`, `hhea`, `hmtx`, `loca`, `glyf`, `cmap` (format 0, 4, 6
and 12) and `name` (family/full/PostScript); sfnt and the first font of
a `ttcf` collection.  Simple and XY-offset composite glyphs are expanded
to quadratic contours; composite point-matching is approximated at
(0,0).  Coverage is 4x4-quality (4 sub-scanlines per pixel row, analytic
horizontal overlap) and 8-bit.  CFF (`OTTO`) outlines are **deferred**:
an OTTO font fails to load with the explicit error "CFF outlines
deferred (DF3.1 option a)", never silently drawn as bitmap text.
FreeType is not used and the FreeType license check is N/A (DF3.6
option (a)).

### DF3.2 — PNG decoding

**Proposal: (c) defer PNG with an explicit failure API.**  Rationale: the
in-app and AppKit paths need RGBA8888 images; compressed decode is a
separate risk.  `CGImageCreateWithPNGData` always returns NULL and sets
a process-global last error (`mb_cg_last_error`), never a wrong image.
No PNG success path or PNG test is claimed.  Existing
`CGImageCreateWithRGBA` and `CGBitmapContextCreateImage` remain the
supported image entry points.

### DF3.3 — attributed strings and frame layout

**Proposal: (a) minimal attributed font/color/underline runs with greedy
word wrapping and a minimal CTFramesetter/CTFrame.**  Rationale: a real
app must draw styled text and wrapped paragraphs.  Strings are UTF-8; run
locations/lengths are Unicode scalar offsets (not UTF-16).  Attributes
are font (`CTFontRef`, real or bitmap), foreground color (`CGColorRef`)
and single underline.  Wrapping is greedy: whitespace is a break
opportunity, overlong words break at scalar boundaries, `\n` forces a
line break, wrapped-line leading spaces are dropped; frame paths are
treated as their bounding rectangle.  No paragraph styles, alignment
beyond left, hyphenation, bidi or shaping.

### DF3.4 — gradients and shadows

**Proposal: (a) linear and radial gradients implemented; shadows are
deferred.**  Rationale: gradients are self-contained and pixel-verifiable;
a correct blur shadow needs an offscreen transparency group and blur
policy that would broaden the risk.  Both `CGGradient` linear and
two-circle radial gradients are supported with stop locations, global
alpha, CTM, clip and blend mode.  Shadows are **not** claimed in Wave 3
(no `CGContextSetShadow*` exports).

### DF3.5 — by-value symbol ABI

**Proposal: (a) keep the pointer-form core, publish the Apple by-value
symbol aliases and document the adapter contract for agent A.**  The
existing exports stay pointer-form (x0-x5 and RAX only).  Apple-compiled
code that calls by-value spellings (`CGRect` in v0-v3, `double` in
d0-d7, `CGPoint` in v0-v1 / returns in v0-v1) cannot use the x0..x5
dispatcher directly; agent A's FP-register adapter must translate a
by-value call into the pointer-form core (and back for by-value
returns).  F publishes the exact FP argument/return classes in section 3
and adds no code to `arm64.c`/`shims.c` (only the scripted shim table
hookup).  Inline helpers (`CGAffineTransformMake/ConcatValue`,
`CGPointApplyAffineTransformValue`, `CGRectApplyAffineTransformValue`)
compute pure-math by-value structures in the caller so guest code keeps
them in registers without a struct-returning shim call.

### DF3.6 — FreeType license

**Proposal: (a) no vendored FreeType, license check N/A.**  Only the
project-owned `src/ct/ct_truetype.c` is used (written for this project).

---

## 2. T1 inventory (clang surface for a real drawing/text app)

A minimal app using Wave 3 features:

```c
CGContextRef ctx = CGBitmapContextCreate(NULL, 320, 240, 8, 0, 1);
CGContextSaveGState(ctx);
CGContextTranslateCTM(ctx, &(CGFloat){ 10 }, &(CGFloat){ 20 });
CGPathRef clip = CGPathCreateMutable();
CGPathAddRect(clip, NULL, &(CGRect){ { 0, 0 }, { 200, 160 } });
CGContextAddPath(ctx, clip);
CGContextClip(ctx);
CGPathRelease(clip);
CTFontRef font = CTFontCreateWithNameAndSize("DejaVu Sans", &(CGFloat){ 24 });
CFAttributedStringRef as = mb_ct_attributed_create("Header\nwrapped body");
mb_ct_attributed_set_font(as, font, 0, 6);
mb_ct_attributed_set_color(as, red, 0, 6);
mb_ct_attributed_set_underline(as, 1, 0, 6);
CTFramesetterRef fs = CTFramesetterCreateWithAttributedString(as);
CTFrameRef frame = CTFramesetterCreateFrame(fs, textBox);
CTFrameDraw(frame, ctx);
CGContextSetLineDash(ctx, &(CGFloat){ 0 }, (CGFloat[]){ 6, 3 }, 2);
CGPoint a = { 0, 0 }, b = { 100, 80 };
CGContextDrawLinearGradient(ctx, grad, &a, &b, 0);
CGGradientRef rg = CGGradientCreateWithColors(NULL, colors, locs, 3);
CGContextDrawRadialGradient(ctx, rg, &(mb_cg_radial_gradient_t){ ... }, 0);
CGContextRestoreGState(ctx);
CGImageRef snap = CGBitmapContextCreateImage(ctx);
```

This emits imports for exactly the functions used (`_CGBitmapContextCreate`,
`_CGContextSaveGState`, `_CGContextTranslateCTM`, `_CGPathCreateMutable`,
`_CGPathAddRect`, `_CGContextAddPath`, `_CGContextClip`, `_CGPathRelease`,
`_CTFontCreateWithNameAndSize`, `_mb_ct_attributed_*`,
`_CTFramesetterCreateWithAttributedString`, `_CTFramesetterCreateFrame`,
`_CTFrameDraw`, `_CGContextSetLineDash`, `_CGContextDrawLinearGradient`,
`_CGContextDrawRadialGradient`, `_CGBitmapContextCreateImage`, ...).
The inline helpers and the static inline `CGColorComponentsMake` expand
in place.  `-undefined dynamic_lookup` imports resolve through the CG
and CT shim tables; no Darwin framework dylib is needed.

---

## 3. T3 export manifest and Apple by-value ABI classes

All exports remain plain host C functions.  Mach-O imports are the
`_<name>` form.  `mb_shim_lookup` / `mb_shim_call` forward x0..x5 and
RAX only.

### New `mb_cg.h` symbols (Wave 3)

| C export | Mach-O import | Purpose |
|---|---|---|
| `CGBitmapContextCreate` | `_CGBitmapContextCreate` | offscreen owned/borrowed bitmap context (six pointer-form words; device RGB implicit) |
| `CGBitmapContextCreateImage` | `_CGBitmapContextCreateImage` | snapshot CGImage copy |
| `CGContextSaveGState` / `CGContextRestoreGState` | `_...` | full graphics state stack |
| `CGContextTranslateCTM` / `ScaleCTM` / `RotateCTM` / `ConcatCTM` / `GetCTM` | `_...` | affine CTM (pointers) |
| `CGAffineTransformMakeRotation` | `_CGAffineTransformMakeRotation` | rotation matrix into out pointer |
| `CGContextClipToRect` / `CGContextClip` | `_...` | antialiased clip intersection |
| `CGContextBeginPath` / `AddRect` / `AddPath` | `_...` | path construction |
| `CGContextSetLineCap` / `SetLineJoin` / `SetMiterLimit` / `SetLineDash` | `_...` | stroke style |
| `CGContextSetBlendMode` | `_CGContextSetBlendMode` | normal/multiply/screen/overlay/copy/plusLighter |
| `CGContextSetGrayFillColor` / `SetGrayStrokeColor` | `_...` | gray {gray,alpha} pointer |
| `CGPathCreateMutable` / `Retain` / `Release` | `_...` | retained path (+1) |
| `CGPathMoveToPoint` / `AddLineToPoint` / `AddCurveToPoint` / `AddRect` / `CloseSubpath` / `IsEmpty` / `GetBoundingBox` | `_...` | path object API (optional transform pointer) |
| `CGColorSpaceCreateDeviceRGB` / `Gray` / `Release` | `_...` | device color spaces |
| `CGColorCreate` / `CreateCopyWithAlpha` / `GetComponents` / `GetAlpha` | `_...` | RGBA/gray colors, out pointers |
| `CGImageCreateWithPNGData` | `_CGImageCreateWithPNGData` | DF3.2(c) deferred NULL + last error |
| `CGGradientCreateWithColors` / `Release` | `_...` | stop arrays |
| `CGContextDrawLinearGradient` / `DrawRadialGradient` | `_...` | gradients |
| `mb_cg_last_error` / `mb_cg_clear_last_error` / `mb_cg_has_error` | `_...` | error text / guest-safe error flag |

### New `mb_ct.h` symbols (Wave 3)

| C export | Mach-O import | Purpose |
|---|---|---|
| `CTFontManagerRegisterFontsForURL` | `_...` | host file parse/register |
| `CTFontManagerRegisterFontData` | `_...` | in-memory TTF parse/register |
| `CTFontCreateWithNameAndSize` | `_...` | real TTF by family/full/PS/filename |
| `CTFontCreateWithFilePathAndSize` | `_...` | direct path real TTF |
| `CTFontGetAscent` / `GetDescent` / `GetLeading` / `GetSize` / `GetAdvanceForGlyph` | `_...` | metrics/advances (out pointers) |
| `CTLineCreateWithAttributedString` | `_...` | attributed line |
| `CTFramesetterCreateWithAttributedString` / `Release` | `_...` | retained copy + release |
| `CTFramesetterCreateFrame` | `_...` | greedy wrap into path bbox |
| `CTFrameRelease` / `CTFrameDraw` / `CTFrameGetLineCount` | `_...` | frame lifecycle/draw/count |
| `mb_ct_attributed_create` / `release` / `length` / `set_font` / `set_color` / `set_underline` | `_...` | minimal attributed runs |

### Apple by-value classes for agent A's FP adapter

The host exports are **pointer-form only**.  Apple's real CoreGraphics /
CoreText symbols with the same names take or return floating-point
aggregates in FP registers; agent A's adapter (outside F's files, no
`arm64.c` edit) must translate these classes:

| By-value class | AAPCS64/Apple placement | Pointer-form core |
|---|---|---|
| `CGFloat`/`double` argument | d0-d7 (1 FP reg) | pointer to a double in guest memory |
| `CGFloat`/`double` result | d0 | out pointer argument |
| `CGPoint`/`CGSize` (2 doubles, HFA) | v0-v1 arg; v0-v1 return | `const CGPoint *` / `CGSize *`; no struct return |
| `CGRect` (4 doubles, HFA) | v0-v3 arg; v0-v3 return | `const CGRect *` / `CGRect *` |
| `CGColorComponents` (4 doubles, HFA) | v0-v3 arg | `const CGColorComponents *` |
| `CGAffineTransform` (6 doubles, HFA) | v0-v5 arg; v0-v5 return | `const CGAffineTransform *` / out pointer |
| integers/enums | w0-w5 / x0-x5 | plain `int`/`size_t` low word (use current ABI) |

Functions with by-value Apple spellings that need an adapter thunk:
`CGContextFillRect/StrokeRect/ClearRect/ClipToRect/AddRect` (rect),
`CGContextMoveToPoint/AddLineToPoint/AddCurveToPoint/AddPath`,
`CGPathMoveToPoint/AddLineToPoint/AddCurveToPoint/AddRect`,
`CGContextSetAlpha/SetLineWidth/SetMiterLimit/TranslateCTM/ScaleCTM/
RotateCTM/GetCTM`, `CGAffineTransformMakeRotation`,
`CGContextDrawLinearGradient/DrawRadialGradient`, `CGPoint/
CGRectApplyAffineTransform`, `CGAffineTransformConcat`,
`CTFontCreateWithName/CTFontCreateWithNameAndSize/...AndFilePathAndSize`,
`CGColorCreate/CGColorCreateCopyWithAlpha/CGColorGetComponents/GetAlpha`,
`CTFontGetAscent/Descent/Leading/Size/AdvanceForGlyph`.
Apple pointer-taking CT line/framesetter calls (`CTLineDraw` with
`const CGPoint *origin`, `CTLineGetTypographicBounds` out pointers,
`CTFramesetterCreateFrame` with `CFRange` by value two ints) already
match the x0..x5/RAX dispatcher (a `CFRange` would be two integer
registers, which the adapter can pack if needed; our minimal
`CTFramesetterCreateFrame(fs, path)` takes only two pointer words).

No data symbols are added; no changes are made to `src/arm64.c`,
`src/dyld*`, `src/objc_*`, `src/foundation/*`, `src/cf/*`,
`src/appkit/*`, `src/app_bundle.c`, `src/main.c` or the syscall table.

---

## 4. Design summary

### CoreGraphics (`src/cg/*`)

- **State/CTM**: context state holds fill/stroke, global alpha, line
  width/cap/join/miter limit, dash array/phase, CTM, blend mode and clip
  mask.  `SaveGState` deep-copies dash and clip; `RestoreGState` restores
  all of it (path and present hook are not saved).  Defaults preserve
  Wave 2 exactly: cap round, join round, solid stroke, normal blend,
  identity CTM, no clip.  CTM is Apple's row-vector
  `x'=a*x+c*y+tx, y'=b*x+d*y+ty`; `Translate/Scale/Rotate/Concat` do
  `CTM = Concat(CTM, t)`.
- **Blend modes**: source-over normal path uses the exact Wave 2
  arithmetic (`src + dst*(1-srcA)`).  Multiply/screen/overlay use the W3C
  premultiplied formula; copy replaces destination; plusLighter adds
  premultiplied channels clamped to 1.  Clip mask coverage scales the
  premultiplied source before the blend.
- **Rects/paths/CTM**: with identity CTM the Wave 2 rect/path fast paths
  keep pixel-center binary coverage byte-for-byte.  With a non-identity
  CTM, rects build a quad path transformed by the CTM; paths/fills
  transform every flattened point into device space and use the same
  pixel-center scanline.  `FillPath`/`StrokePath` consume the path;
  `ClearRect` with a clip or non-identity CTM rasterizes the transformed
  rect coverage and fades old pixels by `1-coverage`.
- **Clip**: `CGContextClip` rasterizes the current path (non-zero,
  antialiased 8-bit coverage, current CTM) into a clip mask and consumes
  the path; `CGContextClipToRect` builds a rect path (standardized, CTM
  applied) and intersects without touching the current path.  Existing
  clip masks are multiplied and rounded; empty rect produces a zero mask.
- **Anti-aliased coverage**: 4 sub-scanlines per pixel row, crossings
  computed with the same half-open y rule as Wave 2, insertion-sorted,
  non-zero winding spans accumulated analytically in x with overlap and
  0.25 vertical weight; rounded to 0..255.  Used by `CGContextClip`, the
  antialiased fill path, and real-font glyph outlines.
- **Line style**: `StrokePath` expands each polyline with segment quads
  (butt ends), caps (butt none, round disc radius half-width, square
  extension by half-width) and joins (round disc, bevel outer triangle,
  miter outer quad with intersection tip; miter accepted when
  `|tip-vertex| <= miter_limit * half-width`, else bevel).  Round/round
  with no dash reproduces Wave 2's segment-quad + disc edge set exactly.
  Dashes walk the polyline with the repeated even pattern and phase,
  emitting open dashes stroked with the current cap/join; all-zero total
  paints nothing.  Single-point subpaths paint a dot by cap (round disc,
  square square, butt none).
- **Retained CGPath**: refcounted `mb_cg_path_obj` (+1 create/retain,
  release frees at 0).  Points are stored in user space; optional affine
  transform applies before storage; cubic curves flatten with 0.25
  tolerance / depth 16.  `CGContextAddPath` copies subpaths and current
  point without retaining; `CGPathGetBoundingBox` returns the bbox of
  stored points (zero for empty).
- **Colors/spaces**: RGB (4 components) and gray (2 components)
  `CGColor` in straight components, clamped; gray expands to
  r=g=b=gray for rendering.  `CGColorGetComponents` returns 2 or 4
  components in the color's own space; `CreateCopyWithAlpha` modifies the
  alpha component.  `CGColorSpace` is a minimal device RGB/gray tag.
- **Offscreen bitmap**: `CGBitmapContextCreate` takes six pointer-form
  words (the color-space argument is implicit device RGB so the call fits
  the x0..x5 shim): bits=8, bytesPerRow >= width*4 (0 → tight),
  bitmapInfo 0 or 1 (premultiplied last RGBA); `data==NULL` allocates and
  zeroes an owned buffer, otherwise borrows.  `CGBitmapContextCreateImage`
  copies the pixels into a fresh CGImage.  `CGContextRelease` frees the
  owned buffer only.
- **Images**: identity-CTM draw keeps Wave 2 nearest-neighbor mapping;
  non-identity CTM inverse-maps each destination pixel center through the
  inverse CTM into the source rect before nearest sampling.  Blend mode,
  clip, CTM and global alpha apply.
- **Gradients**: stops are straight RGBA + clamped non-decreasing
  locations (NULL → evenly spaced).  Linear computes
  `t = dot(p-start, d)/|d|^2` per inverse-CTM-mapped pixel center; radial
  solves `A t^2 + B t + C = 0` for the two-circle family
  `|p-(c0+t d)|^2 = (r0+t dr)^2` (coaxial exact; linear fallback when
  A≈0), picking the first root in [0,1].  Points before/after the range
  paint only with the matching option flag and use the first/last stop.
  Interpolated straight RGBA is blended through the context global
  alpha, blend mode and clip.
- **PNG**: `CGImageCreateWithPNGData` always returns NULL and sets
  `mb_cg_last_error()` to the DF3.2(c) deferred message; no partial
  image is ever returned.  Shadows are deferred (DF3.4(a)).

### CoreText (`src/ct/*`)

- **TTF parser**: bounds-checked big-endian reader over an owned copy of
  the font bytes.  Validates sfnt/ttcf header, table directory (≤64
  tables), head unitsPerEm 16..16384 and indexToLocFormat 0/1, maxp
  numGlyphs, hhea ascender/descender/lineGap/numHMetrics, loca size and
  hmtx size.  Selects the best cmap subtable by platform/encoding score
  among formats 0, 4, 6 and 12.  Parses the name table (family/full/PS,
  UTF-16BE platform 3 or ASCII platform 1) with a filename fallback.
  Missing `glyf` on OTTO yields the explicit CFF-deferred error.
  `loca` short/long and `glyf` simple/XY-composite glyphs (F2Dot14
  scale/2x2 transforms, word/byte XY offsets; recursion depth 8,
  1024-contour limit) expand to quadratic contours in font units.  Cmap
  lookup returns 0 for missing/out-of-range glyph IDs.
- **Real fonts**: process-lifetime registry of parsed TTFs retained by
  `CTFontManagerRegisterFontsForURL/Data`.  `CTFontCreateWithNameAndSize`
  matches normalized family/full/PostScript/filename; when nothing
  matches it lazily registers `MB_FONT_PATH` and the standard DejaVu /
  Liberation paths, then returns NULL + error if still unmatched.
  `CTFontCreateWithFilePathAndSize` parses directly.  Real CTFont metrics
  scale hhea ascender/descent(-descender)/lineGap and hmtx advances by
  `size/unitsPerEm`; bitmap metrics stay 7/1/2/6 × scale.
- **Legacy bitmap text**: `CTFontCreateWithName` and
  `CTLineCreateWithString` keep the Wave 2 5x7 face, cell layout, pixel
  fill rectangles, exact bounds and glyph IDs for bitmap fonts.
  `CTLineCreateWithString` on a real TTF builds a real glyph-ID run from
  the cmap instead.
- **Attributed strings**: `mb_ct_attributed_create` decodes UTF-8 into
  scalar cells; per-cell optional font (retained), optional copied
  straight color and underline flag; setters clamp ranges in scalar
  units; deep copy used by framesetters.  `CTLineCreateWithAttributedString`
  builds contiguous equal-attribute runs, map scalars through each run
  font's cmap (bitmap face printable→1..95 else 0), retains fonts and
  computes max run metrics and advance sum.
- **Real glyph draw**: glyph outline contours are transformed to user
  space at the pen/baseline (`size/unitsPerEm`), quadratic segments are
  recursively flattened with 0.05 user-unit tolerance / depth 12, and the
  resulting nonzero path is filled with the antialiased coverage helper
  (current CTM/clip/blend/global alpha).  Run color overrides the context
  fill.  Underline is a filled rect of thickness `max(1, size/14)` user
  units immediately below the baseline over the run advance width.
- **Framesetter**: deep-copies the attributed string at creation.
  `CTFramesetterCreateFrame` uses `CGPathGetBoundingBox` as the frame
  rectangle (non-rectangular paths are not additionally clipped).
  Greedy wrap: whitespace creates break opportunities, an overflow before
  a space drops the space and ends the line, an overflow with a previous
  space rewinds to after that space, an overlong word breaks before the
  current scalar, `\n` forces a line break (blank line for empty
  content), wrapped-line leading spaces are dropped.  Vertical flow:
  first baseline = `maxY - ascent`; next = previous − (descent + leading
  + next ascent); a line is kept only while `baseline - descent >= minY`.
  `CTFrameDraw` draws stored lines at their origin; `CTFrameGetLineCount`
  returns the line count.

---

## 5. Implementation files | lines

(Counts are measured with `wc -l` in the pushed tree; they are filled
from the current files, not guessed.)

| File | Lines | Role |
|---|---:|---|
| `src/mb_cg.h` | 623 | CG contracts, affine/geometry types, context/state/path/color/space/gradient/image/present-hook declarations, internal structs |
| `src/mb_ct.h` | 295 | CT contracts, real-font/attributed/framesetter declarations, internal structs/outline types |
| `src/cg/cg_context.c` | 819 | context lifecycle, state stack, CTM, clip-mask storage, blend modes, rect fill/clear, offscreen create, error state, present hook, CG shim table |
| `src/cg/cg_path.c` | 1016 | path storage/helpers, context path API, cubic flattening, binary scanline fill, AA coverage, clip paths, caps/joins/miter/dash stroke, rect stroke |
| `src/cg/cg_path_obj.c` | 146 | retained CGPath object API and bounding box |
| `src/cg/cg_color.c` | 124 | RGB/gray CGColor objects and color spaces |
| `src/cg/cg_image.c` | 208 | CGImage copy/release, PNG-deferred entry, snapshot, nearest-neighbor draw with CTM inversion |
| `src/cg/cg_gradient.c` | 237 | stop gradients, linear and two-circle radial drawing |
| `src/ct/ct_font.c` | 443 | CGFont/CTFont, real TTF registry/loading, metrics, CT shim table |
| `src/ct/ct_line.c` | 384 | CTLine creation (bitmap/real/attributed), runs, AA glyph drawing, underline, bounds |
| `src/ct/ct_glyphs.c` | 71 | built-in 5x7 ASCII glyph table |
| `src/ct/ct_truetype.c` | 939 | TrueType glyf/cmap/metrics/name parser and outline extraction |
| `src/ct/ct_attributed.c` | 174 | minimal attributed scalar cells/runs |
| `src/ct/ct_framesetter.c` | 185 | CTFramesetter/CTFrame greedy wrap, layout, draw |
| `tests/programs/agent-f/cg_host_test.c` | 1304 | host pixel assertions for all of the above + synthetic TTF + DejaVu |
| `tests/programs/agent-f/agent-f-cg-path.c` | 90 | guest: offscreen/snapshot/CGPath/blend/gray/save |
| `tests/programs/agent-f/agent-f-cg-dash.c` | 87 | guest: caps/joins/miter/bevel/dash/phase |
| `tests/programs/agent-f/agent-f-cg-clip.c` | 72 | guest: clip rect/path/save/ClipToRect |
| `tests/programs/agent-f/agent-f-cg-ctm.c` | 72 | guest: translate/scale/GetCTM/Concat/rotation |
| `tests/programs/agent-f/agent-f-cg-gradient-linear.c` | 79 | guest: linear gradient stops/options/alpha |
| `tests/programs/agent-f/agent-f-cg-gradient-radial.c` | 63 | guest: coaxial radial gradient/options/clamp |
| `tests/programs/agent-f/agent-f-cg-byvalue.c` | 78 | guest: by-value inline transforms |
| `tests/programs/agent-f/agent-f-ct-attributed.c` | 78 | guest: attributed runs/color/underline/font scale |
| `tests/programs/agent-f/agent-f-ct-framesetter.c` | 62 | guest: greedy wrap/origins/vertical clip/copy |
| `tests/programs/agent-f/agent-f-ct-realtext.c` | 247 | guest: synthetic TTF/composite/AA/CFF failure/DejaVu |
| `tests/programs/agent-f/apply_registration.py` | 660 | idempotent shared-file registration (updated for Wave 3) |

---

## 6. Tests

- **Host** `cg-host-test` (gcc): all Wave 2 checks unchanged/byte-exact
  plus: CTM translate/scale/get/restore, save/restore fill+alpha, clip
  rect/save/restore, clip path interior/outside/consumption, retained
  CGPath bbox/transform/add-twice, butt/square caps, miter vs bevel tip
  pixel, dash spans and phase, multiply/screen/plusLighter/copy blend
  modes, RGB/gray color spaces and gray fill, offscreen create/zero/
  snapshot/borrowed/invalid bits/error text, PNG-deferred NULL+error,
  linear gradient pixel values/options/alpha stops, radial gradient
  values/options/radius clamp, attributed color runs/underline delta/
  mixed scale bounds+draw, framesetter wrap to 3 lines/origins/vertical
  clip/NULL+empty path, synthetic TTF registration/glyph map/metrics/
  AA corner 143/edge 191/full/composite count 224/CFF explicit failure,
  and DejaVu Sans real-glyph opaque+partial-alpha coverage when the
  font is installed.
- **Guest** ten compiled ARM64 Mach-O programs (manifest entries O2)
  run through the existing clang loop: each gets one output PASS and one
  interpreter/JIT differential PASS.  Each program prints an FNV-1a
  checksum of its final pixel buffer (`OK <name> fnv=<hex>`) so the
  differential covers the whole buffer.  Measured increment: **+20
  PASS** (10 output + 10 differential) and **+10 comparisons** over the
  baseline suite (the host block keeps its single PASS).  Guest tests are
  built with -fno-vectorize/-fno-slp-vectorize so they use scalar
  instructions the arm64 engine implements.
- **Registration**: `apply_registration.py` remains idempotent and
  fails loudly on moved anchors.

---

## 7. CI result

Branch validation (branch-only workflow, removed before PR) measured on
`feat/agent-f-wave3-cg-ct` at commit `a90c124`, run
https://github.com/CDRchickenpasty/MacBridge/actions/runs/50949200815:
**validate job 157284108388 success (2m 44s)** and **fresh-base job
157284109103 success (2m 13s)**.

- `Apply registration and check idempotence`: `--check` before apply
  listed the expected `would patch` anchors, apply patched them,
  `--check` after apply reported only `(already applied)`, and the second
  apply printed only `ok ... (already applied)` / `registration applied
  successfully`.  Registration audit on base
  `054dec2ee6c3481bc109e106cdce5344dc77dcd4`:
  - manifest entries: all ten `agent-f-*` names count 1;
  - Makefile: each of the five new source files count 1;
  - tests/run.sh: each of the five new source files count 3 (build
    sources, ObjC bridge host-check list, agent-F host block);
  - shims.c: `mb_cg.h`, `mb_ct.h`, `mb_cg_shim_lookup`,
    `mb_ct_shim_lookup`, `mb_cg_shim_call`, `mb_ct_shim_call` each
    count 1 (no duplicate include or lookup/call lines);
  - ci.yml: `py_compile` line 222 already contains
    `tests/programs/agent-f/apply_registration.py` (count 1), `322`
    count 0 (no gate rewrite) — exact ci.yml diff is `+0/-0`.
  - quoted `--check` output: every F anchor reports
    `ok ... (already applied)` (Makefile SRCS/HDRS, tests/run.sh
    build/ObjC-bridge/host-list, build-clang fallback/no-vectorize
    flags, manifest Wave 2/3 entries, shims.c includes/lookup/call,
    ci.yml Python syntax additive, ARCHITECTURE/COMPATIBILITY/CHANGELOG/
    ROADMAP Wave 2 + Wave 3 blocks).
- `Warning-clean builds (gcc and clang)`: both compilers built the loader
  with `-O2 -Wall -Wextra -Wno-unused-parameter -Werror` (no warnings),
  the host `cg-host-test` built with `-Werror` and printed
  `OK cg-host-test`.
- `Run full suite (gcc + clang)` (Xvfb `:99`, `MB_APPKIT_TESTS=1`,
  `MB_FONT_PATH=.../DejaVuSans.ttf`, clang/ld64.lld guest programs):
  - gcc: **Passed: 322  Failed: 0  Skipped: 0**, **comparisons: 117**;
  - clang: **Passed: 322  Failed: 0  Skipped: 0**, **comparisons: 117**.
- New F test accounting (measured, not inferred): baseline main
  `054dec2` is **302 PASS / 107 comparisons / 0 failed / 0 skipped**.
  F adds ten guest programs, each producing one output PASS and one
  interpreter/JIT differential PASS, plus one comparison: **+20 PASS and
  +10 comparisons** (N_F = 10 guest programs / 20 new PASS; M_F = 10 new
  comparisons).  The host block keeps its single PASS (no net change).
  Folded branch gate (coordinator-owned): **Passed >= 322 /
  comparisons >= 117**, 0 failed, 0 skipped.  F's `apply_registration.py`
  does not rewrite any count gate or package line in `ci.yml`; the base
  ci.yml still carries the Wave 2 folded gate (302/107) which the
  coordinator updates on integrated main.
- `fresh-base` job (157284109103): re-validation on
  `054dec2ee6c3481bc109e106cdce5344dc77dcd4` + F-owned files +
  `apply_registration.py` (Wave 1+2 integration already on base): the
  four registration commands (`--check` -> apply -> `--check` -> apply)
  were idempotent, no duplicate entries were found, and `tests/run.sh`
  reported **Passed: 322  Failed: 0  Skipped: 0**, **fresh comparisons:
  117**.
- **PR #28 opened** (`feat/agent-f-wave3-cg-ct` -> `main`, head `0d5ef16`,
  run https://github.com/CDRchickenpasty/MacBridge/actions/runs/50950413908):
  26 files changed, `+7009/-356`, branch-only workflow absent.  **Shared
  CI on the unregistered PR head: 1 passed, 14 failed, 0 skipped**
  (`ShellCheck + Python syntax` passed; every build/test job failed with
  exit code 2).  The failure is the coordinator-owned shared registration
  not yet applied to the branch tree: the base Makefile lists only the
  Wave 2 seven CG/CT sources, so `make` fails at `Makefile:28`
  (`build/mb-loader`) with undefined references to
  `mb_ct_ttf_retain/release/lookup_glyph/glyph_outline/...`,
  `mb_ct_attributed_*`, `CTFramesetter*`/`CTFrame*`,
  `mb_cg_*`/`CGPath*`/`CGGradient*`; `make: *** [Makefile:28:
  build/mb-loader] Error 1`.  The Clang+ARM64 job never reached
  `tests/run.sh`, so the stale current-branch gate
  `.github/workflows/ci.yml:126-127` (`$2 >= 302`, `-eq 107`) was not
  reached either; the coordinator owns registration and
  `ci.yml` gate rewrites (expected folded 322/117 after
  `apply_registration.py`).  With registration applied, the branch/fresh
  validation runs above are 322/0/0 and 117 comparisons.


---

## 8. Known gaps

- DF3.1 CFF (`OTTO`) outlines deferred (explicit load failure); composite
  point-matching (non-XY args) is approximated at offset (0,0); no
  hinting, kerning, shaping, ligatures, bidi, variable fonts or CFF2.
- DF3.2 PNG decoding deferred (`CGImageCreateWithPNGData` NULL + last
  error, never a wrong image; no PNG test).
- DF3.4 shadows deferred (no `CGContextSetShadow*` exports).
- Anti-aliased coverage applies to real-glyph fills, clip masks,
  `CGContextClip`, underline and gradient/rect clears via the coverage
  helper; Wave 2 binary `FillPath`/`StrokePath`, rect fills and bitmap
  text keep pixel-center binary coverage for exact compatibility.
- Frame paths are treated as their bounding rectangle (no arbitrary-path
  clipping or non-rectangular frame shapes); left alignment only; no
  paragraph styles, hyphenation or trailing-space trimming beyond the
  documented wrap rules.
- Attributed string locations/lengths are Unicode scalar offsets, not
  UTF-16 units; one built-in bitmap face for all legacy names.
- Pointer-form ABI only for CG/CT; agent A's FP-register adapter is the
  documented bridge for Apple by-value callers (no `arm64.c` edit).
- `CGBitmapContextCreate` is six-word (device RGB implicit) to fit the
  x0..x5 shim; `mb_cg_last_error()` returns a host pointer, so guest
  code checks `mb_cg_has_error()` instead of dereferencing it (host
  pointer outside guest memory segments trips the interpreter's
  `mem_ok`).  Agent-f guest tests are compiled with `-fno-vectorize
  -fno-slp-vectorize` (via the registration script) because the shared
  arm64 engine lacks some auto-vectorized NEON/FCSEL forms; host and
  loader code are unaffected.
- No CoreAnimation/Metal/Quartz/ICC/CMYK/compressed image formats or
  CoreGraphics/CoreText framework dylibs/ObjC toll-free bridging;
  symbols resolve only through the mb-loader shim tables.

---

## 9. apply_registration.py requests

`python3 tests/programs/agent-f/apply_registration.py [--check] [root]`
is idempotent and fails loudly on moved anchors.  It performs:

1. `Makefile`: adds the twelve `src/cg/*.c` + `src/ct/*.c` sources to
   `SRCS` (before `src/main.c`) and `src/mb_cg.h`/`src/mb_ct.h` to
   `HDRS`; ensures `$(dir $@)` in the object rule.
2. `tests/run.sh`: upgrades the build source line, the ObjC bridge
   host-check source list, and the agent F host-test compile block to
   all twelve Wave 3 sources (in place for a Wave 2 tree; fresh trees
   get the new block inserted before the final summary).  The host block
   still emits one PASS.
3. `tests/programs.manifest`: appends the ten new `O2` guest entries
   under a Wave 3 header.
4. `scripts/build-clang-programs.sh`: keeps the existing agent-f source
   fallback and inserts an agent-f-only `-fno-vectorize
   -fno-slp-vectorize` flags case so guest tests use scalar instructions
   the arm64 engine implements (the engine has no FCSEL/MOVI-style NEON
   coverage in this tree; no shared `arm64.c` edit).
5. `src/shims.c`: keeps the Wave 2 CG/CT lookup/call wiring (new function
   pointers live in the CG/CT shim tables).
6. `.github/workflows/ci.yml`: **additive/non-gating only** — appends
   `tests/programs/agent-f/apply_registration.py` to the Python syntax
   line if absent (Wave 2 style; the line transform tolerates other
   scripts on the same line).  On main `054dec2` the line already reads
   `        run: python3 -m py_compile scripts/gen-fixtures.py src/macho_parse.py tests/programs/agent-f/apply_registration.py`
   (Wave 2), so the exact ci.yml diff is **empty**: `+0/-0` lines.  The
   script performs no count-gate or package-line rewrites; the coordinator
   sets the final folded gate (expected 322/117 for this branch) and owns
   `ci.yml`.
7. Docs: Wave 3 ARCHITECTURE, COMPATIBILITY, CHANGELOG and ROADMAP
   blocks (Wave 2 blocks stay as-is).

No edits are made to `src/appkit/*`, `src/cf/*`, `src/app_bundle.c`,
`mb_appkit.h`, `mb_cf.h`, `src/objc_*`, `src/foundation/*`, `arm64.c`,
`thread*`, `mach_ipc.c`, `dyld*` or other agents' files.  The branch-only
`.github/workflows/agent-f-wave3.yml` validation workflow is removed
before opening the PR.

---

## 10. Downstream readiness

- **D/X11 present hook**: unchanged Wave 2 contract (`mb_cg_present_hook_t`,
  `mb_cg_set_present_hook`, `mb_cg_get_present_hook`, `mb_cg_present`);
  contexts from `CGBitmapContextCreate` may also be presented once D
  installs a hook.  No D file was edited.
- **AppKit/ObjCApp**: all Wave 3 CG/CT exports resolve through
  `mb_shim_lookup` (the CG/CT tables are checked before data symbols and
  `src/app_bundle.c`'s combined lookup calls `mb_shim_lookup` first).
  An ObjC/Cocoa app can create an offscreen context, snapshot it, draw
  clipped/dashed/stroked paths, gradients and attributed frames with a
  real TTF font, using the pointer-form declarations in `mb_cg.h` /
  `mb_ct.h`.
- **Agent A adapter**: the by-value classes in section 3 are the
  contract for translating Apple-compiled FP-register call sites to the
  pointer-form core; inline pure-math helpers already provide by-value
  struct construction/evaluation in guest code.
