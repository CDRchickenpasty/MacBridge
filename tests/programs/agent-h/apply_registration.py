#!/usr/bin/env python3
"""Apply agent H's registration requests to a coordinator-owned MacBridge tree.

Usage:
    python3 tests/programs/agent-h/apply_registration.py [--check] [repo-root]

This is the executable form of the agent H registration requests in
tests/programs/agent-h/DESIGN.md.  The agent H branch itself only adds owned
files; the shared files (src/shims.c, tests/run.sh, tests/programs.manifest
comments, .github/workflows/agent-h-foundation-io.yml is branch-local, and
the docs) are patched only here.

Every edit is anchored on exact existing text.  The script is idempotent:
when the replacement text is already present the edit is skipped; otherwise
the anchor must occur exactly once, so it fails loudly when the tree has
moved on.  --check performs a dry run without writing.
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


def ensure_block(path, marker, old, new, label):
    """Insert a docs block once, even if later agents inserted text next to
    the old anchor (the block is recognized by its own marker text)."""
    text = read_text(path)
    if marker in text:
        print(f"ok {path}: {label} (already applied)")
        return
    replace_once(path, old, new, label)


def ensure_manifest_comment(path, header):
    text = read_text(path)
    if header in text:
        print(f"ok {path}: agent H manifest comment (already applied)")
        return
    if CHECK:
        print(f"would patch {path}: agent H manifest comment")
        return
    with open(path, "a", encoding="utf-8") as f:
        f.write("\n" + header + "\n")
    print(f"patched {path}: agent H manifest comment")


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

    # The Makefile and tests/run.sh build already use wildcards for the new
    # source files and mb_*.h; verify them instead of adding duplicate objects.
    mk = read_text(p("Makefile"))
    for needle in ("$(wildcard src/foundation/*.c)", "$(wildcard src/mb_*.h)"):
        if needle not in mk:
            raise SystemExit(f"Makefile: missing wildcard {needle}")
    print("ok Makefile: foundation/*.c and mb_*.h wildcards include agent H")
    run = read_text(p("tests", "run.sh"))
    if '"$HERE"/src/foundation/*.c' not in run:
        raise SystemExit("tests/run.sh: missing foundation/*.c wildcard")
    print("ok tests/run.sh: foundation/*.c wildcard includes agent H")

    # 1. src/shims.c: include, init call and lookup hook.
    shims_path = p("src", "shims.c")
    if '#include "mb_foundation_io.h"' in read_text(shims_path):
        print(f"ok {shims_path}: shims.c include mb_foundation_io.h "
              "(already applied)")
    else:
        replace_once(
            shims_path,
            '#include "shims.h"\n',
            '#include "mb_foundation_io.h"\n'
            '#include "shims.h"\n',
            "shims.c include mb_foundation_io.h",
        )
    replace_once(
        p("src", "shims.c"),
        "void mb_shims_init(void) {\n"
        "    mb_stdoutp = stdout;\n"
        "    mb_stderrp = stderr;\n"
        "    mb_stdinp = stdin;\n"
        "}\n",
        "void mb_shims_init(void) {\n"
        "    mb_stdoutp = stdout;\n"
        "    mb_stderrp = stderr;\n"
        "    mb_stdinp = stdin;\n"
        "    mb_foundation_io_init();\n"
        "}\n",
        "shims.c mb_foundation_io_init in mb_shims_init",
    )
    replace_once(
        p("src", "shims.c"),
        '    if (strcmp(name, "_environ") == 0) return &environ;\n'
        "    return NULL;\n"
        "}\n",
        '    if (strcmp(name, "_environ") == 0) return &environ;\n'
        "    void *hio = mb_foundation_io_lookup_symbol(name);\n"
        "    if (hio) return hio;\n"
        "    return NULL;\n"
        "}\n",
        "shims.c mb_foundation_io_lookup_symbol wiring",
    )

    # 2. tests/run.sh: agent H suite hook before the compiled ARM64 block.
    agent_h_block = """  # ---- agent H: Foundation I/O and serialization ObjC guest tests
  # run-agent-h.sh emits one RESULT line per test:
  #   RESULT <name> PASS|FAIL interp=<rc> jit=<rc> eq=yes|no marker=yes|no
  # The hook turns each PASS into one PASS check plus one
  # "PASS: JIT differential <name> == interpreter" comparison.
  if command -v clang >/dev/null 2>&1 && command -v ld64.lld >/dev/null 2>&1; then
    ALOG="$BUILD/agent-h.log"
    bash "$HERE/tests/programs/agent-h/run-agent-h.sh" > "$ALOG" 2>&1
    ah_seen=0
    while read -r ah_tag ah_name ah_status ah_rest; do
      [[ "$ah_tag" == "RESULT" ]] || continue
      ah_seen=$((ah_seen + 1))
      if [[ "$ah_status" == "PASS" && "$ah_rest" == *"eq=yes"* ]]; then
        ok "agent H: $ah_name (interpreter == JIT, rc=0)"
        ok "JIT differential $ah_name == interpreter"
      else
        bad "agent H: $ah_name ($ah_rest)"
        bad "JIT differential $ah_name == interpreter"
      fi
    done < <(grep '^RESULT ' "$ALOG")
    if [[ $ah_seen == 0 ]]; then
      bad "agent H Foundation I/O suite (no results; see build/agent-h.log)"
      tail -30 "$ALOG"
    elif ! grep -q '^agent-h: Passed: .*Failed: 0' "$ALOG"; then
      tail -30 "$ALOG"
    fi
  else
    skip "agent H Foundation I/O tests (clang/ld64.lld not installed)"
  fi

