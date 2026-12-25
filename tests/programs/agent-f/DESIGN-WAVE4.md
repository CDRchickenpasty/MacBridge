# Agent F Wave 4 design and sign-off report — CFF, PNG, shadows, kerning

Branch: `feat/agent-f-wave4-fonts-png-shadows` off `origin/main` `4bae21b`.
F owns `src/cg/*`, `src/ct/*`, `src/mb_cg.h`, `src/mb_ct.h`,
`tests/programs/agent-f/*` and `apply_registration.py`; shared files are
patched only by the registration script.  No `arm64.c`, `shims.c`, or
other agent files are edited on the branch.

## 1. DF4.1..DF4.4 proposals and signoff

Signoff recorded before T4 implementation: **DF4.1 (a), DF4.2 (a),
DF4.3 (a), DF4.4 (a) approved as recommended.**

- **DF4.1 CFF (a): own Type 2 charstring interpreter.**  Parse the
  OpenType `CFF ` table (Header, Name/Top DICT/String/Global Subr INDEX,
  CharStrings INDEX, Private DICT + local Subrs, FDArray/FDSelect for
  CID-keyed fonts) and interpret Type 2 charstrings to cubic contours.
  Keep the TrueType `glyf` parser unchanged for TTF fonts.  Unsupported
  or malformed CFF features (seac/endchar-with-4-args, invalid INDEX or
  charstring, missing Subrs, bad stack) fail explicitly with a quoted
  error; no external font library or license check is needed.
  System font discovery adds common CFF/OTTO paths (Linux URW
  `opentype/urw-base35` and macOS system font paths) in addition to
  `MB_FONT_PATH` and the existing DejaVu/Liberation paths.
- **DF4.2 PNG (a): own zlib inflate + PNG decoder.**  Support 8-bit
  gray (type 0), RGB (2), gray+alpha (4) and RGBA (6), filters 0..4
  (None/Sub/Up/Average/Paeth), no interlace.  Inflate supports stored,
  fixed-Huffman and dynamic-Huffman deflate blocks.  `CGImageCreateWithPNGData`
  decodes to a premultiplied RGBA8888 CGImage; a minimal
  `CGImageSource` returns the same image.  Invalid/unsupported PNGs
  return NULL with `mb_cg_last_error()`.  No external libpng/zlib.
- **DF4.3 Shadows (a): box-blur approximation.**  `CGContextSetShadow`
  and `CGContextSetShadowWithColor` keep offset/blur/color in the
  graphics state.  A drawing operation is rendered into an internal RGBA
  layer; its alpha is offset and blurred with one separable box pass of
  radius `ceil(blur)` pixels (blur 0 = hard offset shadow), clipped to
  the shadow bounding box + clip mask, then content and shadow are
  composited into the destination.  Documented approximation, not a
  Gaussian; shadow color alpha/global alpha/blend mode/clip apply.
- **DF4.4 Kerning (a): legacy `kern` table only.**  Parse horizontal
  format 0 pair subtables (TrueType version 0 and Apple version 1
  layouts) into sorted `(left,right)->value` font-unit pairs, apply the
  value in CTLine width and drawing cursor advance for adjacent glyphs
  in the same real-font run.  GPOS PairPos is not parsed (documented);
  bitmap text and fonts without `kern` stay unchanged.

## 2. T1 inventory (Wave 4 surface)

```c
const char *name = "NimbusSans-Regular.otf";
CTFontRef f = CTFontCreateWithFilePathAndSize("/usr/share/fonts/opentype/urw-base35/NimbusSans-Regular.otf", &(CGFloat){ 24 });
CTLineRef line = CTLineCreateWithString(f, "AV");
CGFloat w = 0; CTLineGetTypographicBounds(line, 0, 0, 0, &w); /* kerned */
CGImageRef png = CGImageCreateWithPNGData(png_bytes, png_len);
CGImageSourceRef src = CGImageSourceCreateWithData(png_bytes, png_len);
CGImageRef png2 = CGImageSourceCreateImageAtIndex(src, 0);
CGContextSetShadowWithColor(ctx, &(CGSize){ 4, 4 }, &(CGFloat){ 2 }, shadow);
CGContextFillRect(ctx, &rect);
```

New exports are pointer-form (six x-registers/RAX); no struct returns.
Symbols: `CGImageSourceCreateWithData`, `CGImageSourceCreateImageAtIndex`,
`CGImageSourceGetCount`, `CGImageSourceRelease`; changed behavior:
`CGImageCreateWithPNGData`; `CGContextSetShadow`, `CGContextSetShadowWithColor`;
`CTFontGetKerningForGlyphs` (returns 1 when a kern pair exists, writes
userspace value through the out pointer).  Existing Wave 3 CG/CT exports
are unchanged.

## 3. A Wave 4 coordination list

