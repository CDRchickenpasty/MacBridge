#!/usr/bin/env python3
r"""Apply agent F's registration requests to a coordinator-owned MacBridge tree.

Usage:
    python3 tests/programs/agent-f/apply_registration.py [--check] [repo-root]

Agent F owns src/cg/*, src/ct/*, src/mb_cg.h, src/mb_ct.h,
tests/programs/agent-f/* and this script.  Shared files (Makefile,
tests/run.sh, tests/programs.manifest, scripts/build-clang-programs.sh,
src/shims.c, .github/workflows/ci.yml and the docs) are patched only here.
Every edit is anchored on exact existing text and fails loudly when the
tree has moved on.  The script is idempotent: if the marker/replacement is
already present the edit is skipped.  --check is a dry run that fails only
when an edit is neither applied nor applicable.

Registration order: F composes after A-D.  Its anchors target the tree at
045fc0d (A-D registered); in particular the host test block is inserted
before the final summary, after agent D's AppKit block.  Wave 3 keeps the
idempotent anchors and also upgrades the Wave 2 host/ObjC source lists in
place on 054dec2.  The ci.yml edit is additive/non-gating only: it appends
this script to the Python syntax list like Wave 2 (on 054dec2 that line
already contains it, so the ci.yml diff is empty).  Count gates and font
packages are owned by the coordinator; F does not rewrite them.
"""
import os
import sys

CHECK = False


def read_text(path):
    with open(path, "r", encoding="utf-8") as f:
        return f.read()


def write_text(path, text):
    if not CHECK:
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)


def replace_once(path, old, new, label):
    text = read_text(path)
    if new in text:
        print(f"ok {path}: {label} (already applied)")
        return
    count = text.count(old)
    if count != 1:
        raise SystemExit(
            f"{path}: anchor for {label} found {count} times "
            "(neither old nor new state matches)"
        )
    write_text(path, text.replace(old, new, 1))
    print(f"{'would patch' if CHECK else 'patched'} {path}: {label}")


def edit_line_merge(path, predicate, transform, label):
    lines = read_text(path).splitlines(keepends=True)
    hits = [i for i, line in enumerate(lines) if predicate(line)]
    if len(hits) != 1:
        raise SystemExit(
            f"{path}: line anchor for {label} found {len(hits)} times "
            "(neither old nor new state matches)"
        )
    i = hits[0]
    old = lines[i]
    new = transform(old)
    if new == old:
        print(f"ok {path}: {label} (already applied)")
        return
    lines[i] = new
    write_text(path, "".join(lines))
    print(f"{'would patch' if CHECK else 'patched'} {path}: {label}")


def insert_before(path, anchor, insert, marker, label):
    text = read_text(path)
    if marker in text:
        print(f"ok {path}: {label} (already applied)")
        return
    count = text.count(anchor)
    if count != 1:
        raise SystemExit(
            f"{path}: anchor for {label} found {count} times "
            "(neither old nor new state matches)"
        )
    write_text(path, text.replace(anchor, insert + anchor, 1))
    print(f"{'would patch' if CHECK else 'patched'} {path}: {label}")


def insert_after(path, anchor, insert, marker, label):
    text = read_text(path)
    if marker in text:
        print(f"ok {path}: {label} (already applied)")
        return
    count = text.count(anchor)
    if count != 1:
        raise SystemExit(
            f"{path}: anchor for {label} found {count} times "
            "(neither old nor new state matches)"
        )
    write_text(path, text.replace(anchor, anchor + insert, 1))
    print(f"{'would patch' if CHECK else 'patched'} {path}: {label}")


def append_once(path, block, marker, label):
    text = read_text(path)
    if marker in text:
        print(f"ok {path}: {label} (already applied)")
        return
    write_text(path, text.rstrip("\n") + "\n\n" + block)
    print(f"{'would patch' if CHECK else 'patched'} {path}: {label}")


def ensure_lines_before(path, anchor, lines, label):
    """Insert each missing line before anchor (no duplicate if the line is
    already present anywhere in the file)."""
    text = read_text(path)
    existing = {line.strip() for line in text.splitlines()}
    missing = [line for line in lines if line.strip() not in existing]
    if not missing:
        print(f"ok {path}: {label} (already applied)")
        return
    count = text.count(anchor)
    if count != 1:
        raise SystemExit(
            f"{path}: anchor for {label} found {count} times "
            "(neither old nor new state matches)"
        )
    insert = "\n".join(missing) + "\n"
    write_text(path, text.replace(anchor, insert + anchor, 1))
    print(f"{'would patch' if CHECK else 'patched'} {path}: {label}")