"""
    runsh_path = p("tests", "run.sh")
    if "agent H: Foundation I/O and serialization ObjC guest tests" in read_text(runsh_path):
        print(f"ok {runsh_path}: tests/run.sh agent H suite hook "
              "(already applied)")
    else:
        replace_once(
            runsh_path,
            "  # ---- compiled ARM64 Mach-O programs (Clang + LLVM ld64.lld)\n",
            agent_h_block
            + "  # ---- compiled ARM64 Mach-O programs (Clang + LLVM ld64.lld)\n",
            "tests/run.sh agent H suite hook",
        )

    # 3. tests/programs.manifest: agent H tests use the ObjC runner, so only
    #    a comment is added (no build-clang-programs.sh entry).
    ensure_manifest_comment(
        p("tests", "programs.manifest"),
        "# Agent H: Foundation I/O + serialization ObjC tests run via "
        "tests/programs/agent-h/run-agent-h.sh (not built by "
        "build-clang-programs.sh).",
    )

    # 1b. Wave 3: src/main.c link-context hook for agent H guest re-entry
    # (custom NSCoding callbacks, URLSession completion blocks and NSTimer
    # guest targets).  Patched only when the Wave 3 H header is present, so
    # the script stays safe on a fresh base tree without the new H files.
    hdr_path = p("src", "mb_foundation_io.h")
    hdr_has_hook = (os.path.exists(hdr_path) and
                    "mb_foundation_io_set_link_ctx" in read_text(hdr_path))
    if hdr_has_hook:
        main_path = p("src", "main.c")
        replace_once(
            main_path,
            '#include "mb_dispatch.h"\n#include "mb_objc.h"\n',
            '#include "mb_dispatch.h"\n#include "mb_objc.h"\n'
            '#include "mb_foundation_io.h"\n',
            "main.c include mb_foundation_io.h",
        )
        replace_once(
            main_path,
            "    mb_appkit_set_link_ctx(&ctx);\n"
            "    mb_dispatch_set_link_ctx(&ctx);\n",
            "    mb_appkit_set_link_ctx(&ctx);\n"
            "    mb_dispatch_set_link_ctx(&ctx);\n"
            "    mb_foundation_io_set_link_ctx(&ctx);\n",
            "main.c mb_foundation_io_set_link_ctx(&ctx)",
        )
        replace_once(
            main_path,
            "    mb_xpc_set_link_ctx(NULL);\n"
            "    mb_appkit_set_link_ctx(NULL);\n",
            "    mb_xpc_set_link_ctx(NULL);\n"
            "    mb_appkit_set_link_ctx(NULL);\n"
            "    mb_foundation_io_set_link_ctx(NULL);\n",
            "main.c mb_foundation_io_set_link_ctx(NULL)",
        )
    else:
        print("ok src/main.c: Wave 3 link ctx hook skipped (new H header absent)")

    # 4. Docs blocks.
    arch_block = """## Foundation I/O and serialization (agent H)

