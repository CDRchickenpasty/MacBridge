#!/usr/bin/env python3
"""Apply agent C's registration requests to a coordinator-owned MacBridge tree.

Usage: python3 tests/programs/agent-c/apply_registration.py [--check] [repo-root]

This is the executable form of tests/programs/agent-c/REGISTRATION.md.  The
agent C branch only adds owned files (ObjC runtime, minimal Foundation and
tests/programs/agent-c/*); the shared files (Makefile, src/main.c, src/shims.c,
tests/run.sh and the docs) are patched only here.

Every edit is anchored on exact existing text.  The script is idempotent: when
the replacement text is already present the edit is skipped, otherwise the
anchor must occur exactly once, so it fails loudly when the tree has moved on.
--check performs a dry run without writing and fails only when an edit is
neither applied nor applicable.

Shared-file anchors:
  * Makefile SRCS/HDRS lines are extended by appending lines to the unique
    `SRCS := ...` / `HDRS := ...` lines, so they compose with agent A's
    replacement of those same lines in any order.
  * tests/run.sh build() sources are extended after the line containing
    "$HERE/src/macho.c" "$HERE/src/dyld.c" "$HERE/src/shims.c" (disjoint from
    agent A's "$HERE/src/darwin_syscall.c" line anchor).
  * tests/run.sh suite hook is inserted before the unique
    "  # ---- compiled ARM64 Mach-O programs (Clang + LLVM ld64.lld)" line.
    Agent A inserts its block before "  # ---- syscall translation: hello
    writes 14 bytes; check exact stdout only" and agent B inserts its block
    after the hello_bind block ending "fi"; both are below that line, so the
    three anchors are disjoint and order-independent.
    The hook parses run-agent-c.sh's "RESULT <name> PASS|FAIL ..." lines and
    calls ok/bad itself: 10 PASS for the checks (9 guest tests + NSLog
    deterministic digest) and 9 "PASS: JIT differential <name> ==
    interpreter" lines for the interp/JIT comparisons, i.e. +19 PASS and
    +9 comparisons in the standard tests/run.sh summary.
  * src/main.c and src/shims.c are untouched by agents A and B.
  * No g_sysmap entries are added (no Darwin syscalls), so no key overlap
    with agent A's 286, 301-309, 334, 360, 361, 372, 610, 611.
  * No tests/programs.manifest entries: the agent-c runner compiles its own
    .m tests (run-agent-c.sh) instead of scripts/build-clang-programs.sh.
"""
import os
import sys

CHECK = False


def read_text(path):
    with open(path, "r", encoding="utf-8") as f:
        return f.read()


def write_text(path, text):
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
    if not CHECK:
        write_text(path, text.replace(old, new, 1))
    print(f"{'would patch' if CHECK else 'patched'} {path}: {label}")


def append_line_block(path, line_prefix, block, marker, label):
    """Append block as a continuation of the unique line starting with prefix."""
    text = read_text(path)
    if marker in text:
        print(f"ok {path}: {label} (already applied)")
        return
    lines = text.splitlines(keepends=True)
    hits = [i for i, l in enumerate(lines) if l.startswith(line_prefix)]
    if len(hits) != 1:
        raise SystemExit(
            f"{path}: line anchor for {label} matched {len(hits)} lines "
            "(neither old nor new state matches)"
        )
    i = hits[0]
    if lines[i].rstrip("\n").endswith("\\"):
        raise SystemExit(f"{path}: line anchor for {label} is already continued")
    lines[i] = lines[i].rstrip("\n") + " \\\n" + block
    if not CHECK:
        write_text(path, "".join(lines))
    print(f"{'would patch' if CHECK else 'patched'} {path}: {label}")