def ensure_manifest(path, header, entries):
    text = read_text(path)
    present = set()
    for line in text.splitlines():
        stripped = line.strip()
        if stripped and not stripped.startswith("#"):
            present.add(stripped.split()[0])
    missing = [e for e in entries if e.split()[0] not in present]
    if not missing:
        print(f"ok {path}: agent F manifest entries (already applied)")
        return
    if CHECK:
        print(f"would patch {path}: agent F manifest entries {missing}")
        return
    with open(path, "a", encoding="utf-8") as f:
        if header not in text:
            f.write("\n" + header + "\n")
        for entry in missing:
            f.write(entry + "\n")
    print(f"patched {path}: agent F manifest entries {missing}")


def add_line_tokens(path, anchor, tokens, label):
    """Append any missing tokens to every line containing anchor, before a
    trailing line-continuation backslash.  Idempotent; fails when anchor is
    absent."""
    lines = read_text(path).splitlines(keepends=True)
    hits = 0
    changed = False
    for i, line in enumerate(lines):
        if anchor not in line:
            continue
        hits += 1
        missing = [t for t in tokens if t not in line]
        if not missing:
            continue
        body = line.rstrip("\n")
        newline = "\n" if line.endswith("\n") else ""
        cont = body.endswith("\\")
        if cont:
            body = body[:-1].rstrip()
        body = body + " " + " ".join(missing) + (" \\" if cont else "")
        lines[i] = body + newline
        changed = True
    if hits == 0:
        raise SystemExit(f"{path}: anchor for {label} not found")
    if changed:
        write_text(path, "".join(lines))
        print(f"{'would patch' if CHECK else 'patched'} {path}: {label}")
    else:
        print(f"ok {path}: {label} (already applied)")