`src/mb_foundation_io.h` and `src/foundation/ns_file_manager.c`, `ns_url.c`,
`ns_plist.c`, `ns_json.c`, `ns_user_defaults.c`, `ns_bundle.c`, `ns_date.c`,
`ns_regex.c` add NSFileManager, file NSURL, NSData file operations,
NSPropertyListSerialization (XML + bplist00 parse via agent D's
CFBinaryPListCreate and a bplist00 emitter), NSJSONSerialization + NSNull,
NSUserDefaults persistence, minimal NSBundle, NSDate and POSIX
NSRegularExpression.  Classes register through the objc_internal.h host-class
path available on main; guest `_OBJC_CLASS_$_` imports resolve through
`mb_foundation_io_lookup_symbol` (registration wires it into mb_shim_lookup
and calls mb_foundation_io_init from mb_shims_init).  Guest-visible buffers
use mb_objc_guest_alloc.  Tests live in `tests/programs/agent-h/` with
`run-agent-h.sh` and idempotent registration in `apply_registration.py`; see
its DESIGN.md for the approved DH-E1..DH-E6 scope and known gaps.  No
existing Foundation or CF file is edited.

"""
    ensure_block(
        p("ARCHITECTURE.md"),
        "## Foundation I/O and serialization (agent H)\n",
        "## Design rules\n",
        arch_block + "## Design rules\n",
        "ARCHITECTURE.md agent H section",
    )
    compat_block = """## Foundation I/O and serialization (agent H)

| Feature | Status | Notes |
|---|---|---|
| NSFileManager | CI-tested | defaultManager; create/remove/list directories, fileExists; recursive remove; NSError ** on failures |
| NSURL (file URLs) | CI-tested | fileURLWithPath:, path, isFileURL; no non-file schemes or percent-encoding |
| NSData file operations | CI-tested | dataWithContentsOfFile:, writeToFile:atomically: |
| NSPropertyListSerialization | CI-tested | XML parse/emit + bplist00 emit; bplist00 parse via D's CFBinaryPListCreate; options must be 0 |
| NSJSONSerialization + NSNull | CI-tested | strict parse/emit for strings/numbers/bool/null/arrays/dicts; no options/streaming |
| NSUserDefaults | CI-tested | in-memory values + registered defaults; atomic XML plist under MB_USERDEFAULTS_DIR/TMPDIR//tmp |
| NSBundle | implemented | mainBundle, bundlePath (MB_BUNDLE_PATH or launch command line), pathForResource:ofType: in Contents/Resources/Resources/bundle dir; no nib loading |
| NSDate | CI-tested | date, dateWithTimeIntervalSince1970:, timeIntervalSince1970, UTC description, equality |
| NSRegularExpression | CI-tested | POSIX ERE byte semantics; options 0/CaseInsensitive; numberOfMatchesInString:options:range: only |
| JSON/plist options, streaming, ICU regex, nib loading, proxy/relative dates | missing | explicit errors or documented limits; not claimed |

"""
    ensure_block(
        p("COMPATIBILITY.md"),
        "## Foundation I/O and serialization (agent H)\n",
        "## AArch64 instruction engine (`src/arm64.c`)\n",
        compat_block + "## AArch64 instruction engine (`src/arm64.c`)\n",
        "COMPATIBILITY.md agent H table",
    )
    changelog_block = """- foundation: agent H I/O and serialization breadth — NSFileManager
  (create/remove/list/exists), file NSURL, NSData
  dataWithContentsOfFile:/writeToFile:atomically:, NSPropertyListSerialization
  XML parse/emit and bplist00 emit plus bplist00 parse through agent D's
  CFBinaryPListCreate, NSJSONSerialization + NSNull, NSUserDefaults
  persistence, minimal NSBundle, NSDate and POSIX NSRegularExpression;
  registered via the objc_internal.h host-class path and
  mb_foundation_io_lookup_symbol; tests in `tests/programs/agent-h/`
  (`run-agent-h.sh`, idempotent `apply_registration.py`); validated
  branch-locally with `make` and `tests/run.sh`.
"""
    ensure_block(
        p("CHANGELOG.md"),
        "- foundation: agent H I/O and serialization breadth — NSFileManager\n",
        "## 0.3.6 (in development)\n\n",
        "## 0.3.6 (in development)\n\n" + changelog_block,
        "CHANGELOG.md agent H entry",
    )
    wave3_arch_block = """## Keyed archiving and Foundation breadth (agent H, Wave 3)

