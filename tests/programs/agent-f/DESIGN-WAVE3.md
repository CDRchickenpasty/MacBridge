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
`head`, `maxp`, `hhea`, `hmtx`, `loca`, `glyf`, `cmap` (format 4, 6 and
12).  Simple and compound glyphs are expanded to quadratic contours;
TrueType quadratic curves are flattened into line segments; coverage is
4x4-quality (4 sub-scanlines per pixel row, analytic horizontal overlap)
and 8-bit.  CFF (`OTTO`) outlines are **deferred**: an OTTO font fails to
load with an explicit error, it is never silently drawn as bitmap text.
`fontTools`/FreeType are not used and the FreeType license check is N/A
(DF3.6 option (a)).

### DF3.2 — PNG decoding

**Proposal: (c) defer PNG with an explicit failure API.**  Rationale: the
in-app and AppKit paths need RGBA8888 images; compressed decode is a
separate risk.  `CGImageCreateWithPNGData` always returns NULL and sets
a process-global last error (`mb_cg_last_error`), never a wrong image.
No PNG success path or test is claimed.  Existing
`CGImageCreateWithRGBA` remains the supported image entry point.

### DF3.3 — attributed strings and frame layout

**Proposal: (a) minimal attributed font/color/underline runs with greedy
word wrapping and a minimal CTFramesetter/CTFrame.**  Rationale: a real
app must draw styled text and wrapped paragraphs.  Strings are UTF-8; run
locations/lengths are Unicode scalars (not UTF-16).  Attributes are font
(`CTFontRef`, real or bitmap), foreground color (`CGColorRef`) and single
underline.  Wrapping is greedy: whitespace is a break opportunity,
overlong words break at character boundaries, `\n` forces a line break;
frame paths are treated as their bounding rectangle.  No paragraph
styles, alignment beyond left, hyphenation, bidi or shaping.

### DF3.4 — gradients and shadows

**Proposal: (a) linear and radial gradients implemented; minimal
shadow support deferred.**  Rationale: gradients are self-contained and
pixel-verifiable; a correct blur shadow needs an offscreen group and
blur policy that would broaden the risk.  Both `CGGradient` linear and
two-circle radial gradients are supported with stop locations, global
alpha and blend mode.  `CGContextSetShadow`/`SetShadowWithColor` are
**not** claimed in Wave 3.

### DF3.5 — by-value symbol ABI

**Proposal: (a) keep the pointer-form core, publish the Apple by-value
symbol aliases and document the adapter contract for agent A.**  The
existing exports stay pointer-form (xA/A986): x0-x5 and RAX only.
Apple-compiled code that calls the by-value spellings (`CGRect` in
v0-v3, `double` in d0-d7, `CGPoint` in v0-v1/returns in v0-v1) cannot
use the x0..x5 dispatcher directly; agent A's FP-register adapter must
translate a by-value call into the pointer-form core (and back for
by-value returns).  F publishes the exact FP argument/return classes in
section 3 and adds *no* code to `arm64.c`/`shims.c` (except the
scripted shim table hookup).

### DF3.6 — FreeType license

**Proposal: (a) no vendored FreeType, license check N/A.**  Only
`src/ct/ct_truetype.c` is used, written for this project.

---

## 2. T1 inventory

(placeholder; filled by the implementation summary below)

## 3. T3 manifest and by-value ABI classes

(placeholder)

## 4. Design summary

(placeholder)

## 5. Implementation files | lines

(placeholder)

## 6. Tests

(placeholder)

## 7. CI result

(placeholder)

## 8. Known gaps

- DF3.1 CFF (`OTTO`) outlines deferred (explicit load failure).
- DF3.2 PNG decoding deferred (explicit NULL + last error).
- DF3.4 shadows deferred (explicitly not claimed; no setters exported).
- No shaping, ligatures, bidi, kerning, UTF-16 offsets, or alignment
  other than left in attributed layout.
- Pointer-form ABI only for CGs/CT; agent A's FP-reg adapter is the
  documented bridge for Apple by-value callers (no `arm64.c` edit).

## 9. apply_registration.py requests

(placeholder)

## 10. Downstream readiness

(placeholder)