def main():
    global CHECK
    root = None
    for arg in sys.argv[1:]:
        if arg == "--check":
            CHECK = True
        elif arg.startswith("-"):
            raise SystemExit(f"unknown option: {arg}")
        elif root is None:
            root = arg
        else:
            raise SystemExit(f"unexpected argument: {arg}")
    root = os.path.abspath(root if root is not None else ".")
    p = lambda *parts: os.path.join(root, *parts)
    f_srcs = (
        "src/cg/cg_context.c src/cg/cg_path.c src/cg/cg_path_obj.c "
        "src/cg/cg_color.c src/cg/cg_image.c src/cg/cg_gradient.c "
        "src/cg/cg_png.c src/cg/cg_shadow.c "
        "src/ct/ct_font.c src/ct/ct_line.c src/ct/ct_glyphs.c "
        "src/ct/ct_truetype.c src/ct/ct_cff.c src/ct/ct_attributed.c "
        "src/ct/ct_framesetter.c"
    )

    # 1. Makefile: build the CG/CT implementation into mb-loader.
    def add_srcs(line):
        missing = [t for t in f_srcs.split() if t not in line]
        if not missing:
            return line
        idx = line.find("src/main.c")
        if idx < 0:
            raise SystemExit("Makefile SRCS has no src/main.c anchor")
        return line[:idx] + " ".join(missing) + " " + line[idx:]

    edit_line_merge(
        p("Makefile"),
        lambda l: l.startswith("SRCS :="),
        add_srcs,
        "Makefile SRCS",
    )

    def add_hdrs(line):
        missing = [t for t in ("src/mb_cg.h", "src/mb_ct.h") if t not in line]
        if not missing:
            return line
        body = line.rstrip("\n")
        if body.endswith("\\"):
            body = body[:-1].rstrip()
            return body + " " + " ".join(missing) + " \\\n"
        return body + " " + " ".join(missing) + "\n"

    edit_line_merge(
        p("Makefile"),
        lambda l: l.startswith("HDRS :="),
        add_hdrs,
        "Makefile HDRS",
    )
    replace_once(
        p("Makefile"),
        "build/obj/%.o: src/%.c $(HDRS)\n\t@mkdir -p build/obj\n",
        "build/obj/%.o: src/%.c $(HDRS)\n\t@mkdir -p $(dir $@)\n",
        "Makefile object directory rule",
    )

    # 2. tests/run.sh: host build source list, ObjC bridge host-check list,
    #    and the agent F host pixel-test hook.
    run_srcs = (
        '"$HERE/src/cg/cg_context.c" "$HERE/src/cg/cg_path.c" '
        '"$HERE/src/cg/cg_path_obj.c" "$HERE/src/cg/cg_color.c" '
        '"$HERE/src/cg/cg_image.c" "$HERE/src/cg/cg_gradient.c" '
        '"$HERE/src/cg/cg_png.c" "$HERE/src/cg/cg_shadow.c" '
        '"$HERE/src/ct/ct_font.c" "$HERE/src/ct/ct_line.c" '
        '"$HERE/src/ct/ct_glyphs.c" "$HERE/src/ct/ct_truetype.c" '
        '"$HERE/src/ct/ct_cff.c" "$HERE/src/ct/ct_attributed.c" '
        '"$HERE/src/ct/ct_framesetter.c"'
    )

    def add_run_srcs(line):
        missing = [
            t for t in (
                '"$HERE/src/cg/cg_context.c"',
                '"$HERE/src/cg/cg_path.c"',
                '"$HERE/src/cg/cg_path_obj.c"',
                '"$HERE/src/cg/cg_color.c"',
                '"$HERE/src/cg/cg_image.c"',
                '"$HERE/src/cg/cg_gradient.c"',
                '"$HERE/src/cg/cg_png.c"',
                '"$HERE/src/cg/cg_shadow.c"',
                '"$HERE/src/ct/ct_font.c"',
                '"$HERE/src/ct/ct_line.c"',
                '"$HERE/src/ct/ct_glyphs.c"',
                '"$HERE/src/ct/ct_truetype.c"',
                '"$HERE/src/ct/ct_cff.c"',
                '"$HERE/src/ct/ct_attributed.c"',
                '"$HERE/src/ct/ct_framesetter.c"',
            ) if t not in line
        ]
        if not missing:
            return line
        idx = line.find('"$HERE/src/main.c"')
        if idx < 0:
            raise SystemExit("tests/run.sh build line has no src/main.c anchor")
        return line[:idx] + " ".join(missing) + " " + line[idx:]

    edit_line_merge(
        p("tests", "run.sh"),
        lambda l: l.startswith('      "$HERE/src/thread.c"')
        and '"$HERE/src/main.c"' in l,
        add_run_srcs,
        "tests/run.sh build sources",
    )

    host_block = """  # ---- agent F: CoreGraphics/software rasterizer + CoreText host checks
  if gcc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter \\
       -o "$BUILD/cg-host-test" \\
       "$HERE/tests/programs/agent-f/cg_host_test.c" \\
       "$HERE/src/cg/cg_context.c" "$HERE/src/cg/cg_path.c" \\
       "$HERE/src/cg/cg_path_obj.c" "$HERE/src/cg/cg_color.c" \\
       "$HERE/src/cg/cg_image.c" "$HERE/src/cg/cg_gradient.c" \\
       "$HERE/src/cg/cg_png.c" "$HERE/src/cg/cg_shadow.c" \\
       "$HERE/src/ct/ct_font.c" "$HERE/src/ct/ct_line.c" \\
       "$HERE/src/ct/ct_glyphs.c" "$HERE/src/ct/ct_truetype.c" \\
       "$HERE/src/ct/ct_cff.c" "$HERE/src/ct/ct_attributed.c" \\
       "$HERE/src/ct/ct_framesetter.c" \\
       -lm 2>"$BUILD/cg-host-build.log"; then
    if timeout 10 "$BUILD/cg-host-test" >"$BUILD/cg-host.log" 2>&1; then
      ok "CoreGraphics/CT host pixel checks"
    else
      bad "CoreGraphics/CT host checks (see build/cg-host.log)"
      tail -30 "$BUILD/cg-host.log"
    fi
  else
    bad "CoreGraphics/CT host check build (see build/cg-host-build.log)"
    tail -30 "$BUILD/cg-host-build.log"
  fi

"""
    summary_anchor = (
        'echo\n'
        'echo "Passed: $PASS  Failed: $FAIL  Skipped: $SKIP"\n'
    )
    insert_before(
        p("tests", "run.sh"),
        summary_anchor,
        host_block,
        "agent F: CoreGraphics/software rasterizer + CoreText host checks",
        "tests/run.sh agent F host test hook",
    )
    # Wave 4 upgrades the Wave 3 ObjC-bridge and host-check source lists in
    # place.  add_line_tokens is idempotent and also touches the single-line
    # build list (already patched above, so it is a no-op there).
    add_line_tokens(
        p("tests", "run.sh"),
        '"$HERE/src/cg/cg_gradient.c"',
        ['"$HERE/src/cg/cg_png.c"', '"$HERE/src/cg/cg_shadow.c"'],
        "tests/run.sh CG PNG/shadow sources",
    )
    add_line_tokens(
        p("tests", "run.sh"),
        '"$HERE/src/ct/ct_truetype.c"',
        ['"$HERE/src/ct/ct_cff.c"'],
        "tests/run.sh CT CFF source",
    )

    # 3. scripts/build-clang-programs.sh: find agent-f guest sources.
    fallback = (
        '  if [ ! -f "$src" ] && [ -f "$HERE/tests/programs/agent-a/$base.c" ]; then\n'
        '    src="$HERE/tests/programs/agent-a/$base.c"\n'
        '  fi\n'
    )
    replace_once(
        p("scripts", "build-clang-programs.sh"),
        fallback,
        fallback
        + '  if [ ! -f "$src" ] && [ -f "$HERE/tests/programs/agent-f/$base.c" ]; then\n'
        '    src="$HERE/tests/programs/agent-f/$base.c"\n'
        '  fi\n',
        "build-clang-programs.sh agent-f source fallback",
    )
    # Agent F guest tests avoid compiler auto-vectorization so they use
    # only the scalar FP/integer instructions the arm64 engine implements.
    replace_once(
        p("scripts", "build-clang-programs.sh"),
        '  case "$src" in\n    */tests/programs/agent-e/*)\n',
        '  case "$src" in\n'
        '    */tests/programs/agent-f/*)\n'
        '      extra+=(-fno-vectorize -fno-slp-vectorize)\n'
        '      ;;\n'
        '    */tests/programs/agent-e/*)\n',
        "build-clang-programs.sh agent-f no-vectorize flags",
    )

    # 4. tests/programs.manifest: eight deterministic O2 guest programs.
    ensure_manifest(
        p("tests", "programs.manifest"),
        "# Agent F: CoreGraphics/CoreText guest ARM64 programs.",
        [
            "agent-f-cg-rect O2",
            "agent-f-cg-line O2",
            "agent-f-cg-bezier O2",
            "agent-f-cg-fill-stroke O2",
            "agent-f-cg-alpha O2",
            "agent-f-cg-image O2",
            "agent-f-ct-text O2",
            "agent-f-ct-measure O2",
        ],
    )

    ensure_manifest(
        p("tests", "programs.manifest"),
        "# Agent F Wave 3: real fonts, moderate CG/CT guest ARM64 programs.",
        [
            "agent-f-cg-path O2",
            "agent-f-cg-dash O2",
            "agent-f-cg-clip O2",
            "agent-f-cg-ctm O2",
            "agent-f-cg-gradient-linear O2",
            "agent-f-cg-gradient-radial O2",
            "agent-f-cg-byvalue O2",
            "agent-f-ct-attributed O2",
            "agent-f-ct-framesetter O2",
            "agent-f-ct-realtext O2",
        ],
    )

    ensure_manifest(
        p("tests", "programs.manifest"),
        "# Agent F Wave 4: CFF, PNG, shadows and kerning guest ARM64 programs.",
        [
            "agent-f-ct-cff O2",
            "agent-f-cg-png O2",
            "agent-f-cg-shadow O2",
            "agent-f-ct-kerning O2",
        ],
    )

    # 5. src/shims.c: look up and dispatch the CG/CT host exports.
    #    Includes may already be present elsewhere (054dec2 Wave 2 tree),
    #    so insert only missing lines and never duplicate them.
    ensure_lines_before(
        p("src", "shims.c"),
        '#include "shims.h"\n',
        ['#include "mb_cg.h"', '#include "mb_ct.h"'],
        "shims.c CG/CT includes",
    )
    replace_once(
        p("src", "shims.c"),
        '    if (!d) d = mb_appkit_shim_lookup(name);\n',
        '    if (!d) d = mb_appkit_shim_lookup(name);\n'
        '    if (!d) d = mb_cg_shim_lookup(name);\n'
        '    if (!d) d = mb_ct_shim_lookup(name);\n',
        "shims.c CG/CT lookup wiring",
    )
    replace_once(
        p("src", "shims.c"),
        '    if (mb_appkit_shim_call(fn, args, ret)) return 1;\n',
        '    if (mb_appkit_shim_call(fn, args, ret)) return 1;\n'
        '    if (mb_cg_shim_call(fn, args, ret)) return 1;\n'
        '    if (mb_ct_shim_call(fn, args, ret)) return 1;\n',
        "shims.c CG/CT call wiring",
    )

    # 6. .github/workflows/ci.yml: additive/non-gating only.  Append this
    #    script to the Python syntax list (Wave 2 style); do NOT rewrite any
    #    clang-arm64 pass/comparison gates or package lines -- the
    #    coordinator sets the final folded gates and owns ci.yml.  The line
    #    transform survives any other scripts appended before/after F on the
    #    same line.  On 054dec2 the line already contains this script (Wave
    #    2), so the diff is empty there.
    def add_py_compile(line):
        if "tests/programs/agent-f/apply_registration.py" in line:
            return line
        return line.rstrip("\n") + " tests/programs/agent-f/apply_registration.py\n"

    edit_line_merge(
        p(".github", "workflows", "ci.yml"),
        lambda l: l.startswith("        run: python3 -m py_compile "),
        add_py_compile,
        "ci.yml Python syntax list (additive)",
    )

    # 7. Docs blocks.
    arch_block = """## Software CoreGraphics and minimal CoreText (agent F)

`src/cg/` is a from-scratch RGBA8888 software rasterizer: `cg_context.c`
(bitmap context lifecycle/state, immediate rect fill/clear, source-over
blending, present hook), `cg_path.c` (move/line/cubic bezier with 0.25 px
flattening, non-zero scanline fill, round stroke expansion, rect stroke),
`cg_color.c` (CGColor) and `cg_image.c` (own RGBA image copy and
nearest-neighbor draw). `src/ct/` adds `ct_font.c` (CGFont/CTFont),
`ct_line.c` (UTF-8 decoding, CTLine, bitmap draw, typographic bounds) and
`ct_glyphs.c` (built-in 5x7 ASCII glyph table; non-ASCII/invalid UTF-8 maps
to '?'). Geometry uses CG user space (bottom-left, +y up); pixel storage is
premultiplied RGBA8888 with row 0 at the top. All CGFloat-valued arguments
are pointer-form because the guest shim dispatch forwards only x0..x5/RAX.
`mb_cg.h` and `mb_ct.h` publish the contracts and shim tables; the present
hook (`mb_cg_present_hook_t`, `mb_cg_present`) is the integration point for
agent D's X11 backend when it draws a CG-backed view. No CoreAnimation,
Metal, Quartz, ICC/CMYK, compressed images, font shaping or anti-aliased
coverage are claimed. See tests/programs/agent-f/DESIGN.md.
"""
    insert_before(
        p("ARCHITECTURE.md"),
        "\n## Design rules\n",
        "\n" + arch_block,
        "## Software CoreGraphics and minimal CoreText (agent F)",
        "ARCHITECTURE.md CG/CT section",
    )

    compat_block = """## CoreGraphics and CoreText subset (agent F)

**ABI limitation (prominent):** the guest shim dispatch forwards only
x0-x5 and RAX.  All `CGFloat`/`CGPoint`/`CGRect`/`CGColorComponents`
arguments and `CGFloat` outputs in `mb_cg.h`/`mb_ct.h` are **pointer-form
only** (`const CGPoint *`, `const CGRect *`, `const CGColorComponents *`,
`const CGFloat *`, out pointers).  Apple's real CoreGraphics HFA /
v0-v3 ABI (by-value `CGRect`/`CGPoint`, `double` arguments and returns
in d0-d3/v0-v3) is **not yet adapted**; ObjC callers must use the
pointer-form declarations/inline helpers.  The present hook is host-side
only and is **never invoked implicitly**; agent D's X11 backend must wire
and call it later.

| Feature | Status | Notes |
|---|---|---|
| Pointer-form ABI only (x0-x5/RAX shim) | implemented | CGPoint/CGRect/CGColorComponents/CGFloat passed by pointer; double outputs via out pointers; real CG HFA/v0-v3 ABI not adapted |
| RGBA8888 bitmap context, source-over alpha | implemented | premultiplied RGBA8888; row 0 top; pixel-center coverage, no anti-aliasing |
| Rects, lines, cubic beziers; fill + stroke | implemented | non-zero fill; 0.25 px flattening; round joins/caps; non-zero line width only |
| CGColor | implemented | RGBA components; SetRGB*Color and *ColorWithColor |
| CGImage + CGContextDrawImage | implemented | own RGBA buffer copy; nearest-neighbor scaling; top row maps to rect top |
| CGFont/CTFont/CTLine + built-in 5x7 bitmap font | implemented | printable ASCII 0x20..0x7E; non-ASCII/invalid UTF-8 -> '?'; integer pixel scale from font size |
| Present hook for X11 backend | explicit only | mb_cg_present_hook_t / mb_cg_set_present_hook / mb_cg_present; host callback, never called implicitly, D wires later |
| Anti-aliased coverage, CTM/transforms, clipping paths | missing | deferred; not claimed |
| ICC/CMYK, compressed image formats, CoreAnimation, Metal | missing | deferred; not claimed |
| Font faces/shaping, ligatures, bidi, IME, attributed strings | missing | every font name uses the single built-in bitmap face |
"""
    append_once(
        p("COMPATIBILITY.md"),
        compat_block,
        "## CoreGraphics and CoreText subset (agent F)",
        "COMPATIBILITY.md CG/CT table",
    )

    changelog_block = (
        "- CoreGraphics software rasterizer + minimal CoreText (agent F):\n"
        "  `src/cg/*` (RGBA8888 bitmap context, fill/stroke rects/lines/cubic\n"
        "  beziers, alpha, `CGColor`, `CGImage` + nearest-neighbor draw) and\n"
        "  `src/ct/*` (`CGFont`/`CTFont`/`CTLine`, own 5x7 ASCII bitmap glyph\n"
        "  table, typographic bounds); `mb_cg.h`/`mb_ct.h`, shim dispatch and\n"
        "  the `mb_cg_present_hook_t` present hook for agent D's X11 backend;\n"
        "  tests in `tests/programs/agent-f/` (host pixel assertions + eight\n"
        "  guest interp/JIT programs); registration script\n"
        "  `tests/programs/agent-f/apply_registration.py`.\n"
    )
    insert_after(
        p("CHANGELOG.md"),
        "## 0.3.6 (in development)\n\n",
        changelog_block,
        "CoreGraphics software rasterizer + minimal CoreText (agent F)",
        "CHANGELOG.md agent F entry",
    )

    def update_roadmap(line):
        if "agent F" in line:
            return line
        old_note = (
            "AppKit subset + X11/Xvfb + .app loader (agent D); "
            "CoreGraphics/CoreAnimation deferred"
        )
        new_note = (
            "AppKit subset + X11/Xvfb + .app loader (agent D); software "
            "CoreGraphics + minimal CoreText (agent F, own 5x7 bitmap font); "
            "CoreAnimation/Metal deferred"
        )
        if old_note in line:
            return line.replace(old_note, new_note, 1)
        body = line.rstrip("\n")
        if body.endswith(" |"):
            return body[:-2] + "; software CoreGraphics + minimal CoreText (agent F) |\n"
        return line

    edit_line_merge(
        p("ROADMAP.md"),
        lambda l: l.startswith("| 6 | First GUI app in a native Linux window |"),
        update_roadmap,
        "ROADMAP.md milestone 6 note",
    )

    # 8. Wave 3 docs blocks.
    arch3 = """## Software CoreGraphics/CoreText Wave 3 (agent F)

`src/ct/ct_truetype.c` is an own TrueType `glyf` subset parser
(sfnt/ttcf header, head/maxp/hhea/hmtx/loca/glyf, cmap formats 0/4/6/12,
name family/full/PostScript; simple and XY-offset composite glyphs;
CFF/OTTO fails explicitly).  `ct_font.c` registers real fonts and scales
hhea/hmtx metrics; `ct_line.c` draws glyph quadratic outlines with
8-bit antialiased coverage; `ct_attributed.c`/`ct_framesetter.c` add
font/color/underline runs and greedy word-wrapped frames.  `src/cg/`
adds affine CTMs, save/restore state, antialiased clip masks, line
cap/join/miter/dash state, retained `CGPath` (+1 create/retain),
offscreen `CGBitmapContextCreate`/snapshot, blend modes, RGB/gray
`CGColorSpace`s, linear and two-circle radial gradients, and an explicit
PNG-deferred entry point (`CGImageCreateWithPNGData` returns NULL and
sets last error).  Shadows and CFF outlines are deferred (DF3.4/DF3.1
options).  Wave 2 pointer-form ABI stays; Apple by-value FP-register
symbols still need agent A's adapter (the inline pure-math helpers do
by-value structure construction in the caller).  See
tests/programs/agent-f/DESIGN-WAVE3.md.
"""
    insert_before(
        p("ARCHITECTURE.md"),
        "\n## Design rules\n",
        "\n" + arch3,
        "## Software CoreGraphics/CoreText Wave 3 (agent F)",
        "ARCHITECTURE.md Wave 3 CG/CT section",
    )

    compat3 = """## CoreGraphics and CoreText Wave 3 subset (agent F)

Wave 3 adds real TrueType `glyf` fonts (antialiased outline coverage,
hhea/hmtx metrics, cmap 0/4/6/12, simple + XY composite; **CFF/OTTO
deferred** with an explicit load failure), attributed runs
(font/color/underline, scalar offsets), `CTFramesetter` greedy wrapping,
affine CTMs, save/restore state, antialiased clipping paths/rects, line
cap/join/miter/dash state, retained `CGPath`, offscreen bitmap contexts
and snapshots, blend modes (normal/multiply/screen/overlay/copy/plus
lighter), device RGB/gray color spaces, linear + two-circle radial
gradients, and **PNG deferred** (`CGImageCreateWithPNGData` returns NULL
+ `mb_cg_last_error`).  Shadows are deferred (DF3.4 option a).  Wave 2
bitmap text, binary pixel-center fill/stroke and exact pixel outputs are
preserved for the default state.  Pointer-form ABI only; agent A's
FP-register adapter maps Apple by-value calls (`CGPoint`/`CGRect`/
`CGColorComponents`/`CGAffineTransform`/`double` in v0-v3/d0) to the
pointer-form core.  Agent-f guest tests are compiled with
`-fno-vectorize -fno-slp-vectorize` (only for `tests/programs/agent-f/*`)
because the shared arm64 engine lacks some FCSEL/NEON auto-vectorized
forms; other agents' suites keep their existing flags and are unaffected.
"""
    append_once(
        p("COMPATIBILITY.md"),
        compat3,
        "## CoreGraphics and CoreText Wave 3 subset (agent F)",
        "COMPATIBILITY.md Wave 3 CG/CT table",
    )

    changelog3 = (
        "- CoreGraphics/CoreText Wave 3 (agent F): real TrueType `glyf`\n"
        "  parser + antialiased glyph outlines (`ct_truetype.c`, cmap\n"
        "  0/4/6/12, composite glyphs, CFF deferred), attributed runs and\n"
        "  `CTFramesetter`/`CTFrame` greedy wrap, affine CTM, save/restore,\n"
        "  clip paths/rects, caps/joins/miter/dash, retained `CGPath`,\n"
        "  offscreen bitmap contexts + `CGBitmapContextCreateImage`, blend\n"
        "  modes, RGB/gray color spaces, linear + radial gradients, PNG\n"
        "  deferred entry point; host + ten guest interp/JIT tests.\n"
    )
    insert_after(
        p("CHANGELOG.md"),
        "## 0.3.6 (in development)\n\n",
        changelog3,
        "CoreGraphics/CoreText Wave 3 (agent F)",
        "CHANGELOG.md agent F Wave 3 entry",
    )

    def update_roadmap_wave3(line):
        if "Wave 3" in line:
            return line
        if "own 5x7 bitmap font" in line:
            return line.replace(
                "own 5x7 bitmap font",
                "own 5x7 bitmap font + Wave 3 real TTF fonts, attributed "
                "layout, CTM/clip/gradients",
                1,
            )
        if "software CoreGraphics + minimal CoreText (agent F)" in line:
            return line.replace(
                "software CoreGraphics + minimal CoreText (agent F)",
                "software CoreGraphics + minimal CoreText (agent F, Wave 3 "
                "real TTF fonts + attributed layout + CTM/clip/gradients)",
                1,
            )
        body = line.rstrip("\n")
        if body.endswith(" |"):
            return body[:-2] + ("; CoreGraphics/CoreText Wave 3 real TTF + "
                                "attributed + clip/CTM/gradients (agent F) |\n")
        return line

    edit_line_merge(
        p("ROADMAP.md"),
        lambda l: l.startswith("| 6 | First GUI app in a native Linux window |"),
        update_roadmap_wave3,
        "ROADMAP.md milestone 6 Wave 3 note",
    )

    # 9. Wave 4 docs blocks.
    arch4 = """## Software CoreGraphics/CoreText Wave 4 (agent F)

`src/ct/ct_cff.c` is an own CFF 1.x parser and Type 2 charstring
interpreter (Header, Name/Top DICT/String/Global Subr INDEX, CharStrings,
Private DICT + local Subrs, FDArray/FDSelect for CID-keyed fonts;
charstring lines/cubics mapped through FontMatrix * unitsPerEm; seac and
unknown operators fail explicitly).  `ct_truetype.c` now loads OTTO fonts
through the CFF table and parses legacy `kern` format 0 pairs (TrueType
v0 and Apple v1 layouts); `ct_line.c` flattens cubic glyph segments and
applies kerning in CTLine width and cursor advance for adjacent glyphs in
one real-font run.  `src/cg/cg_png.c` is an own zlib inflate (stored,
fixed and dynamic Huffman) + PNG decoder (8-bit gray/RGB/gray+alpha/RGBA,
filters 0..4, no interlace) plus a one-image `CGImageSource`.
`src/cg/cg_shadow.c` implements `CGContextSetShadow` and
`SetShadowWithColor` by rendering the drawing operation into an internal
layer, shifting and blurring its alpha with one separable box pass
(radius ceil(blur), cap 64), and compositing shadow then content with
the clip/blend mode; this is a documented approximation, not a Gaussian.
See tests/programs/agent-f/DESIGN-WAVE4.md.
"""
    insert_before(
        p("ARCHITECTURE.md"),
        "\n## Design rules\n",
        "\n" + arch4,
        "## Software CoreGraphics/CoreText Wave 4 (agent F)",
        "ARCHITECTURE.md Wave 4 CG/CT section",
    )

    compat4 = """## CoreGraphics and CoreText Wave 4 subset (agent F)

Wave 4 adds OpenType CFF (`OTTO`) outlines through an own Type 2
charstring interpreter (cubic contours, local/global subrs, FDArray/
FDSelect CID-keyed fonts; `seac` 4-argument endchar and unknown operators
fail explicitly; CFF2 is not supported), own zlib inflate + PNG decoding
(8-bit gray/RGB/gray+alpha/RGBA, filters 0..4, no interlace; palette,
16-bit, tRNS, CRC validation and interlaced PNGs fail explicitly) with a
minimal single-image `CGImageSource`, `CGContextSetShadow`/
`SetShadowWithColor` via a single separable box blur of radius
ceil(blur) capped at 64 px (documented approximation; offset/blur in
device/base pixels, default color black alpha 1/3), and legacy `kern`
format 0 pair kerning (TrueType v0 and Apple v1 layouts) applied to
CTLine width and draw cursor advance inside one real-font run.  GPOS
PairPos kerning, kern formats 2/3, PNG palette/16-bit/tRNS/interlace and
Gaussian/true transparency-group shadow blur remain known gaps.  Wave 2
bitmap text, Wave 3 glyf/attributed/CTM/clip/gradient pixel behavior are
unchanged.  New symbols stay pointer-form; agent A's by-value adapter
maps Apple's `CGContextSetShadow`/`SetShadowWithColor` `CGSize`/`CGFloat`
arguments.  Agent-f guest tests keep `-fno-vectorize -fno-slp-vectorize`.
"""
    append_once(
        p("COMPATIBILITY.md"),
        compat4,
        "## CoreGraphics and CoreText Wave 4 subset (agent F)",
        "COMPATIBILITY.md Wave 4 CG/CT table",
    )

    changelog4 = (
        "- CoreGraphics/CoreText Wave 4 (agent F): own OpenType CFF/OTTO\n"
        "  parser + Type 2 charstring outlines (`ct_cff.c`, cubic contours,\n"
        "  local/global subrs, CID FDArray/FDSelect, explicit seac/error\n"
        "  paths), own zlib inflate + PNG decoder (`cg_png.c`, stored/fixed/\n"
        "  dynamic Huffman, 8-bit gray/RGB/gray+alpha/RGBA, filters 0..4,\n"
        "  CGImageSource), box-blur `CGContextSetShadow`/`SetShadowWithColor`\n"
        "  (`cg_shadow.c`), legacy `kern` format 0 kerning in CTLine width and\n"
        "  draw cursor; host + four new guest interp/JIT tests.\n"
    )
    insert_after(
        p("CHANGELOG.md"),
        "## 0.3.6 (in development)\n\n",
        changelog4,
        "CoreGraphics/CoreText Wave 4 (agent F)",
        "CHANGELOG.md agent F Wave 4 entry",
    )

    def update_roadmap_wave4(line):
        if "Wave 4" in line:
            return line
        note = "Wave 3 real TTF fonts, attributed layout, CTM/clip/gradients"
        if note in line:
            return line.replace(
                note,
                note + " + Wave 4 CFF/OTTO, PNG, shadows, legacy kerning",
                1,
            )
        return line

    edit_line_merge(
        p("ROADMAP.md"),
        lambda l: l.startswith("| 6 | First GUI app in a native Linux window |"),
        update_roadmap_wave4,
        "ROADMAP.md milestone 6 Wave 4 note",
    )

    print("registration check passed (dry run)" if CHECK
          else "registration applied successfully")


if __name__ == "__main__":
    main()