`src/mb_keyed_archiver.h` and `src/foundation/ns_keyed_archiver.c`,
`ns_keyed_unarchiver.c`, `ns_value.c`, `ns_index_set.c`, `ns_locale.c`,
`ns_timezone.c`, `ns_calendar.c`, `ns_date_formatter.c`,
`ns_number_formatter.c`, `ns_process_info.c`, `ns_file_handle.c`,
`ns_timer.c`, `ns_runloop_additions.c`, `ns_url_session.c` add
NSKeyedArchiver/NSKeyedUnarchiver (bplist00 graph with an H-owned reader
preserving UID and null, custom NSCoding via guest re-entry, dictionary
fallback for nib class dicts), NSValue/NSIndexSet, ICU-lite formatters /
locale / fixed-offset timezone / Gregorian calendar, NSProcessInfo from
`_NXArgc`/`_NXArgv`/`_environ`, NSFileHandle, NSTimer on agent D's
public CFRunLoopTimer APIs, the single NSRunLoop `addTimer:forMode:`
addition, NSURL HTTP components and a synchronous plain-HTTP NSURLSession
over host sockets, NSBundle `en.lproj`/`inDirectory:`, plist all
types/options and JSON options.  Tests in `tests/programs/agent-h/` (12
new tests plus a loopback HTTP fixture); `apply_registration.py` adds the
main.c link-context hook; no existing Foundation, CF or AppKit file is
edited.

"""
    ensure_block(
        p("ARCHITECTURE.md"),
        "## Keyed archiving and Foundation breadth (agent H, Wave 3)\n",
        "## Foundation I/O and serialization (agent H)\n",
        wave3_arch_block + "## Foundation I/O and serialization (agent H)\n",
        "ARCHITECTURE.md agent H Wave 3 section",
    )
    wave3_compat_block = """## Keyed archiving and Foundation breadth (agent H, Wave 3)

| Feature | Status | Notes |
|---|---|---|
| NSKeyedArchiver/NSKeyedUnarchiver | CI-tested | bplist00 graph; custom NSCoding via guest callbacks; NSValue/NSIndexSet; binary output only; dictionary fallback for AppKit class dicts (D nib contract) |
| NSValue/NSIndexSet | CI-tested | scalar/pointer/struct NSValue; sorted non-overlapping index ranges |
| NSDateFormatter/NSNumberFormatter | CI-tested | ICU-lite pattern subset; DecimalStyle/NoStyle; small built-in locale table (en_US/en_US_POSIX/en_GB/de_DE/fr_FR) |
| NSLocale/NSTimeZone/NSCalendar/NSDateComponents | CI-tested | fixed-offset UTC/GMT names; Gregorian only; strict component validation |
| NSProcessInfo | CI-tested | arguments/environment/processName/processIdentifier from loader _NXArgc/_NXArgv/_environ |
| NSFileHandle | CI-tested | host fd read/write/seek/close; writing opens/truncates |
| NSTimer + NSRunLoop addTimer:forMode: | CI-tested | D public CFRunLoopTimer host API; guest callback re-entry |
| NSURL HTTP + NSURLSession/NSURLRequest/NSURLResponse/NSHTTPURLResponse | CI-tested | plain HTTP only; synchronous resume; no TLS/chunked/redirects/cookies/cache |
| NSBundle en.lproj + inDirectory: | CI-tested | en.lproj development-region lookup only |
| NSPropertyListSerialization all types/options; NSJSONSerialization options | CI-tested | binary null/UID via H bplist00 reader; XML has no null; mutable containers/leaves, pretty/sorted keys |
| TLS/HTTPS, chunked HTTP, ICU regex, KVC/KVO, NSNotificationCenter, NSInvocation, nib loading, NSKeyedArchiver XML | missing | explicit errors or documented limits; nib loading is agent D's |

