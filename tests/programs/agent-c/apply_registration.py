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
    calls ok/bad itself: 41 PASS for the checks (40 guest tests + NSLog
    deterministic digest) and 40 "PASS: JIT differential <name> ==
    interpreter" lines for the interp/JIT comparisons, i.e. +81 PASS and
    +40 comparisons over the pre-agent-C suite (302/107 baseline).  Wave 4
    adds 9 tests (agent-c-constant-string, agent-c-hfa-property,
    agent-c-kvo-collection, agent-c-invocation-fp,
    agent-c-invocation-struct, agent-c-nsmutabledata, agent-c-nsset,
    agent-c-bridging2, agent-c-notification-queue): +18 PASS and +9
    comparisons over the Wave 3 suite (32 checks, 31 comparisons).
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
    replace_once_marker(
        p("tests", "run.sh"),
        "  # ---- agent C: Objective-C runtime + minimal Foundation guest tests",
        "  # ---- compiled ARM64 Mach-O programs (Clang + LLVM ld64.lld)\n",
        agent_c_block
        + "  # ---- compiled ARM64 Mach-O programs (Clang + LLVM ld64.lld)\n",
        "tests/run.sh agent C suite hook",
    )

    # 3. src/main.c: resolve ObjC/Foundation symbols and bootstrap classes.
    replace_once_marker(
        p("src", "main.c"),
        "static void *lookup_shim(const char *name) {",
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
    replace_once_marker(
        p("src", "shims.c"),
        "if (mb_objc_shim_call(fn, args, ret)) return 1;",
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

    # 4b. src/arm64.c: publish the caller SP for direct libSystem C shims
    # (stack-passed NSLog varargs).  mb_shim_enter is weak and defined in
    # src/objc_varargs.c (owned file), so a tree without the ObjC runtime
    # still links.
    replace_once_marker(
        p("src", "arm64.c"),
        "mb_shim_enter(c->sp);",
        "    uint64_t ret = 0;\n"
        "    if (!mb_shim_call((void *)(uintptr_t)target, args, &ret)) {\n",
        "    uint64_t ret = 0;\n"
        "    {\n"
        "        /* agent C: publish the caller SP for stack-passed varargs\n"
        "         * (direct _NSLog calls); weak so trees without the ObjC\n"
        "         * runtime still link. */\n"
        "        extern void mb_shim_enter(uint64_t) __attribute__((weak));\n"
        "        if (mb_shim_enter) mb_shim_enter(c->sp);\n"
        "    }\n"
        "    if (!mb_shim_call((void *)(uintptr_t)target, args, &ret)) {\n",
        "src/arm64.c do_branch caller SP hook",
    )

    # 4c. src/shims.c: do not host-free pointers from the guest ObjC arena
    # (class_copyPropertyList arrays live there so guest code can read them).
    replace_once_marker(
        p("src", "shims.c"),
        "if (!p || mb_objc_guest_ptr(p)) return;",
        "static void shim_free(void *p) { free(p); }\n",
        "static void shim_free(void *p) {\n"
        "    extern int mb_objc_guest_ptr(const void *p);\n"
        "    if (!p || mb_objc_guest_ptr(p)) return;\n"
        "    free(p);\n"
        "}\n",
        "src/shims.c shim_free guest arena",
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
    replace_once_marker(
        p("ARCHITECTURE.md"),
        "## Objective-C runtime and minimal Foundation (agent C)",
        "\n## Design rules\n",
        "\n" + arch_block + "## Design rules\n",
        "ARCHITECTURE.md ObjC runtime section",
    )
    gaps_block = """## Objective-C language gaps (agent C)

- `@property`: clang-emitted accessors (nonatomic/atomic, strong/copy/weak/
  assign, readonly, `getter=`/`setter=`, custom names) run through
  `objc_getProperty*`/`objc_setProperty*`; accessors missing from the
  method list (e.g. `@dynamic` or a property with no IMPs) are synthesized
  during class registration from `property_list_t` into the class info
  (`objc_properties.c`), keyed by (class, selector).  The ivar is located
  through `V<ivar>` or the default `_<name>`; without an ivar the property
  is not synthesized (normal nil/0 lookup).  Struct/union/array/vector
  properties are not synthesized.  ARC `.cxx_destruct` runs from the
  dealloc hook before the object is destroyed, releasing strong/weak ivars.
- Blocks (`objc_blocks.c`): `NSConcreteStackBlock` /
  `NSConcreteMallocBlock` / `NSConcreteGlobalBlock` host classes (NSObject
  roots), `_Block_copy`/`_Block_release` and
  `_Block_object_assign`/`_Block_object_dispose`.  Heap block refcounts
  live in the runtime refcount table so `objc_retain`/`objc_release` and
  `_Block_copy`/`_Block_release` agree; `objc_retainBlock` copies stack
  blocks.  Guest copy/dispose helpers cannot be re-entered from host C
  (the ARM64 engine moves its global stack window), so `_Block_copy`
  moves `__block` byrefs to the guest arena itself (updating the stack
  byref's forwarding pointer), copies captured stack blocks and retains
  captured guest-arena objects; retained captures are released from the
  destroy path.  Byref keep/destroy helpers are a documented gap.
- Protocols (`objc_protocol.c`): `protocol_t` structs are registered with
  the host `Protocol` class as isa, adopted protocols are walked for
  `protocol_conformsToProtocol`, `class_conformsToProtocol` walks the
  superclass `baseProtocols` lists, `object_conformsToProtocol` handles
  class objects, and `protocol_getMethodDescription` searches the
  required/optional instance/class method lists (the types word is the
  single-x0 shim-call gap).
- Associated objects (`objc_assoc.c`): retain/copy/assign policies,
  serialised by the runtime mutex, dropped from the destroy path
  (`mb_objc_assoc_remove_all`); retain/copy/release happen outside the
  lock.
- Image registration: `mb_objc_register_image(handle_or_img)` is exported
  in `mb_objc.h` (`objc_class_register.c`); NULL is the main image, an
  `mb_image_t *` / dlopen handle is read strictly per handle through
  `mb_dyld_objc_sections`/`mb_dyld_get_section` (no fallback to the main
  image), and registration walks protocols -> selrefs -> classes
  (superclass-first) -> categories -> queued `+load` (append).  It is
  idempotent per handle and per classlist address.
- Varargs: `stringWithFormat:` and `NSLog` use a unified 8-byte stack-slot
  formatter (`mb_format_build_slots`) reading the caller SP published by
  the dispatch stub; test binaries route `_NSLog` through a guest
  trampoline in `objc_msgsend_stub.S`, and the registration script adds a
  weak `mb_shim_enter(c->sp)` hook in `src/arm64.c` `do_branch` for direct
  `_NSLog` calls in real apps.
- `NSMutableString` (`src/foundation/ns_mutable_string.c`) shares the
  NSString prefix layout, with buffers in the guest arena.
- Thread safety: weak/refcount tables use the `mb_thread.h` mutex;
  `objc_loadWeakRetained` retains under the lock
  (`mb_objc_retain_locked`) so a concurrent last release cannot free the
  object first.
- Arena-bounded buffers: objects and guest-visible buffers (strings, NSData
  bytes, ivar storage, `class_copyPropertyList` arrays) are bump-allocated
  from the runtime guest arena; arena slots are not reclaimed until process
  exit, and the registration script's `shim_free` hook skips arena pointers
  so host `free` is never called on them.

"""
    replace_once_marker(
        p("ARCHITECTURE.md"),
        "## Objective-C language gaps (agent C)",
        "\n## Design rules\n",
        "\n" + gaps_block + "## Design rules\n",
        "ARCHITECTURE.md agent C language gaps section",
    )

    # 6. ROADMAP.md: milestone 5 status + next work item.
    replace_once_marker(
        p("ROADMAP.md"),
        "| 5 | Basic Objective-C Foundation app | in development |",
        "| 5 | Basic Objective-C Foundation app | planned | ObjC runtime + "
        "Foundation; evaluate GNUstep / Darling |\n",
        "| 5 | Basic Objective-C Foundation app | in development | ObjC runtime "
        "+ minimal Foundation (agent C: ABI 2 metadata, dispatch stub, ARC/weak, "
        "NSString/NSArray/NSDictionary/NSNumber/NSData/NSException/NSError/"
        "NSLog; `tests/programs/agent-c/`) |\n",
        "ROADMAP.md milestone 5 row",
    )
    replace_once_marker(
        p("ROADMAP.md"),
        "5. ObjC runtime + minimal Foundation in-tree (from-scratch, no "
        "upstream)",
        "5. ObjC runtime and Foundation planning; pick reusable upstreams.\n",
        "5. ObjC runtime + minimal Foundation in-tree (from-scratch, no "
        "upstream); remaining: protocols, associated objects, blocks, `@throw` "
        "unwinding, stack-passed NSLog varargs, thread-safe weak refs.\n",
        "ROADMAP.md next work item 5",
    )
    replace_once_marker(
        p("ROADMAP.md"),
        "ObjC runtime + minimal Foundation + language gaps (agent C:",
        "| 5 | Basic Objective-C Foundation app | in development | ObjC runtime "
        "+ minimal Foundation (agent C: ABI 2 metadata, dispatch stub, ARC/weak, "
        "NSString/NSArray/NSDictionary/NSNumber/NSData/NSException/NSError/"
        "NSLog; `tests/programs/agent-c/`) |\n",
        "| 5 | Basic Objective-C Foundation app | in development | ObjC runtime "
        "+ minimal Foundation + language gaps (agent C: ABI 2 metadata, dispatch "
        "stub, ARC/weak, @property synthesis, blocks, protocols, associated "
        "objects, NSMutableString, stack-passed varargs, register_image; "
        "`tests/programs/agent-c/`) |\n",
        "ROADMAP.md milestone 5 row update",
    )
    replace_once_marker(
        p("ROADMAP.md"),
        "remaining: guest block copy/dispose helpers",
        "5. ObjC runtime + minimal Foundation in-tree (from-scratch, no "
        "upstream); remaining: protocols, associated objects, blocks, `@throw` "
        "unwinding, stack-passed NSLog varargs, thread-safe weak refs.\n",
        "5. ObjC runtime + minimal Foundation in-tree (from-scratch, no "
        "upstream): @property synthesis, blocks, protocols, associated objects, "
        "NSMutableString, stack-passed varargs and register_image landed; "
        "remaining: `@throw` unwinding, guest block copy/dispose helpers.\n",
        "ROADMAP.md next work item 5 update",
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
| Ivars / properties | CI-tested | ivar list parse + `class_getInstanceVariable`/`object_getIvar`/`object_setIvar`; `@property` synthesis from `property_list_t` (`@dynamic`/missing accessors, strong/copy/weak/assign, atomic/nonatomic, `getter=`/`setter=`, `V` ivar; no ivar -> not synthesized); `objc_getProperty*`/`objc_setProperty*`; introspection `class_getProperty`/`class_copyPropertyList`/`property_getName`/`property_getAttributes`/`class_getClassProperty`; ARC `.cxx_destruct` runs from the dealloc hook |
| NSString / NSMutableString / NSConstantString / `stringWithFormat:` | CI-tested | `%s %d %@ %f` stack-slot formats; NSMutableString `string`/`stringWithString:`/`stringWithCapacity:`/`appendString:`/`appendFormat:`/`setString:`/`copy` snapshot |
| NSArray / NSMutableArray / NSDictionary / NSMutableDictionary | CI-tested | literal constant collections + dynamic mutable collections |
| NSNumber (+ constant int/float/double classes) | CI-tested | int/bool/double values, `getValue:` |
| NSData | CI-tested | guest-arena bytes |
| NSException / NSError | CI-tested | object API; `@throw` records and returns (no unwinding) |
| NSThread / NSRunLoop | implemented | single-threaded singletons and no-op run/runMode |
| NSLog | CI-tested | stack-passed varargs (8-byte slots at the caller SP): `%d %@ %s %f` via the guest `_NSLog` trampoline and the `arm64.c` `mb_shim_enter` hook |
| Exception unwinding / `@try`/`@catch` landing pads | missing | personality entries are stubs; `@throw` does not unwind (DC-E1 c deferred) |
| Protocols (`protocol_t`, `conformsToProtocol`) | CI-tested | protocol registration (`Protocol` isa), adopted-protocol walk, class/object conformance, `protocol_getMethodDescription` (name in x0; types word is the single-x0 gap) |
| Blocks (libclosure ABI) | CI-tested | `NSConcreteStackBlock`/`NSConcreteMallocBlock`/`NSConcreteGlobalBlock` classes, `_Block_copy`/`_Block_release`, `__block` byref move/forwarding, captured block/object retain; guest copy/dispose helpers are a documented gap |
| Associated objects | CI-tested | retain/copy/assign policies, dropped on object destroy, mutex-serialised |
| `mb_objc_register_image(handle_or_img)` | CI-tested | NULL = main image; idempotent per image/handle/classlist; strict per-handle section reads; protocols -> selrefs -> classes -> categories -> queued `+load` |
| Thread-safe weak references | CI-tested | weak/refcount tables under the `mb_thread.h` mutex; `objc_loadWeakRetained` retains under the lock; concurrent release/load/store/destroy test |
| Documented gaps | explicit | guest block copy/dispose helper invocation and byref keep/destroy helpers, guest `copy` IMPs under COPY policy (retain fallback), `protocol_getMethodDescription` types word (single-x0 shim return), struct/union/array/vector `@property` synthesis, arena-bounded buffers (bump arena slots not reclaimed until process exit; `shim_free` skips them), `@throw` unwinding (DC-E1 c) |
"""
    replace_once_marker(
        p("COMPATIBILITY.md"),
        "## Objective-C runtime + minimal Foundation (agent C)",
        "CoreAudio, Metal.",
        "CoreAudio, Metal.\n" + compat_block,
        "COMPATIBILITY.md agent C section",
    )
    # Row updates for a tree where the previous agent C section was already
    # applied (the marker skips the block insert above; these replace the
    # old status rows with the current CI-tested rows).
    replace_once(
        p("COMPATIBILITY.md"),
        "| Ivars / properties | implemented | ivar list parse + "
        "`class_getInstanceVariable`/`object_getIvar`/`object_setIvar`; no "
        "`@property` accessor synthesis |\n",
        "| Ivars / properties | CI-tested | ivar list parse + "
        "`class_getInstanceVariable`/`object_getIvar`/`object_setIvar`; "
        "`@property` synthesis from `property_list_t` (`@dynamic`/missing "
        "accessors, strong/copy/weak/assign, atomic/nonatomic, "
        "`getter=`/`setter=`, `V` ivar; no ivar -> not synthesized); "
        "`objc_getProperty*`/`objc_setProperty*`; introspection "
        "`class_getProperty`/`class_copyPropertyList`/`property_getName`/"
        "`property_getAttributes`/`class_getClassProperty`; ARC "
        "`.cxx_destruct` runs from the dealloc hook |\n",
        "COMPATIBILITY.md ivars/properties row update",
    )
    replace_once(
        p("COMPATIBILITY.md"),
        "| NSString / NSConstantString / `stringWithFormat:` | CI-tested | "
        "`%s %d %@` and `%f` (guest stack FP snapshot) formats |\n",
        "| NSString / NSMutableString / NSConstantString / "
        "`stringWithFormat:` | CI-tested | `%s %d %@ %f` stack-slot formats; "
        "NSMutableString `string`/`stringWithString:`/`stringWithCapacity:`/"
        "`appendString:`/`appendFormat:`/`setString:`/`copy` snapshot |\n",
        "COMPATIBILITY.md string row update",
    )
    replace_once(
        p("COMPATIBILITY.md"),
        "| NSLog | CI-tested | constant formats; varargs beyond fixed "
        "registers are an explicit gap |\n",
        "| NSLog | CI-tested | stack-passed varargs (8-byte slots at the "
        "caller SP): `%d %@ %s %f` via the guest `_NSLog` trampoline and the "
        "`arm64.c` `mb_shim_enter` hook |\n",
        "COMPATIBILITY.md NSLog row update",
    )
    replace_once_marker(
        p("COMPATIBILITY.md"),
        "| Protocols (`protocol_t`, `conformsToProtocol`) | CI-tested |",
        "| Exception unwinding / `@try`/`@catch` landing pads | missing | "
        "personality entries are stubs; `@throw` does not unwind |\n",
        "| Exception unwinding / `@try`/`@catch` landing pads | missing | "
        "personality entries are stubs; `@throw` does not unwind (DC-E1 c "
        "deferred) |\n"
        "| Protocols (`protocol_t`, `conformsToProtocol`) | CI-tested | "
        "protocol registration (`Protocol` isa), adopted-protocol walk, "
        "class/object conformance, `protocol_getMethodDescription` (name in "
        "x0; types word is the single-x0 gap) |\n"
        "| Blocks (libclosure ABI) | CI-tested | "
        "`NSConcreteStackBlock`/`NSConcreteMallocBlock`/"
        "`NSConcreteGlobalBlock` classes, `_Block_copy`/`_Block_release`, "
        "`__block` byref move/forwarding, captured block/object retain; guest "
        "copy/dispose helpers are a documented gap |\n"
        "| Associated objects | CI-tested | retain/copy/assign policies, "
        "dropped on object destroy, mutex-serialised |\n"
        "| `mb_objc_register_image(handle_or_img)` | CI-tested | NULL = main "
        "image; idempotent per image/handle/classlist; strict per-handle "
        "section reads; protocols -> selrefs -> classes -> categories -> "
        "queued `+load` |\n"
        "| Thread-safe weak references | CI-tested | weak/refcount tables "
        "under the `mb_thread.h` mutex; `objc_loadWeakRetained` retains under "
        "the lock; concurrent release/load/store/destroy test |\n",
        "COMPATIBILITY.md status rows update",
    )
    replace_once(
        p("COMPATIBILITY.md"),
        "| Protocols, associated objects, blocks, `@property` synthesis, "
        "mutable strings | missing | no silent no-op: absent methods return "
        "nil/0 through normal lookup |\n",
        "| Documented gaps | explicit | guest block copy/dispose helper "
        "invocation and byref keep/destroy helpers, guest `copy` IMPs under "
        "COPY policy (retain fallback), `protocol_getMethodDescription` types "
        "word (single-x0 shim return), struct/union/array/vector `@property` "
        "synthesis, arena-bounded buffers (bump arena slots not reclaimed "
        "until process exit; `shim_free` skips them), `@throw` unwinding "
        "(DC-E1 c) |\n",
        "COMPATIBILITY.md old missing row replacement",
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
    replace_once_marker(
        p("CHANGELOG.md"),
        "from-scratch Objective-C runtime for ARM64 guests",
        "## 0.3.6 (in development)\n\n",
        "## 0.3.6 (in development)\n\n" + changelog_block,
        "CHANGELOG.md agent C entry",
    )
    gaps_changelog = """- objc: @property accessor synthesis from `property_list_t` (`@dynamic` and
  missing accessors: strong/copy/weak/assign, atomic/nonatomic,
  `getter=`/`setter=`, `V` ivar; no ivar -> not synthesized),
  `objc_getProperty*`/`objc_setProperty*`, property introspection
  (`class_getProperty`, `class_copyPropertyList`, `property_getName`/
  `Attributes`, `class_getClassProperty`) and ARC `.cxx_destruct` from the
  dealloc hook.
- objc: blocks ABI (Apple libclosure): `NSConcreteStackBlock`/
  `NSConcreteMallocBlock`/`NSConcreteGlobalBlock` objects,
  `_Block_copy`/`_Block_release`/`_Block_object_assign`/
  `_Block_object_dispose`, generic `__block` byref move/forwarding and
  captured block/object retain/release.
- objc: protocols as runtime types: `protocol_t` registration (`Protocol`
  isa), adopted-protocol walk (`protocol_conformsToProtocol`),
  `class_conformsToProtocol`/`object_conformsToProtocol`,
  `protocol_getMethodDescription` (name; types word is the single-x0 gap).
- objc: associated objects (`objc_setAssociatedObject`/`getAssociatedObject`/
  `removeAssociatedObjects`, retain/copy/assign policies, dropped on object
  destroy).
- objc: `mb_objc_register_image(handle_or_img)` export (NULL = main image;
  idempotent per image/handle/classlist; strict per-handle section reads;
  protocols -> selrefs -> classes -> categories -> queued `+load`).
- foundation: `NSMutableString` (`string`, `stringWithString:`,
  `stringWithCapacity:`, `appendString:`, `appendFormat:`, `setString:`,
  `copy` snapshot).
- objc/foundation: stack-passed varargs for NSLog and `stringWithFormat:`
  (unified 8-byte stack-slot formatter including `%f`; guest `_NSLog`
  trampoline and the `arm64.c` `mb_shim_enter` hook for direct calls);
  thread-safe weak references (`objc_loadWeakRetained` retains under the
  runtime lock).
- tests: eight more clang `-fobjc-arc` guest tests (`agent-c-properties`,
  `agent-c-blocks`, `agent-c-protocols`, `agent-c-assoc`, `agent-c-varargs`,
  `agent-c-mutable-string`, `agent-c-weak-concurrent`,
  `agent-c-register-image`).
- objc/foundation explicit gaps: guest block copy/dispose helper invocation
  and byref keep/destroy helpers, guest `copy` IMPs under COPY policy
  (retain fallback), `protocol_getMethodDescription` types word (single-x0
  shim return), struct/union/array/vector `@property` synthesis,
  arena-bounded buffers (bump arena slots not reclaimed until process exit;
  `shim_free` skips them), `@throw` unwinding (personality stubs).
"""
    replace_once_marker(
        p("CHANGELOG.md"),
        "- objc/foundation explicit gaps:",
        "## 0.3.6 (in development)\n\n",
        "## 0.3.6 (in development)\n\n" + gaps_changelog,
        "CHANGELOG.md agent C language gaps entry",
    )
    replace_once(
        p("CHANGELOG.md"),
        "- known gaps (explicit, not silent): `@throw` unwinding (personality "
        "stubs),\n"
        "  stack-passed NSLog variadics, protocols, associated objects, blocks,\n"
        "  `@property` synthesis, mutable strings, thread-safe weak references.\n",
        "- known gaps (explicit, not silent): `@throw` unwinding (personality "
        "stubs),\n"
        "  guest block copy/dispose helper invocation and byref keep/destroy\n"
        "  helpers, guest `copy` IMPs under COPY policy (retain fallback), the\n"
        "  `protocol_getMethodDescription` types word (single-x0 shim return),\n"
        "  struct/union/array/vector `@property` synthesis and arena-bounded\n"
        "  buffers (bump arena slots not reclaimed until process exit; "
        "`shim_free` skips them).\n",
        "CHANGELOG.md known gaps update",
    )

    # ------------------------------------------------------------ Wave 3 docs
    wave3_compat_rows = """| KVC (`valueForKey:` / `setValue:forKey:` + key paths) | CI-tested | getter/setter/ivar auto-discovery, `+accessInstanceVariablesDirectly`, NSNumber boxing, undefined-key methods, batch dictionary access; `tests/programs/agent-c/agent-c-kvc.m` |
| KVO (single key) | CI-tested | automatic setter KVO via per-class `NSKVONotifying_<Class>`, New/Old/Initial/Prior options, change dictionary kind/old/new keys, context-specific removal; `agent-c-kvo-basic.m`, `agent-c-kvo-options.m` |
| NSNotificationCenter / NSNotification / NSNotificationQueue | CI-tested | selector and block observations, name/object filtering, tokens, `userInfo`, synchronous queue enqueue; `agent-c-notification-selector.m`, `agent-c-notification-block.m` |
| NSMethodSignature / NSInvocation | CI-tested | type-encoding parser, integer/pointer arguments (indices 2..5), x0 return, `invokeWithTarget:`, `retainArguments`, `performSelector:`; `agent-c-invocation.m` |
| Method swizzling / replacement | CI-tested | `class_addMethod`, `class_replaceMethod`, `method_setImplementation`, `method_exchangeImplementations`, argument/return introspection, `object_setClass`; mutates the same method table used by class registration (host-registered Foundation/AppKit-path class methods can be swapped and restored); `agent-c-swizzle.m` |
| Class clusters / NS<->CF bridge | CI-tested | `__NSCFString`/`__NSCFArray`/`__NSCFDictionary`/`__NSCFNumber`/`__NSCFData` factories, cached NSString<->CFString/NSArray<->CFArray/NSNumber<->CFNumber/NSData<->CFData identity, type-ID mapping; `agent-c-bridging.m` |
| `@synchronized` | CI-tested | per-object recursive mutex, nested regions and guest thread exclusion; `agent-c-sync.m` |
| NSFastEnumeration | CI-tested | `countByEnumeratingWithState:objects:count:` on NSArray/NSDictionary with guest-arena batches; `agent-c-fastenum.m` |
| NSProxy | CI-tested | root proxy class with `methodSignatureForSelector:`/`forwardInvocation:` forwarding through `invokeWithTarget:`; `agent-c-proxy.m` |
| Struct/union `@property` synthesis | CI-tested | <=16-byte integer/pointer composites via a guest return trampoline (x0/x1) and host setter (x2/x3); **HFA structs (CGPoint/CGRect) are NOT synthesized** (no FP-field layout; use manual accessors); `agent-c-struct-property.m` |
| `+initialize` thread safety | CI-tested | one initializer per class, other threads wait on the init condition before dispatch; `agent-c-initialize-thread.m` |
| Weak zeroing stress | CI-tested | weak slots zeroed under concurrent allocate/release; `agent-c-weak-stress.m` |
| Documented gaps (Wave 3) | explicit | collection KVO (Insertion/Removal/Replacement, indexes key) and dotted KVO key paths not observed; observers not retained; direct ivar KVO needs manual will/did; NSInvocation struct/float/double args, struct returns, >4 user arguments and object return retention; direct `CFGetTypeID` on an NS object, CFDictionary -> NS, CFBoolean/CFURL/CFDate; HFA structs (CGPoint/CGRect) are not synthesized as properties, nor are FP/HFA or >16-byte structs and array/vector properties; swizzling classifies IMPs outside the main image segments as host; notification queue/coalescing is synchronous; enumeration mutation not detected; NSProxy default `methodSignatureForSelector:` is nil |
"""
    replace_once(
        p("COMPATIBILITY.md"),
        "| Thread-safe weak references | CI-tested | weak/refcount tables "
        "under the `mb_thread.h` mutex; `objc_loadWeakRetained` retains under "
        "the lock; concurrent release/load/store/destroy test |\n",
        "| Thread-safe weak references | CI-tested | weak/refcount tables "
        "under the `mb_thread.h` mutex; `objc_loadWeakRetained` retains under "
        "the lock; concurrent release/load/store/destroy test |\n"
        + wave3_compat_rows,
        "COMPATIBILITY.md Wave 3 rows",
    )
    wave3_arch = """## Wave 3 Objective-C runtime breadth (agent C)

`src/objc_guest_call.c` re-enters the ARM64 engine for guest IMPs called
from host code (KVC accessors, KVO observers, notification selectors and
blocks, NSInvocation targets, NSProxy forwarding) through a synthetic
trampoline page, capturing x0/x1/v0 and passing d0; nested calls keep
every caller stack acceptable to `mem_ok()` by appending the seen stacks
as segments to the main and active images.  `src/objc_kvc.c` implements
KVC accessor/ivar discovery and key paths, `src/objc_kvo.c` the observer
table and per-class `NSKVONotifying_<Class>` setter overrides,
`src/foundation/ns_notification_center.c` NSNotification/Center/Queue,
`src/objc_invocation.c` NSMethodSignature/NSInvocation,
`src/objc_swizzle.c` method replacement/exchange/introspection,
`src/objc_cluster.c` the `__NSCF*` class clusters and the cached
NS<->CF bridge, `src/objc_sync.c` the per-object recursive
`@synchronized` table, `src/objc_fastenum.c` NSArray/NSDictionary
enumeration batches in the guest arena, and `src/objc_proxy.c` NSProxy
forwarding; `objc_class_register.c` serialises `+initialize` with a
condition variable; `objc_properties.c` synthesizes accessors for
<=16-byte integer/pointer struct/union properties through a guest return
trampoline page attached to the image being registered (HFA structs such
as CGPoint/CGRect are skipped: no FP-field synthesis).  Known gaps are
listed in COMPATIBILITY.md (Documented gaps (Wave 3)).

"""
    replace_once_marker(
        p("ARCHITECTURE.md"),
        "## Wave 3 Objective-C runtime breadth (agent C)",
        "## Objective-C Cocoa classes, IMP returns and ObjCApp (agent D)\n",
        wave3_arch
        + "## Objective-C Cocoa classes, IMP returns and ObjCApp (agent D)\n",
        "ARCHITECTURE.md Wave 3 section",
    )
    wave3_roadmap = """## Objective-C runtime breadth (agent C, Wave 3)

Landed: KVC (`valueForKey:`/`setValue:` + key paths), KVO (single key,
automatic setter KVO, New/Old/Initial/Prior), NSNotificationCenter and
NSNotificationQueue, NSMethodSignature/NSInvocation, method swizzling /
replacement, `__NSCF*` class clusters + NS<->CF bridge, `@synchronized`,
NSFastEnumeration, NSProxy forwarding, struct/union `@property` synthesis
(<=16 bytes non-FP; HFA structs such as CGPoint/CGRect are skipped),
`+initialize` thread safety.  Remaining gaps:
collection KVO and dotted KVO key paths, NSInvocation struct/float
arguments and struct returns, direct CFGetTypeID on NS objects,
CFDictionary -> NS, HFA (CGPoint/CGRect) and >16-byte struct properties,
enumeration mutation detection, notification queue coalescing.  Tests:
`tests/programs/agent-c/agent-c-kvc.m`, `agent-c-kvo-basic.m`,
`agent-c-kvo-options.m`, `agent-c-notification-selector.m`,
`agent-c-notification-block.m`, `agent-c-invocation.m`,
`agent-c-swizzle.m`, `agent-c-bridging.m`, `agent-c-struct-property.m`,
`agent-c-sync.m`, `agent-c-initialize-thread.m`,
`agent-c-weak-stress.m`, `agent-c-fastenum.m`, `agent-c-proxy.m`.

"""
    replace_once_marker(
        p("ROADMAP.md"),
        "## Objective-C runtime breadth (agent C, Wave 3)",
        "## Next work items\n",
        wave3_roadmap + "## Next work items\n",
        "ROADMAP.md Wave 3 section",
    )
    wave3_changelog = """- objc: Wave 3 runtime breadth (agent C): KVC (`valueForKey:`/
  `setValue:` + key paths + `+accessInstanceVariablesDirectly`),
  KVO (single-key observation, per-class `NSKVONotifying_<Class>`
  setter overrides, New/Old/Initial/Prior and change dictionary keys),
  NSNotificationCenter/NSNotification/NSNotificationQueue (selector +
  block observations, tokens, userInfo), NSMethodSignature/NSInvocation
  (subset b: integer/pointer args, x0 return), method swizzling and
  replacement API, `__NSCF*` class clusters + cached NS<->CF bridge,
  `@synchronized` per-object recursive mutex, NSFastEnumeration for
  NSArray/NSDictionary, NSProxy forwarding, struct/union `@property`
  synthesis (<=16 bytes non-FP; HFA CGPoint/CGRect skipped), and
  `+initialize` thread safety; 14 new
  guest tests in `tests/programs/agent-c/` (`agent-c-kvc`,
  `agent-c-kvo-basic`, `agent-c-kvo-options`,
  `agent-c-notification-selector`, `agent-c-notification-block`,
  `agent-c-invocation`, `agent-c-swizzle`, `agent-c-bridging`,
  `agent-c-struct-property`, `agent-c-sync`, `agent-c-initialize-thread`,
  `agent-c-weak-stress`, `agent-c-fastenum`, `agent-c-proxy`).
- known gaps (explicit, not silent): collection KVO and dotted KVO key
  paths, NSInvocation struct/float/double arguments and struct returns,
  direct `CFGetTypeID` on NS objects and CFDictionary -> NS,
  HFA (CGPoint/CGRect) and >16-byte struct properties, enumeration mutation detection,
  notification queue coalescing, NSProxy default methodSignature nil.

"""
    replace_once_marker(
        p("CHANGELOG.md"),
        "- objc: Wave 3 runtime breadth (agent C):",
        "## 0.3.6 (in development)\n\n",
        "## 0.3.6 (in development)\n\n" + wave3_changelog,
        "CHANGELOG.md Wave 3 entry",
    )

    # ------------------------------------------------------------ Wave 4 docs
    # Update the Wave 3 rows that said HFA structs are not synthesized and the
    # old generic gaps row, then append the Wave 4 rows / sections.
    replace_once_marker(
        p("COMPATIBILITY.md"),
        "HFA geometry structs (CGPoint/CGSize/CGRect) are synthesized",
        "| Struct/union `@property` synthesis | CI-tested | <=16-byte "
        "integer/pointer composites via a guest return trampoline (x0/x1) and "
        "host setter (x2/x3); **HFA structs (CGPoint/CGRect) are NOT "
        "synthesized** (no FP-field layout; use manual accessors); "
        "`agent-c-struct-property.m` |\n",
        "| Struct/union `@property` synthesis | CI-tested | <=16-byte "
        "integer/pointer composites via a guest return trampoline (x0/x1) and "
        "host setter (x2/x3); HFA geometry structs (CGPoint/CGSize/CGRect) "
        "are synthesized (guest HFA getter trampoline returning d0..d1/d0..d3, "
        "host setter reading the guest FP snapshot); other HFA structs and "
        ">16-byte/array/vector composites are not synthesized; "
        "`agent-c-struct-property.m`, `agent-c-hfa-property.m` |\n",
        "COMPATIBILITY.md HFA property row update",
    )
    replace_once_marker(
        p("COMPATIBILITY.md"),
        "non-geometry HFA and >16-byte/array/vector `@property` synthesis, "
        "arena-bounded buffers",
        "| Documented gaps | explicit | guest block copy/dispose helper "
        "invocation and byref keep/destroy helpers, guest `copy` IMPs under "
        "COPY policy (retain fallback), `protocol_getMethodDescription` types "
        "word (single-x0 shim return), struct/union/array/vector `@property` "
        "synthesis, arena-bounded buffers (bump arena slots not reclaimed "
        "until process exit; `shim_free` skips them), `@throw` unwinding "
        "(DC-E1 c) |\n",
        "| Documented gaps | explicit | guest block copy/dispose helper "
        "invocation and byref keep/destroy helpers, guest `copy` IMPs under "
        "COPY policy (retain fallback), `protocol_getMethodDescription` types "
        "word (single-x0 shim return), non-geometry HFA and >16-byte/array/"
        "vector `@property` synthesis, arena-bounded buffers (bump arena "
        "slots not reclaimed until process exit; `shim_free` skips them), "
        "`@throw` unwinding (DC-E1 c) |\n",
        "COMPATIBILITY.md generic gaps row update",
    )
    wave4_compat_rows = """| HFA geometry `@property` synthesis | CI-tested | CGPoint/CGSize (d0..d1) and CGRect (d0..d3) getter trampoline + host setter reading the guest FP snapshot; other HFA structs remain unsynthesized; `agent-c-hfa-property.m` |
| Collection KVO (count) | CI-tested | observing `count` on NSMutableArray/NSMutableDictionary emits Prior and did-change notifications (Old/New counts) from addObject:/removeLastObject/setObject:forKey: (new key)/removeObjectForKey:; insertion/removal/replacement kinds and index sets deferred; `agent-c-kvo-collection.m` |
| NSInvocation FP / struct / HFA | CI-tested | double/float and geometry HFA arguments/returns, <=16-byte struct arguments/returns, object return retention, object-argument retention with retainArguments; host targets take FP args through the guest FP snapshot and do not capture HFA returns; `agent-c-invocation-fp.m`, `agent-c-invocation-struct.m` |
| NSMutableData / NSSet / NSMutableSet / NSOrderedSet / NSIndexPath | CI-tested | mutable data append/grow/setLength; linear-array sets with membership equality and fast enumeration; ordered set order-sensitive equality; index paths; NSNumber `+numberWithUnsignedLongLong:`/`-unsignedLongLongValue`; `agent-c-nsmutabledata.m`, `agent-c-nsset.m` |
| Bridging Wave 4 (CFBoolean/CFURL/CFDate/CFNumber/CFDictionary) | CI-tested | bool NSNumber <-> immortal CFBoolean, integer/double NSNumber <-> CFNumber (type-preserving), file NSURL <-> CFURL, NSDate <-> CFDate (978307200 s offset), CFDictionary -> NS by cache identity or with a caller key list, NS-object CF type-ID map; `agent-c-bridging2.m` |
| Notification queue / coalescing | CI-tested | PostNow synchronous, PostASAP/PostWhenIdle pending flushed on E's main queue through a synthetic guest trampoline (`mb_dispatch_main_queue_pump`), coalescing OnName/OnSender, dequeueNotificationsMatching:coalesceMask:, queued block observers; `agent-c-notification-queue.m` |
| Constant-string isa symbol | CI-tested | `___CFConstantStringClassReference` / `__CFConstantStringClassReference` resolve to the NSConstantString class object; 32-byte Apple `__CFConstantString` literal layout read by `mb_nsstring_cstr`; `agent-c-constant-string.m` |
| Documented gaps (Wave 4) | explicit | non-geometry HFA structs and >16-byte/array/vector properties; collection KVO limited to `count` (no insertion/removal/replacement kinds or index sets, other keys need manual will/did) and dotted key paths; host-target NSInvocation HFA returns uncaptured; NSInvocation >4 user arguments and non-HFA structs >16 bytes; direct `CFGetTypeID` on an NS object is 0 (use `mb_objc_bridge_get_type_id`); CFDictionary -> NS without a key list only by cache identity (D's public CF API has no key enumeration; request `CFDictionaryGetKeysAndValues`); non-file NSURL bridging; NSNumber `numberWithChar:` bridges to CFBoolean; NSSet has no hashing (linear search), no NSMutableOrderedSet and no set operators; enumeration mutation not detected; notification `forModes:` ignored; direct ivar KVO needs manual will/did |
"""
    compat_wave3_gaps_old = (
        "| Documented gaps (Wave 3) | explicit | collection KVO "
        "(Insertion/Removal/Replacement, indexes key) and dotted KVO key "
        "paths not observed; observers not retained; direct ivar KVO needs "
        "manual will/did; NSInvocation struct/float/double args, struct "
        "returns, >4 user arguments and object return retention; direct "
        "`CFGetTypeID` on an NS object, CFDictionary -> NS, "
        "CFBoolean/CFURL/CFDate; HFA structs (CGPoint/CGRect) are not "
        "synthesized as properties, nor are FP/HFA or >16-byte structs and "
        "array/vector properties; swizzling classifies IMPs outside the main "
        "image segments as host; notification queue/coalescing is "
        "synchronous; enumeration mutation not detected; NSProxy default "
        "`methodSignatureForSelector:` is nil |\n"
    )
    compat_wave3_gaps_new = (
        "| Documented gaps (Wave 3, superseded in part by Wave 4) | explicit | "
        "dotted KVO key paths not observed; observers not retained; direct "
        "ivar KVO needs manual will/did; NSInvocation >4 user arguments and "
        "non-HFA structs >16 bytes; swizzling classifies IMPs outside the "
        "main image segments as host; enumeration mutation not detected; "
        "NSProxy default `methodSignatureForSelector:` is nil; see "
        "Documented gaps (Wave 4) for the current residual |\n"
    )
    replace_once_marker(
        p("COMPATIBILITY.md"),
        "| Documented gaps (Wave 3, superseded in part by Wave 4) | explicit |",
        compat_wave3_gaps_old,
        compat_wave3_gaps_new + wave4_compat_rows,
        "COMPATIBILITY.md Wave 4 rows",
    )
    wave4_arch = """## Wave 4 Objective-C runtime breadth (agent C)

`src/objc_properties.c` synthesizes `@property` accessors for the geometry
HFA structs CGPoint/CGSize (two doubles) and CGRect (four doubles): the
getter is a guest trampoline in `src/objc_guest_call.c` that loads d0..d3
from a guest-arena slot filled by the host helper, and the setter is a host
IMP reading the caller's doubles from the guest FP snapshot saved by the
dispatch stub.  `src/objc_guest_call.c` also extends the guest-call
trampoline to pass d0..d3 and capture v0..v3 (used by NSInvocation) and
adds a generic host-call trampoline page so E's dispatch queues can reach
host flush functions.  `src/objc_proxy_collection.c` plus mutation hooks in
`src/foundation/nscollections.c` emit manual KVO will/did-change
notifications for the `count` key of NSMutableArray and
NSMutableDictionary.  `src/objc_invocation.c` supports float/double and
geometry HFA arguments and returns, 16-byte structs, and retains object
returns until the invocation is destroyed.  `src/foundation/ns_mutable_data.c`,
`ns_set.c` and `ns_indexpath.c` add NSMutableData, NSSet/NSMutableSet,
NSOrderedSet and NSIndexPath; `nsnumber.c` adds
`+numberWithUnsignedLongLong:`/`-unsignedLongLongValue`.  `src/objc_cluster.c`
bridges CFBoolean/CFURL/CFDate/CFNumber/CFDictionary (CFDictionary -> NS
needs a caller key list because agent D's public CF API has no key
enumeration; coordination request `CFDictionaryGetKeysAndValues`), and
`ns_notification_center.c` implements the NSNotificationQueue pending
list, coalescing, dequeue and dispatch-scheduled flush plus queued block
observers guarded by `__has_include("../mb_dispatch.h")` (synchronous
fallback).  `objc_runtime_dylib_bootstrap.c` maps
`___CFConstantStringClassReference` to the NSConstantString class object
for Apple `-fconstant-cfstrings` literals and `nsstring.c` reads the
32-byte `__CFConstantString` layout.  Known gaps are listed in
COMPATIBILITY.md (Documented gaps (Wave 4)).

"""
    replace_once_marker(
        p("ARCHITECTURE.md"),
        "## Wave 4 Objective-C runtime breadth (agent C)",
        "## Objective-C Cocoa classes, IMP returns and ObjCApp (agent D)\n",
        wave4_arch
        + "## Objective-C Cocoa classes, IMP returns and ObjCApp (agent D)\n",
        "ARCHITECTURE.md Wave 4 section",
    )
    wave4_roadmap = """## Objective-C runtime breadth (agent C, Wave 4)

Landed: HFA geometry `@property` synthesis (CGPoint/CGSize/CGRect),
collection KVO for `count` on mutable arrays/dictionaries, NSInvocation
float/double and geometry HFA arguments/returns, 16-byte structs and object
return retention, NSMutableData / NSSet / NSMutableSet / NSOrderedSet /
NSIndexPath, NSNumber unsigned long long, CFBoolean/CFURL/CFDate/CFNumber/
CFDictionary bridging and the NS-object CF type-ID map, NSNotificationQueue
pending/coalescing/dequeue with dispatch-scheduled flush, and the Apple
`___CFConstantStringClassReference` symbol mapping.  Remaining gaps:
non-geometry HFA and >16-byte struct properties, collection KVO kinds other
than count (insertion/removal/replacement, index sets) and dotted key
paths, host-target NSInvocation HFA returns, direct CFGetTypeID on NS
objects, CFDictionary -> NS key enumeration (`CFDictionaryGetKeysAndValues`
request to agent D), enumeration mutation detection, NSSet hashing/mutable
ordered set/set operators.  Tests: 9 new guest tests in
`tests/programs/agent-c/` (`agent-c-constant-string`, `agent-c-hfa-property`,
`agent-c-kvo-collection`, `agent-c-invocation-fp`,
`agent-c-invocation-struct`, `agent-c-nsmutabledata`, `agent-c-nsset`,
`agent-c-bridging2`, `agent-c-notification-queue`).

"""
    replace_once_marker(
        p("ROADMAP.md"),
        "## Objective-C runtime breadth (agent C, Wave 4)",
        "## Next work items\n",
        wave4_roadmap + "## Next work items\n",
        "ROADMAP.md Wave 4 section",
    )
    wave4_changelog = """- objc: Wave 4 runtime breadth (agent C): HFA geometry `@property`
  synthesis (CGPoint/CGSize/CGRect; other HFA structs still unsynthesized),
  collection KVO count notifications for NSMutableArray/NSMutableDictionary,
  NSInvocation float/double and geometry HFA arguments/returns, <=16-byte
  struct arguments/returns and object return retention, NSMutableData,
  NSSet/NSMutableSet, NSOrderedSet, NSIndexPath and NSNumber
  `+numberWithUnsignedLongLong:`/`-unsignedLongLongValue`, CFBoolean/CFURL/
  CFDate/CFNumber/CFDictionary bridging and the NS-object CF type-ID map,
  NSNotificationQueue pending/coalescing/dequeue with dispatch-scheduled
  flush and queued block observers, and the
  `___CFConstantStringClassReference` constant-string isa symbol mapping
  with the 32-byte `__CFConstantString` layout; 9 new guest tests
  (`agent-c-constant-string`, `agent-c-hfa-property`,
  `agent-c-kvo-collection`, `agent-c-invocation-fp`,
  `agent-c-invocation-struct`, `agent-c-nsmutabledata`, `agent-c-nsset`,
  `agent-c-bridging2`, `agent-c-notification-queue`).
- known gaps (explicit, not silent): non-geometry HFA and >16-byte/array/
  vector struct properties; collection KVO only for `count` (no
  insertion/removal/replacement kinds or index sets) and dotted KVO key
  paths; host-target NSInvocation HFA returns and >4 user arguments;
  direct `CFGetTypeID` on NS objects; CFDictionary -> NS without a caller
  key list (no key enumeration in the public CF API); non-file NSURL
  bridging; NSSet linear search and no NSMutableOrderedSet/set operators;
  enumeration mutation not detected; notification forModes ignored.

"""
    replace_once_marker(
        p("CHANGELOG.md"),
        "- objc: Wave 4 runtime breadth (agent C):",
        "## 0.3.6 (in development)\n\n",
        "## 0.3.6 (in development)\n\n" + wave4_changelog,
        "CHANGELOG.md Wave 4 entry",
    )

    print("registration check passed (dry run)" if CHECK
          else "registration applied successfully")


if __name__ == "__main__":
    main()