def replace_once_marker(path, marker, old, new, label):
    """Like replace_once, but consider the edit applied when marker is present.

    Used where later integration commits insert unrelated code between the
    inserted block and its original neighbour: the exact replacement text then
    no longer matches, but the call marker still proves the edit is in place
    (so it must not be inserted a second time)."""
    text = read_text(path)
    if marker in text:
        print(f"ok {path}: {label} (already applied)")
        return
    count = text.count(old)
    if count != 1:
        raise SystemExit(
            f"{path}: anchor for {label} found {count} times "
            "(neither old nor new state matches)"
        )
    if not CHECK:
        write_text(path, text.replace(old, new, 1))
    print(f"{'would patch' if CHECK else 'patched'} {path}: {label}")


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

    # 1. Makefile: compile the ObjC runtime + Foundation sources into mb-loader.
    append_line_block(
        p("Makefile"),
        "SRCS := ",
        "        $(wildcard src/objc_*.c) $(wildcard src/foundation/*.c)\n",
        "$(wildcard src/objc_*.c)",
        "Makefile SRCS",
    )
    append_line_block(
        p("Makefile"),
        "HDRS := ",
        "        $(wildcard src/mb_*.h) $(wildcard src/objc_*.h) \\\n"
        "        $(wildcard src/foundation/*.h)\n",
        "$(wildcard src/objc_*.h)",
        "Makefile HDRS",
    )
    replace_once(
        p("Makefile"),
        "build/obj/%.o: src/%.c $(HDRS)\n\t@mkdir -p build/obj\n",
        "build/obj/%.o: src/%.c $(HDRS)\n\t@mkdir -p $(dir $@)\n",
        "Makefile object directory rule",
    )

    # 2. tests/run.sh: build the same sources and run the agent C suite.
    replace_once(
        p("tests", "run.sh"),
        '      "$HERE/src/macho.c" "$HERE/src/dyld.c" "$HERE/src/shims.c" \\\n',
        '      "$HERE/src/macho.c" "$HERE/src/dyld.c" "$HERE/src/shims.c" \\\n'
        '      "$HERE"/src/objc_*.c "$HERE"/src/foundation/*.c \\\n',
        "tests/run.sh build sources",
    )
    agent_c_block = """  # ---- agent C: Objective-C runtime + minimal Foundation guest tests
  # run-agent-c.sh emits one RESULT line per check:
  #   RESULT <name> PASS|FAIL interp=<rc> jit=<rc> eq=yes|no marker=yes|no
  #   RESULT digest PASS|FAIL
  # The hook turns them into one PASS per check and one
  # "PASS: JIT differential <name> == interpreter" per interp/JIT comparison,
  # so the standard harness summary counts N_C checks + M_C comparisons.
  if command -v clang >/dev/null 2>&1 && command -v ld64.lld >/dev/null 2>&1; then
    ALOG="$BUILD/agent-c.log"
    bash "$HERE/tests/programs/agent-c/run-agent-c.sh" > "$ALOG" 2>&1
    ac_seen=0
    while read -r ac_tag ac_name ac_status ac_rest; do
      [[ "$ac_tag" == "RESULT" ]] || continue
      ac_seen=$((ac_seen + 1))
      if [[ "$ac_name" == "digest" ]]; then
        if [[ "$ac_status" == "PASS" ]]; then
          ok "agent C: NSLog output deterministic digest"
        else
          bad "agent C: NSLog output deterministic digest"
        fi
        continue
      fi
      if [[ "$ac_status" == "PASS" && "$ac_rest" == *"eq=yes"* ]]; then
        ok "agent C: $ac_name (interpreter == JIT, rc=0)"
        ok "JIT differential $ac_name == interpreter"
      else
        bad "agent C: $ac_name ($ac_rest)"
        bad "JIT differential $ac_name == interpreter"
      fi
    done < <(grep '^RESULT ' "$ALOG")
    if [[ $ac_seen == 0 ]]; then
      bad "agent C ObjC/Foundation suite (no results; see build/agent-c.log)"
      tail -30 "$ALOG"
    elif ! grep -q '^agent-c: Passed: .*Failed: 0' "$ALOG"; then
      tail -30 "$ALOG"
    fi
  else
    skip "agent C ObjC/Foundation tests (clang/ld64.lld not installed)"
  fi

"""
    replace_once(
        p("tests", "run.sh"),
        "  # ---- compiled ARM64 Mach-O programs (Clang + LLVM ld64.lld)\n",
        agent_c_block
        + "  # ---- compiled ARM64 Mach-O programs (Clang + LLVM ld64.lld)\n",
        "tests/run.sh agent C suite hook",
    )

    # 3. src/main.c: resolve ObjC/Foundation symbols and bootstrap classes.
    replace_once(
        p("src", "main.c"),
        '#include "arm64.h"\n\nstatic void usage(void) {\n',
        '#include "arm64.h"\n'
        '#include "mb_objc.h"\n'
        '\n'
        'static void *lookup_shim(const char *name) {\n'
        '    void *p = mb_shim_lookup(name);\n'
        '    return p ? p : mb_objc_lookup_symbol(name);\n'
        '}\n'
        '\n'
        'static void usage(void) {\n',
        "src/main.c ObjC lookup_shim",
    )
    replace_once(
        p("src", "main.c"),
        "    ctx.lookup_shim = mb_shim_lookup;\n",
        "    ctx.lookup_shim = lookup_shim;\n",
        "src/main.c ctx.lookup_shim",
    )
    replace_once_marker(
        p("src", "main.c"),
        "mb_objc_bootstrap(&image)",
        "    mb_shims_init();\n    mb_shims_set_args(guest_argc, guest_argv);\n",
        "    rc = mb_objc_bootstrap(&image);\n"
        "    if (rc != MB_OK) {\n"
        '        fprintf(stderr, "mb-loader: objc bootstrap failed: %s\\n", err);\n'
        "        mb_macho_close(&image);\n"
        "        mb_link_ctx_free(&ctx);\n"
        "        return exit_for_rc(rc);\n"
        "    }\n"
        "\n"
        "    mb_shims_init();\n"
        "    mb_shims_set_args(guest_argc, guest_argv);\n",
        "src/main.c mb_objc_bootstrap",
    )

    # 4. src/shims.c: dispatch ObjC/Foundation host IMPs by address.
    replace_once(
        p("src", "shims.c"),
        "            *ret = f(args[0], args[1], args[2], args[3], args[4], args[5]);\n"
        "            return 1;\n"
        "        }\n"
        "    }\n"
        "    return 0;\n"
        "}\n",
        "            *ret = f(args[0], args[1], args[2], args[3], args[4], args[5]);\n"
        "            return 1;\n"
        "        }\n"
        "    }\n"
        "    extern int mb_objc_shim_call(void *fn, const uint64_t args[6],\n"
        "                                 uint64_t *ret);\n"
        "    if (mb_objc_shim_call(fn, args, ret)) return 1;\n"
        "    return 0;\n"
        "}\n",
        "src/shims.c mb_objc_shim_call fallback",
    )

    # 5. ARCHITECTURE.md: Objective-C runtime + Foundation module section.
    arch_block = """## Objective-C runtime and minimal Foundation (agent C)

`src/objc_*.c` implements a from-scratch Objective-C runtime following the
Apple/clang non-fragile ABI (ObjCABI=2) metadata layout so clang-emitted
metadata in the guest image is consumed directly (DC1 c): selectors
(`objc_runtime.c`), class/metaclass registration from `__objc_classlist` with
superclass-first ordering, `+load` collection and the lazy hook protocol for
`+load`/`+initialize`/`dealloc`/guest `init` (`objc_class_register.c`),
big/small relative method lists and method introspection (`objc_methods.c`),
`__objc_catlist` categories attached to class and metaclass
(`objc_categories.c`), ivar lists/`object_getIvar`/`object_setIvar`
(`objc_properties.c`), ARC entry points, weak references and autorelease pools
(`objc_arc.c`), dispatch lookup and the super2 start-class adapter
(`objc_msgsend.c`), and the dyld symbol surface for lookup_shim
(`objc_runtime_dylib_bootstrap.c`).

Guest dispatch runs through the ARM64 guest stub
`tests/programs/agent-c/objc_msgsend_stub.S`: it preserves x0-x8/d0-d7,
calls the host lookup helper, and calls guest IMPs with the full AAPCS64
register set; host IMPs are invoked through `mb_objc_shim_call`. Objects and
guest-visible buffers are allocated from a bump arena at the bottom of the
guest stack because the interpreter's `mem_ok` only accepts image and stack
addresses.

`src/foundation/` is a minimal Foundation scoped by DC4 (DC2 b): NSObject,
NSString/NSConstantString and the printf-style formatter, NSArray/
NSMutableArray, NSDictionary/NSMutableDictionary, NSNumber and clang's constant
number classes, NSData, NSException/NSError, NSThread/NSRunLoop singletons and
NSLog. Everything else is documented as unimplemented.

Section readout currently scans the mapped Mach-O image locally; the adapter
in `objc_class_register.c` uses agent B's `mb_dyld_objc_sections`/`mb_dyld_get_section`
contract when `MB_DYLD_OBJC_SECTIONS_AVAILABLE` is defined after the merge;
the local Mach-O scan is the fallback for a tree without `mb_dyld.h`.

"""
    replace_once(
        p("ARCHITECTURE.md"),
        "\n## Design rules\n",
        "\n" + arch_block + "## Design rules\n",
        "ARCHITECTURE.md ObjC runtime section",
    )

    # 6. ROADMAP.md: milestone 5 status + next work item.
    replace_once(
        p("ROADMAP.md"),
        "| 5 | Basic Objective-C Foundation app | planned | ObjC runtime + "
        "Foundation; evaluate GNUstep / Darling |\n",
        "| 5 | Basic Objective-C Foundation app | in development | ObjC runtime "
        "+ minimal Foundation (agent C: ABI 2 metadata, dispatch stub, ARC/weak, "
        "NSString/NSArray/NSDictionary/NSNumber/NSData/NSException/NSError/"
        "NSLog; `tests/programs/agent-c/`) |\n",
        "ROADMAP.md milestone 5 row",
    )
    replace_once(
        p("ROADMAP.md"),
        "5. ObjC runtime and Foundation planning; pick reusable upstreams.\n",
        "5. ObjC runtime + minimal Foundation in-tree (from-scratch, no "
        "upstream); remaining: protocols, associated objects, blocks, `@throw` "
        "unwinding, stack-passed NSLog varargs, thread-safe weak refs.\n",
        "ROADMAP.md next work item 5",
    )

    # 7. COMPATIBILITY.md: ObjC metadata row + agent C matrix.
    replace_once(
        p("COMPATIBILITY.md"),
        "| ObjC metadata | missing | Milestone 5 |\n",
        "| ObjC metadata | CI-tested | agent C runtime: class/metaclass "
        "registration, method lists, categories, ivars (`tests/programs/agent-c/`) |\n",
        "COMPATIBILITY.md ObjC metadata row",
    )
    compat_block = """
## Objective-C runtime + minimal Foundation (agent C)

| Surface | Status | Notes |
| --- | --- | --- |
| Class/metaclass registration (`__objc_classlist`) | CI-tested | superclass-first ordering, lazy `+initialize` per class/meta |
| Method lists (big + small relative) and lookup | CI-tested | direct and selref selector forms; categories override base methods |
| `objc_msgSend` / `objc_msgSendSuper2` | CI-tested | guest stub preserves x0-x8/d0-d7; host IMP kind/FPReturn through x0; start-class detected for either compiler convention |
| `+load` / `+initialize` ordering | CI-tested | superclass `+load` before subclass; categories after base classes |
| ARC (`objc_retain`/`release`/`autorelease`/`storeStrong`) | CI-tested | guest `dealloc` runs through the hook protocol before the first message after release |
| Weak references | CI-tested | single-threaded weak table; zeroed at dealloc |
| Autorelease pools | CI-tested | `objc_autoreleasePoolPush`/`Pop` stack |
| Ivars / properties | implemented | ivar list parse + `class_getInstanceVariable`/`object_getIvar`/`object_setIvar`; no `@property` accessor synthesis |
| NSString / NSConstantString / `stringWithFormat:` | CI-tested | `%s %d %@` and `%f` (guest stack FP snapshot) formats |
| NSArray / NSMutableArray / NSDictionary / NSMutableDictionary | CI-tested | literal constant collections + dynamic mutable collections |
| NSNumber (+ constant int/float/double classes) | CI-tested | int/bool/double values, `getValue:` |
| NSData | CI-tested | guest-arena bytes |
| NSException / NSError | CI-tested | object API; `@throw` records and returns (no unwinding) |
| NSThread / NSRunLoop | implemented | single-threaded singletons and no-op run/runMode |
| NSLog | CI-tested | constant formats; varargs beyond fixed registers are an explicit gap |
| Exception unwinding / `@try`/`@catch` landing pads | missing | personality entries are stubs; `@throw` does not unwind |
| Protocols, associated objects, blocks, `@property` synthesis, mutable strings | missing | no silent no-op: absent methods return nil/0 through normal lookup |
"""
    replace_once(
        p("COMPATIBILITY.md"),
        "CoreAudio, Metal.",
        "CoreAudio, Metal.\n" + compat_block,
        "COMPATIBILITY.md agent C section",
    )

    # 8. CHANGELOG.md: agent C entry under 0.3.6.
    changelog_block = """- objc: from-scratch Objective-C runtime for ARM64 guests (Apple/clang ABI 2
  metadata): `__objc_classlist` class/metaclass registration, big and small
  relative method lists, `__objc_catlist` categories, ivar lists, lazy
  `+load`/`+initialize`/`dealloc`/guest-`init` hook protocol and a guest
  `objc_msgSend`/`objc_msgSendSuper2` stub with full x0-x8/d0-d7 preservation.
- objc: ARC entry points, single-threaded weak table, autorelease pools and
  guest-arena allocation for objects and guest-visible buffers (interpreter
  `mem_ok` accepts only image and stack addresses).
- foundation: minimal NSObject, NSString/NSConstantString + `stringWithFormat:`
  formatter, NSArray/NSMutableArray, NSDictionary/NSMutableDictionary,
  NSNumber + constant number classes, NSData, NSException/NSError,
  NSThread/NSRunLoop singletons and deterministic NSLog.
- tests: `tests/programs/agent-c/run-agent-c.sh` compiles nine clang
  `-fobjc-arc` ARM64 guest tests and runs each in interpreter and JIT modes
  (agent C; registration script `tests/programs/agent-c/apply_registration.py`).
- known gaps (explicit, not silent): `@throw` unwinding (personality stubs),
  stack-passed NSLog variadics, protocols, associated objects, blocks,
  `@property` synthesis, mutable strings, thread-safe weak references.
"""
    replace_once(
        p("CHANGELOG.md"),
        "## 0.3.6 (in development)\n\n",
        "## 0.3.6 (in development)\n\n" + changelog_block,
        "CHANGELOG.md agent C entry",
    )

    print("registration check passed (dry run)" if CHECK
          else "registration applied successfully")


if __name__ == "__main__":
    main()