"""
    ensure_block(
        p("COMPATIBILITY.md"),
        "## Keyed archiving and Foundation breadth (agent H, Wave 3)\n",
        "## Foundation I/O and serialization (agent H)\n",
        wave3_compat_block + "## Foundation I/O and serialization (agent H)\n",
        "COMPATIBILITY.md agent H Wave 3 table",
    )
    wave3_changelog = """- foundation: agent H Wave 3 keyed archiving and Foundation breadth —
  NSKeyedArchiver/NSKeyedUnarchiver bplist00 graph (H-owned reader with
  UID/null, custom NSCoding guest callbacks, dictionary fallback),
  NSValue/NSIndexSet, ICU-lite date/number formatters with a small locale
  table, fixed-offset NSTimeZone, Gregorian NSCalendar/NSDateComponents,
  NSProcessInfo, NSFileHandle, NSTimer on CFRunLoopTimer and NSRunLoop
  addTimer:forMode:, NSURL HTTP components and synchronous plain-HTTP
  NSURLSession, NSBundle en.lproj/inDirectory:, plist all types/options
  and JSON options; main.c link-context hook via apply_registration.py;
  tests in `tests/programs/agent-h/` (12 new).
"""
    ensure_block(
        p("CHANGELOG.md"),
        "- foundation: agent H Wave 3 keyed archiving and Foundation breadth",
        "- foundation: agent H I/O and serialization breadth — NSFileManager\n",
        wave3_changelog
        + "- foundation: agent H I/O and serialization breadth — NSFileManager\n",
        "CHANGELOG.md agent H Wave 3 entry",
    )
    roadmap = read_text(p("ROADMAP.md"))
    marker = "Foundation I/O + serialization (agent H"
    wave3_marker = "Wave 3 keyed archiving + Foundation breadth (agent H"
    if wave3_marker in roadmap:
        print(f"ok {p('ROADMAP.md')}: ROADMAP.md Wave 3 note (already applied)")
    else:
        lines = roadmap.splitlines(keepends=True)
        hits = [i for i, line in enumerate(lines)
                if line.startswith("| 5 | Basic Objective-C Foundation app |")]
        if len(hits) != 1:
            raise SystemExit(
                f"ROADMAP.md: milestone 5 row anchor found {len(hits)} times "
                "(neither old nor new state matches)"
            )
        i = hits[0]
        line = lines[i].rstrip("\n")
        if not line.endswith(" |"):
            raise SystemExit("ROADMAP.md: milestone 5 row has no trailing cell")
        lines[i] = (
            line[:-2]
            + "; Wave 3 keyed archiving + Foundation breadth (agent H: "
            "NSKeyedArchiver/NSKeyedUnarchiver, NSValue/NSIndexSet, "
            "formatters/locale/timezone/calendar, NSProcessInfo/NSFileHandle/"
            "NSTimer, NSURLSession HTTP, NSBundle en.lproj, plist/JSON "
            "options; `tests/programs/agent-h/`) |\n"
        )
        write_text(p("ROADMAP.md"), "".join(lines))
        print(f"{'would patch' if CHECK else 'patched'} "
              f"{p('ROADMAP.md')}: ROADMAP.md Wave 3 note")
    roadmap = read_text(p("ROADMAP.md"))
    marker = "Foundation I/O + serialization (agent H"
    if marker in roadmap:
        print(f"ok {p('ROADMAP.md')}: ROADMAP.md milestone 5 note (already applied)")
    else:
        lines = roadmap.splitlines(keepends=True)
        hits = [i for i, line in enumerate(lines)
                if line.startswith("| 5 | Basic Objective-C Foundation app |")]
        if len(hits) != 1:
            raise SystemExit(
                f"ROADMAP.md: milestone 5 row anchor found {len(hits)} times "
                "(neither old nor new state matches)"
            )
        i = hits[0]
        line = lines[i].rstrip("\n")
        if not line.endswith(" |"):
            raise SystemExit("ROADMAP.md: milestone 5 row has no trailing cell")
        lines[i] = (
            line[:-2]
            + "; Foundation I/O + serialization (agent H: NSFileManager/NSURL/"
            "NSData file ops/plist/JSON/NSUserDefaults/NSBundle/NSDate/"
            "NSRegularExpression; `tests/programs/agent-h/`) |\n"
        )
        write_text(p("ROADMAP.md"), "".join(lines))
        print(f"{'would patch' if CHECK else 'patched'} "
              f"{p('ROADMAP.md')}: ROADMAP.md milestone 5 note")

    print("registration check passed (dry run)" if CHECK
          else "registration applied successfully")


if __name__ == "__main__":
    main()