New symbols are pointer-form and need A's by-value adapter only where
Apple's spelling differs: `CGContextSetShadow(ctx, const CGSize *offset,
const CGFloat *blur)` / `CGContextSetShadowWithColor(ctx, const CGSize *,
const CGFloat *, CGColorRef)` (Apple passes by-value CGSize/CGFloat);
`CGImageCreateWithPNGData` keeps pointer+length; `CGImageSource*` are
pointer-form; `CTFontGetKerningForGlyphs(font, left, right, out)` is
pointer-form (own helper).  No `arm64.c` or `shims.c` edit by F.

## 4. Implementation

New F files: `src/ct/ct_cff.c` (CFF parser + Type 2 interpreter),
`src/cg/cg_png.c` (inflate + PNG + CGImageSource),
`src/cg/cg_shadow.c` (shadow layer/box blur); modified F files:
`src/ct/ct_truetype.c` (CFF table hookup, kern table), `src/ct/ct_line.c`
(cubic outline flatten, kerning), `src/ct/ct_font.c` (CFF system font
paths, kern query), `src/cg/cg_context.c` (shadow state/save-restore and
shim entries), `src/cg/cg_image.c`, `src/cg/cg_gradient.c`,
`src/cg/cg_path.c` (shadow group hooks), `src/mb_cg.h`, `src/mb_ct.h`.

## 5. Tests

Host `cg_host_test.c` adds synthetic CFF/OTTO glyph rendering, synthetic
PNG builders for gray/RGB/RGBA with filters 0..4, shadow offset/blur
pixel checks, and synthetic TTF kern pair width/draw checks.  New guest
programs: `agent-f-ct-cff`, `agent-f-cg-png`, `agent-f-cg-shadow`,
`agent-f-ct-kerning`; existing F tests stay green; agent-f guest tests
keep `-fno-vectorize -fno-slp-vectorize`.  Expected N_F = +8 PASS,
M_F = +4 comparisons; branch gate >= 429 / 163.

## 6. Known gaps after Wave 4

CFF `seac` (4-arg endchar) and subr quirks fail explicitly; PNG palette
(type 3), 16-bit, tRNS, interlace and CRC validation are not supported
(explicit error for unsupported color types/bit depths); shadows use a
single box-blur approximation (no Gaussian, no shadow-only raster
outside the operation layer); kerning is legacy `kern` format 0 only
(no GPOS/kern format 2/3); by-value call sites still need agent A's
adapter; no CoreAnimation/Metal/ICC/CMYK.

## 7. Files changed (F-owned)

| File | Lines | Change |
|---|---:|---|
| `src/ct/ct_cff.c` | 1735 | new: CFF 1.x parser + Type 2 charstring interpreter (line/cubic contours, local/global subrs, CID FDArray/FDSelect, explicit seac/operator errors) |
| `src/cg/cg_png.c` | 753 | new: zlib inflate (stored/fixed/dynamic), PNG decoder (8-bit gray/RGB/gray+alpha/RGBA, filters 0..4), CGImageSource |
| `src/cg/cg_shadow.c` | 214 | new: shadow gstate setters, internal layer, separable box blur, shadow/content composite |
| `src/mb_cg.h` | 683 | Wave 4 PNG/CGImageSource/shadow declarations, shadow state fields, internal hooks |
| `src/mb_ct.h` | 322 | cubic segment fields, CFF/kern internal hooks, `CTFontGetKerningForGlyphs` |
| `src/cg/cg_context.c` | 850 | shadow init/free/save/restore, FillRect shadow wrap, CGImageSource/shadow shim entries |
| `src/cg/cg_path.c` | 1022 | FillPath/StrokePath/StrokeRect shadow wrap |
| `src/cg/cg_image.c` | 209 | DrawImage shadow wrap; PNG entry point moved to `cg_png.c` |
| `src/cg/cg_gradient.c` | 241 | linear/radial gradient shadow wrap |
| `src/ct/ct_truetype.c` | 1114 | CFF table hookup, legacy kern parser/lookup, cubic control transform/init |
| `src/ct/ct_line.c` | 450 | cubic flattening, kern width/cursor, CTLineDraw shadow wrap |
| `src/ct/ct_font.c` | 463 | CFF system font paths, `CTFontGetKerningForGlyphs` + shim entry |
| `tests/programs/agent-f/cg_host_test.c` | 2347 | Wave 4 host checks (CFF, PNG, shadows, kerning) |
| `tests/programs/agent-f/agent-f-ct-cff.c` | 366 | new guest test |
| `tests/programs/agent-f/agent-f-cg-png.c` | 309 | new guest test |
| `tests/programs/agent-f/agent-f-cg-shadow.c` | 138 | new guest test |
| `tests/programs/agent-f/agent-f-ct-kerning.c` | 235 | new guest test |
| `tests/programs/agent-f/apply_registration.py` | 778 | Wave 4 source lists, manifest, docs blocks, idempotent line-token upgrade |
| `tests/programs/agent-f/DESIGN-WAVE4.md` | - | this report |

## 8. Verification results

Temporary branch workflow `.github/workflows/agent-f-wave4.yml` (removed
before handoff) at code commit `9949f0c`, run
https://github.com/CDRchickenpasty/MacBridge/actions/runs/51718530364:

- **validate job 159879321713 success (5m 15s)**: gcc and clang
  `-Werror` loader builds clean; host `cg-host-test` builds with
  `-Werror` and prints `OK cg-host-test`; full suite with gcc:
  **Passed: 429  Failed: 0  Skipped: 0**, **163 comparisons**; full
  suite with clang: **Passed: 429  Failed: 0  Skipped: 0**, **163
  comparisons**.
- **fresh-base job 159879321922 success (2m 26s)**: base `4bae21b`
  overlaid with F-owned `src/cg`, `src/ct`, `src/mb_cg.h`, `src/mb_ct.h`
  and `tests/programs/agent-f` then `apply_registration.py`:
  `--check` -> apply -> `--check` -> apply idempotent (second apply
  printed only `ok ... (already applied)`); manifest entries
  `agent-f-ct-cff`, `agent-f-cg-png`, `agent-f-cg-shadow`,
  `agent-f-ct-kerning` count 1 each; `src/cg/cg_png.c`,
  `src/cg/cg_shadow.c`, `src/ct/ct_cff.c` count 1 in `Makefile` and 3 in
  `tests/run.sh`; gcc `-Werror` build clean; full suite **Passed: 429
  Failed: 0  Skipped: 0**, **fresh comparisons: 163** (gate 429/163
  satisfied).
- `ci.yml` diff on `4bae21b` is unchanged (the additive `py_compile`
  line already names this script).
- Delta vs baseline 421/159: **N_F = +8 PASS** (four guest tests x
  output + interpreter/JIT differential), **M_F = +4 comparisons**; the
  host block keeps its single PASS. Branch gate **429/163** satisfied.

## 9. Registration and integration notes

`apply_registration.py` adds `cg_png.c`, `cg_shadow.c`, `ct_cff.c` to
`Makefile` SRCS, the `tests/run.sh` single-line build, the ObjC-bridge
host-check list and the agent-F host block (the multi-line lists use an
idempotent line-token helper), adds the four Wave 4 manifest entries and
Wave 4 docs blocks (ARCHITECTURE, COMPATIBILITY, CHANGELOG, ROADMAP),
and keeps the `ci.yml` edit additive.  F edits no shared file directly:
`src/arm64.c` and `src/shims.c` stay untouched on the branch; the new CG
exports are in the `cg_context.c` shim table and the new CT export is in
the `ct_font.c` shim table (the existing Wave 3 `shims.c` lookup/call
wiring resolves them).

Agent A Wave 4 by-value adapter coordination: `CGImageSourceCreateWithData`,
`CGImageSourceCreateImageAtIndex`, `CGImageSourceGetCount`,
`CGImageSourceRelease`, changed `CGImageCreateWithPNGData`,
`CGContextSetShadow`, `CGContextSetShadowWithColor`,
`CTFontGetKerningForGlyphs` are all pointer-form; Apple's by-value
`CGSize`/`CGFloat` arguments on `CGContextSetShadow`/
`SetShadowWithColor` need A's adapter.

## 10. Known gaps after Wave 4

- CFF: CFF2 is not supported; charset/encoding tables are not parsed
  (OpenType cmap supplies glyph IDs); a CID subfont FontMatrix replaces
  (does not concatenate) the top-level matrix; `seac` (4-arg endchar),
  unknown/reserved charstring operators, malformed INDEX/DICT/charstrings
  and missing subrs fail explicitly (`mb_cg_last_error()` at load;
  glyph outline failure returns 0 and draws nothing).  Optional URW
  Nimbus Sans system-font checks run when the font is installed; the
  synthetic OTTO fixtures always exercise CFF parsing/outlines.
- PNG: palette (type 3), 16-bit, tRNS and interlaced PNGs fail explicitly;
  chunk CRCs are bounds-checked but not CRC-validated; unknown ancillary
  chunks are ignored; zlib preset dictionaries are unsupported;
  decompressed data is capped at 16 MB.
- Shadows: single separable box-blur of radius `ceil(blur)` capped at 64
  px (not a Gaussian), clamp-to-edge sampling, no shadow-only raster
  outside the operation layer, context-sized layer; shadow is clipped
  when composited.
- Kerning: legacy `kern` format 0 horizontal pairs only (TrueType v0 and
  Apple v1 layouts); no GPOS PairPos, kern formats 2/3 or cross-run
  kerning; bitmap face unaffected.
- ABI: Wave 4 symbols stay pointer-form; Apple by-value call sites need A's
  Wave 4 adapter; no CoreAnimation/Metal/ICC/CMYK.
