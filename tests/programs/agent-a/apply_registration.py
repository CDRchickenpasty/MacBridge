#!/usr/bin/env python3
"""Apply agent A's registration requests to a MacBridge source tree.

Usage: python3 tests/programs/agent-a/apply_registration.py [--check] [repo-root]

This is the executable form of the registration requests in the agent A
output.  It edits only shared files the coordinator owns; the agent A branch
itself does not modify them.  Every edit is anchored on exact existing text so
it fails loudly if the tree has moved on.

The script is idempotent: for each anchored edit, if the replacement text is
already present the edit is skipped; otherwise the original anchor must occur
exactly once.  Manifest entries are added only when missing.  --check performs
a dry run without writing and fails only when an edit is neither applied nor
applicable.
"""
import os
import sys

CHECK = False
PENDING = set()


def replace_once(path, old, new, label):
    with open(path, "r", encoding="utf-8") as f:
        text = f.read()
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
        text = text.replace(old, new, 1)
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)
    else:
        PENDING.add(os.path.abspath(path))
    print(f"{'would patch' if CHECK else 'patched'} {path}: {label}")


def replace_after_step(path, old, new, label):
    """Like replace_once, but the anchor may only exist once an earlier edit
    in the same run has been applied (for example the loop inserted together
    with the agent A block).  In --check dry-run mode a pending earlier edit
    on the same file is accepted; after the real apply the anchor is found."""
    with open(path, "r", encoding="utf-8") as f:
        text = f.read()
    if new in text:
        print(f"ok {path}: {label} (already applied)")
        return
    count = text.count(old)
    if count == 1:
        if not CHECK:
            text = text.replace(old, new, 1)
            with open(path, "w", encoding="utf-8") as f:
                f.write(text)
        else:
            PENDING.add(os.path.abspath(path))
        print(f"{'would patch' if CHECK else 'patched'} {path}: {label}")
        return
    if count == 0 and CHECK and os.path.abspath(path) in PENDING:
        print(f"would patch {path}: {label} (after earlier step)")
        return
    raise SystemExit(
        f"{path}: anchor for {label} found {count} times "
        "(neither old nor new state matches)"
    )


def ensure_loop_final(path, old_states, final, label):
    """Bring the agent A test-loop list to `final`.  A list in `final`
    counts as applied; otherwise the first unique earlier state in
    `old_states` is replaced.  In --check mode an earlier pending edit
    on the same file is accepted (the loop block is inserted by step 2
    before this step runs on a pre-wave-2 tree)."""
    with open(path, "r", encoding="utf-8") as f:
        text = f.read()
    if final in text:
        print(f"ok {path}: {label} (already applied)")
        return
    for old in old_states:
        if text.count(old) != 1:
            continue
        if not CHECK:
            text = text.replace(old, final, 1)
            with open(path, "w", encoding="utf-8") as f:
                f.write(text)
        else:
            PENDING.add(os.path.abspath(path))
        print(f"{'would patch' if CHECK else 'patched'} {path}: {label}")
        return
    if CHECK and os.path.abspath(path) in PENDING:
        print(f"would patch {path}: {label} (after earlier step)")
        return
    raise SystemExit(
        f"{path}: anchor for {label} found 0 times "
        "(neither old nor new state matches)"
    )


def ensure_once(path, present, old, new, label):
    """Idempotent edit for lines that later integrations may have extended
    (the Makefile source lists, the tests/run.sh build line): if every
    `present` marker is already in the file the edit counts as applied;
    otherwise the anchored old -> new replacement must match exactly once."""
    with open(path, "r", encoding="utf-8") as f:
        text = f.read()
    if all(marker in text for marker in present):
        print(f"ok {path}: {label} (already applied)")
        return
    count = text.count(old)
    if count != 1:
        raise SystemExit(
            f"{path}: anchor for {label} found {count} times "
            "(neither old nor new state matches)"
        )
    if not CHECK:
        text = text.replace(old, new, 1)
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)
    else:
        PENDING.add(os.path.abspath(path))
    print(f"{'would patch' if CHECK else 'patched'} {path}: {label}")


def add_doc_section(path, marker, text, label, before=None):
    """Documentation section request for a shared doc (COMPATIBILITY.md,
    ARCHITECTURE.md): appended at the end (or before `before` when given and
    present).  Appending keeps the anchors used by the B/C/D registration
    scripts (around `## Design rules` and the existing headings) intact.
    Idempotent through `marker`; the branch itself never edits the shared
    doc."""
    with open(path, "r", encoding="utf-8") as f:
        doc = f.read()
    if marker in doc:
        print(f"ok {path}: {label} (already applied)")
        return
    if not CHECK:
        if before and before in doc:
            doc = doc.replace(before, text + "\n" + before, 1)
        else:
            if doc and not doc.endswith("\n"):
                doc += "\n"
            doc += "\n" + text
        with open(path, "w", encoding="utf-8") as f:
            f.write(doc)
    else:
        PENDING.add(os.path.abspath(path))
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

    # 1. Makefile: build and link the new sources.
    ensure_once(
        p("Makefile"),
        ("src/thread.c", "src/tls.c", "src/mach_ipc.c"),
        "SRCS := src/macho.c src/dyld.c src/shims.c src/darwin_syscall.c "
        "src/arm64.c src/main.c",
        "SRCS := src/macho.c src/dyld.c src/shims.c src/darwin_syscall.c "
        "src/arm64.c src/thread.c src/tls.c src/mach_ipc.c src/main.c",
        "Makefile SRCS",
    )
    ensure_once(
        p("Makefile"),
        ("src/mb_thread.h", "src/mb_tls.h", "src/mb_mach_ipc.h"),
        "HDRS := src/macho.h src/dyld.h src/shims.h src/darwin_syscall.h "
        "src/arm64.h",
        "HDRS := src/macho.h src/dyld.h src/shims.h src/darwin_syscall.h "
        "src/arm64.h src/mb_thread.h src/mb_tls.h src/mb_mach_ipc.h",
        "Makefile HDRS",
    )

    # 2. tests/run.sh: build the new sources and add the agent A checks.
    ensure_once(
        p("tests", "run.sh"),
        ('"$HERE/src/thread.c"', '"$HERE/src/tls.c"', '"$HERE/src/mach_ipc.c"'),
        '      "$HERE/src/darwin_syscall.c" "$HERE/src/arm64.c" '
        '"$HERE/src/main.c" -lm \\\n',
        '      "$HERE/src/darwin_syscall.c" "$HERE/src/arm64.c" \\\n'
        '      "$HERE/src/thread.c" "$HERE/src/tls.c" '
        '"$HERE/src/mach_ipc.c" "$HERE/src/main.c" -lm \\\n',
        "tests/run.sh build sources",
    )
    agent_a_block = """  # ---- Agent A: threading, TLS and local Mach IPC guest binaries.
  for t in agent-a-pthread-basic agent-a-tls agent-a-mach-port \\
           agent-a-mach-errors; do
    if [[ -x "$FIX/clang/$t-O2" ]]; then
      run_expect "$t-O2 interpreter exits 0" 0 "$FIX/clang/$t-O2"
      out=$(env -u MB_NO_JIT MB_JIT=1 "$BIN" "$FIX/clang/$t-O2" 2>&1); rc=$?
      if [[ $rc == 0 && $out == *"OK $t"* ]]; then
        ok "$t-O2 JIT alone prints OK $t"
      else
        bad "$t-O2 JIT alone (rc=$rc): $out"
      fi
    else
      skip "Agent A $t-O2 not built"
    fi
  done

"""
    ensure_once(
        p("tests", "run.sh"),
        ("# ---- Agent A: threading, TLS and local Mach IPC guest binaries.",
         'run_expect "$t-O2 interpreter exits 0"',
         '"$t-O2 JIT alone prints OK $t"'),
        "  # ---- syscall translation: hello writes 14 bytes; check exact stdout only\n",
        agent_a_block
        + "  # ---- syscall translation: hello writes 14 bytes; check exact stdout only\n",
        "tests/run.sh agent A block",
    )
    # 2b. Extend the agent A loop with the rights, worker-JIT and Wave 3/4
    #     tests.  A pre-wave-2 list (as inserted by step 2 above), the
    #     wave-2 list on main 054dec2 and the Wave 3 list on main 4bae21b
    #     all transition to the Wave 4 list; the Wave 4 list counts as
    #     already applied.
    loop_old = (
        "  for t in agent-a-pthread-basic agent-a-tls agent-a-mach-port \\\n"
        "           agent-a-mach-errors; do\n"
    )
    loop_wave2 = (
        "  for t in agent-a-pthread-basic agent-a-tls agent-a-mach-port \\\n"
        "           agent-a-mach-errors agent-a-mach-rights \\\n"
        "           agent-a-jit-threads; do\n"
    )
    loop_wave3 = (
        "  for t in agent-a-pthread-basic agent-a-tls agent-a-mach-port \\\n"
        "           agent-a-mach-errors agent-a-mach-rights \\\n"
        "           agent-a-jit-threads agent-a-shim-fp \\\n"
        "           agent-a-cg-byvalue agent-a-ct-byvalue agent-a-oslog \\\n"
        "           agent-a-platform agent-a-libsystem-audit; do\n"
    )
    loop_wave4 = (
        "  for t in agent-a-pthread-basic agent-a-tls agent-a-mach-port \\\n"
        "           agent-a-mach-errors agent-a-mach-rights \\\n"
        "           agent-a-jit-threads agent-a-shim-fp \\\n"
        "           agent-a-cg-byvalue agent-a-ct-byvalue agent-a-oslog \\\n"
        "           agent-a-platform agent-a-libsystem-audit \\\n"
        "           agent-a-stack-chk; do\n"
    )
    ensure_loop_final(
        p("tests", "run.sh"),
        [loop_old, loop_wave2, loop_wave3],
        loop_wave4,
        "tests/run.sh agent A loop new tests",
    )

    # 3. tests/programs.manifest: register the compiled guest programs.
    manifest_path = p("tests", "programs.manifest")
    with open(manifest_path, "r", encoding="utf-8") as f:
        manifest_text = f.read()
    manifest_lines = manifest_text.splitlines()
    manifest_header = "# Agent A: thread/TLS/local Mach IPC guest ARM64 programs."
    manifest_entries = [
        "agent-a-pthread-basic O2",
        "agent-a-tls           O2",
        "agent-a-mach-port     O2",
        "agent-a-mach-errors   O2",
        "agent-a-mach-rights   O2",
        "agent-a-jit-threads   O2",
        "agent-a-shim-fp        O2",
        "agent-a-cg-byvalue     O2",
        "agent-a-ct-byvalue     O2",
        "agent-a-oslog          O2",
        "agent-a-platform       O2",
        "agent-a-libsystem-audit O2",
        "agent-a-stack-chk      O2",
    ]
    present_names = set()
    for line in manifest_lines:
        stripped = line.strip()
        if stripped and not stripped.startswith("#"):
            present_names.add(stripped.split()[0])
    missing_entries = [
        entry for entry in manifest_entries
        if entry.split()[0] not in present_names
    ]
    if not missing_entries:
        print(f"ok {manifest_path}: agent A entries (already applied)")
    elif CHECK:
        print(f"would patch {manifest_path}: agent A entries {missing_entries}")
    else:
        with open(manifest_path, "a", encoding="utf-8") as f:
            if manifest_header not in manifest_text:
                f.write("\n" + manifest_header + "\n")
            for entry in missing_entries:
                f.write(entry + "\n")
        print(f"patched {manifest_path}: agent A entries")

    # 4. scripts/build-clang-programs.sh: find agent-a/*.c sources.
    #    Other agents' fallbacks (E/F/I) may already follow the agent-a
    #    block on integrated trees, so the applied state is checked by
    #    its marker lines instead of the adjacent record_fail anchor.
    ensure_once(
        p("scripts", "build-clang-programs.sh"),
        ('[ -f "$HERE/tests/programs/agent-a/$base.c" ]',
         'src="$HERE/tests/programs/agent-a/$base.c"'),
        '  src="$HERE/tests/programs/$base.c"\n'
        '  if [ ! -f "$src" ]; then\n'
        '    record_fail "$base (no source $src)"\n',
        '  src="$HERE/tests/programs/$base.c"\n'
        '  if [ ! -f "$src" ] && '
        '[ -f "$HERE/tests/programs/agent-a/$base.c" ]; then\n'
        '    src="$HERE/tests/programs/agent-a/$base.c"\n'
        '  fi\n'
        '  if [ ! -f "$src" ]; then\n'
        '    record_fail "$base (no source $src)"\n',
        "build-clang-programs.sh agent-a source lookup",
    )
    replace_once(
        p("scripts", "build-clang-programs.sh"),
        "LD64_FLAGS=(-arch arm64 -platform_version macos 11.0 11.0 -e _main)\n",
        "LD64_FLAGS=(-arch arm64 -platform_version macos 11.0 11.0 -e _main "
        "-undefined dynamic_lookup)\n",
        "build-clang-programs.sh dynamic_lookup",
    )
    # A separate case before the agent E case keeps F's later anchor
    # (`case "$src" in\n    */tests/programs/agent-e/*)`) intact on a
    # fresh 054dec2 tree, where this script runs before F's.
    replace_once(
        p("scripts", "build-clang-programs.sh"),
        '  extra=()\n  extra_objs=("$TMP/support.o")\n',
        '  extra=()\n'
        '  extra_objs=("$TMP/support.o")\n'
        '  case "$src" in\n'
        '    */tests/programs/agent-a/agent-a-stack-chk.c)\n'
        '      extra+=(-fstack-protector-all)\n'
        '      ;;\n'
        '  esac\n',
        "build-clang-programs.sh agent-a stack protector flags",
    )

    # 5. src/darwin_syscall.c: table entries (x86-64 ptrace path).
    sysmap = (
        '    { 340, 6,   MB_SYSARG_STAT, "lstat64" },\n'
        '    /* Agent A threading/TLS syscalls.  The ARM64 engine implements\n'
        '     * them in do_svc(); the legacy x86-64 ptrace translator cannot\n'
        '     * translate them, so -1 makes it return ENOSYS (loud failure).\n'
        '     * gettid/thread_selfid map to Linux gettid (the x86 path does\n'
        '     * not write the Darwin uidp/gidp out-pointers). */\n'
        '    { 286, 186, MB_SYSARG_NONE, "gettid" },\n'
        '    { 301, -1,  MB_SYSARG_NONE, "psynch_mutexwait" },\n'
        '    { 302, -1,  MB_SYSARG_NONE, "psynch_mutexdrop" },\n'
        '    { 303, -1,  MB_SYSARG_NONE, "psynch_cvbroad" },\n'
        '    { 304, -1,  MB_SYSARG_NONE, "psynch_cvsignal" },\n'
        '    { 305, -1,  MB_SYSARG_NONE, "psynch_cvwait" },\n'
        '    { 306, -1,  MB_SYSARG_NONE, "psynch_rw_rdlock" },\n'
        '    { 307, -1,  MB_SYSARG_NONE, "psynch_rw_wrlock" },\n'
        '    { 308, -1,  MB_SYSARG_NONE, "psynch_rw_unlock" },\n'
        '    { 309, -1,  MB_SYSARG_NONE, "psynch_rw_unlock2" },\n'
        '    { 334, -1,  MB_SYSARG_NONE, "__semwait_signal" },\n'
        '    { 360, -1,  MB_SYSARG_NONE, "bsdthread_create" },\n'
        '    { 361, -1,  MB_SYSARG_NONE, "bsdthread_terminate" },\n'
        '    { 372, 186, MB_SYSARG_NONE, "thread_selfid" },\n'
        '    { 610, -1,  MB_SYSARG_NONE, "__thread_self" },\n'
        '    { 611, -1,  MB_SYSARG_NONE, "__thread_set_self" },\n'
        '};\n'
    )
    replace_once(
        p("src", "darwin_syscall.c"),
        '    { 340, 6,   MB_SYSARG_STAT, "lstat64" },\n};\n',
        sysmap,
        "darwin_syscall.c g_sysmap entries",
    )

    # 6. src/arm64.c: includes and do_svc dispatch.
    replace_once(
        p("src", "arm64.c"),
        '#include "darwin_syscall.h"\n',
        '#include "darwin_syscall.h"\n'
        '#include "mb_thread.h"\n'
        '#include "mb_tls.h"\n',
        "arm64.c includes",
    )
    do_svc_cases = """    case 199: r = lseek((int)a0, (off_t)a1, (int)a2); break;
    /* Agent A: Darwin threading/TLS syscalls (x16 = 0x2000000 | nr). */
    case 286: { /* gettid(uidp, gidp) */
        if (a0 && !mem_ok(c->ctx, a0, 4)) { errno = EFAULT; break; }
        if (a1 && !mem_ok(c->ctx, a1, 4)) { errno = EFAULT; break; }
        r = mb_thread_gettid((uint32_t *)(uintptr_t)a0, (uint32_t *)(uintptr_t)a1);
        break;
    }
    case 301: r = mb_thread_psynch_mutexwait(a0, a1, a2, a3, a4); break;
    case 302: r = mb_thread_psynch_mutexdrop(a0, a1, a2, a3, a4); break;
    case 303: r = mb_thread_psynch_cvbroad(a0, a1, a2, a3, a4, a5, c->x[6]); break;
    case 304: r = mb_thread_psynch_cvsignal(a0, a1, a2, a3, a4, a5, c->x[6], c->x[7]); break;
    case 305: r = mb_thread_psynch_cvwait(a0, a1, a2, a3, a4, a5,
                                          (int64_t)c->x[6], (uint32_t)c->x[7]); break;
    case 306: r = mb_thread_psynch_rwlock(0, a0, a1, a2, a3, a4); break;
    case 307: r = mb_thread_psynch_rwlock(1, a0, a1, a2, a3, a4); break;
    case 308: case 309: r = mb_thread_psynch_rwlock(2, a0, a1, a2, a3, a4); break;
    case 334: r = mb_thread_semwait_signal((int)a0, (int)a1, (int)a2, (int)a3,
                                           (int64_t)a4, (int32_t)a5); break;
    case 360: r = mb_thread_bsdthread_create(a0, a1, a2, a3, a4); break;
    case 361: /* bsdthread_terminate: finish this guest thread */
        mb_thread_bsdthread_terminate(a0, a1, a2, a3);
        c->exited = 1;
        c->exit_code = 0;
        return;
    case 372: r = (long)mb_thread_selfid(); break;
    case 610: r = (long)mb_tls_get_self(); break;      /* MacBridge-private */
    case 611: mb_tls_set_self(a0); r = 0; break;       /* MacBridge-private */
    default: errno = ENOSYS; r = -1; break;
"""
    replace_once(
        p("src", "arm64.c"),
        "    case 199: r = lseek((int)a0, (off_t)a1, (int)a2); break;\n"
        "    default: errno = ENOSYS; r = -1; break;\n",
        do_svc_cases,
        "arm64.c do_svc cases",
    )

    # 7. src/shims.c: includes and the guest ABI bridge table entries.
    replace_once(
        p("src", "shims.c"),
        '#include "darwin_syscall.h"\n',
        '#include "darwin_syscall.h"\n'
        '#include "mb_thread.h"\n'
        '#include "mb_tls.h"\n'
        '#include "mb_mach_ipc.h"\n',
        "shims.c includes",
    )
    shim_entries = """    /* stack protector */
    F("___stack_chk_fail", shim_stack_chk_fail),

    /* Agent A: Darwin threading, TLV and local Mach IPC ABI bridges. */
    F("_pthread_create", mb_darwin_pthread_create),
    F("_pthread_join", mb_darwin_pthread_join),
    F("_pthread_exit", mb_darwin_pthread_exit),
    F("_pthread_detach", mb_darwin_pthread_detach),
    F("_pthread_self", mb_darwin_pthread_self),
    F("_pthread_equal", mb_darwin_pthread_equal),
    F("_pthread_mutex_init", mb_darwin_pthread_mutex_init),
    F("_pthread_mutex_destroy", mb_darwin_pthread_mutex_destroy),
    F("_pthread_mutex_lock", mb_darwin_pthread_mutex_lock),
    F("_pthread_mutex_trylock", mb_darwin_pthread_mutex_trylock),
    F("_pthread_mutex_unlock", mb_darwin_pthread_mutex_unlock),
    F("_pthread_cond_init", mb_darwin_pthread_cond_init),
    F("_pthread_cond_destroy", mb_darwin_pthread_cond_destroy),
    F("_pthread_cond_wait", mb_darwin_pthread_cond_wait),
    F("_pthread_cond_timedwait", mb_darwin_pthread_cond_timedwait),
    F("_pthread_cond_signal", mb_darwin_pthread_cond_signal),
    F("_pthread_cond_broadcast", mb_darwin_pthread_cond_broadcast),
    F("_pthread_rwlock_init", mb_darwin_pthread_rwlock_init),
    F("_pthread_rwlock_destroy", mb_darwin_pthread_rwlock_destroy),
    F("_pthread_rwlock_rdlock", mb_darwin_pthread_rwlock_rdlock),
    F("_pthread_rwlock_tryrdlock", mb_darwin_pthread_rwlock_tryrdlock),
    F("_pthread_rwlock_wrlock", mb_darwin_pthread_rwlock_wrlock),
    F("_pthread_rwlock_trywrlock", mb_darwin_pthread_rwlock_trywrlock),
    F("_pthread_rwlock_unlock", mb_darwin_pthread_rwlock_unlock),
    F("_pthread_once", mb_darwin_pthread_once),
    F("_pthread_key_create", mb_darwin_pthread_key_create),
    F("_pthread_key_delete", mb_darwin_pthread_key_delete),
    F("_pthread_getspecific", mb_darwin_pthread_getspecific),
    F("_pthread_setspecific", mb_darwin_pthread_setspecific),
    F("__tlv_bootstrap", mb_darwin_tlv_bootstrap),
    F("_mach_msg", mb_darwin_mach_msg),
    F("_mach_port_allocate", mb_darwin_mach_port_allocate),
    F("_mach_port_deallocate", mb_darwin_mach_port_deallocate),
    F("dyld_stub_binder", mb_darwin_dyld_stub_binder),
};
"""
    ensure_once(
        p("src", "shims.c"),
        ('F("_pthread_create", mb_darwin_pthread_create)',
         'F("_mach_msg", mb_darwin_mach_msg)',
         'F("dyld_stub_binder", mb_darwin_dyld_stub_binder)'),
        '    /* stack protector */\n'
        '    F("___stack_chk_fail", shim_stack_chk_fail),\n};\n',
        shim_entries,
        "shims.c guest ABI bridge entries",
    )
    # 8. _mach_port_mod_refs guest bridge (DA-E3 option a).  Anchored on the
    #    existing entries so a tree that already has the A block is updated
    #    in place instead of re-anchoring the whole table.
    replace_after_step(
        p("src", "shims.c"),
        '    F("_mach_port_deallocate", mb_darwin_mach_port_deallocate),\n'
        '    F("dyld_stub_binder", mb_darwin_dyld_stub_binder),\n',
        '    F("_mach_port_deallocate", mb_darwin_mach_port_deallocate),\n'
        '    F("_mach_port_mod_refs", mb_darwin_mach_port_mod_refs),\n'
        '    F("dyld_stub_binder", mb_darwin_dyld_stub_binder),\n',
        "shims.c _mach_port_mod_refs bridge",
    )
    # 8b. Integration-copy fixes for F's pointer-form NULL rect and for
    #     the Wave 2 XPC dispatch order after the Wave 3 merges.
    replace_once(
        p("src", "shims.c"),
        "static int abi_cg_draw_image(mb_shim_abi_v_t *abi) {\n"
        "    CGContextRef ctx = (CGContextRef)(uintptr_t)abi->x[0];\n"
        "    if (abi_guest_doubles(abi->x[1], 4)) {\n",
        "static int abi_cg_draw_image(mb_shim_abi_v_t *abi) {\n"
        "    CGContextRef ctx = (CGContextRef)(uintptr_t)abi->x[0];\n"
        "    if (abi->x[1] == 0) {\n"
        "        /* Pointer form with NULL rect (F draws at the image size). */\n"
        "        CGContextDrawImage(ctx, NULL, (CGImageRef)(uintptr_t)abi->x[2]);\n"
        "        return 1;\n"
        "    }\n"
        "    if (abi_guest_doubles(abi->x[1], 4)) {\n",
        "shims.c pointer-form NULL CG rect",
    )
    replace_once(
        p("src", "shims.c"),
        "int mb_shim_call(void *fn, const uint64_t args[6], uint64_t *ret) {\n"
        "    if (mb_xpc_shim_call(fn, args, ret)) return 1;\n"
        "    if (mb_cf_shim_call(fn, args, ret)) return 1;\n"
        "    if (mb_appkit_shim_call(fn, args, ret)) return 1;\n"
        "    if (mb_cg_shim_call(fn, args, ret)) return 1;\n",
        "int mb_shim_call(void *fn, const uint64_t args[6], uint64_t *ret) {\n"
        "    if (mb_cf_shim_call(fn, args, ret)) return 1;\n"
        "    if (mb_appkit_shim_call(fn, args, ret)) return 1;\n"
        "    if (mb_xpc_shim_call(fn, args, ret)) return 1;\n"
        "    if (mb_cg_shim_call(fn, args, ret)) return 1;\n",
        "shims.c dispatch order",
    )

    # 9. ARCHITECTURE.md / COMPATIBILITY.md: document the threading, JIT
    #    locking and local Mach IPC model and its explicit gaps.  Both docs
    #    are shared files, so the sections are requests here, not branch
    #    edits.
    arch_section = """## Threading, TLS and local Mach IPC (agent A)

`src/thread.c` wraps host pthreads for the Darwin `pthread_*` surface
(Darwin arm64 opaque object sizes, static/zero initialisers lazily
initialised, one process-local registry lock). Spawned guest threads run
their ARM64 start routine through `mb_a64_run()` with a private image copy
whose synthetic segments (`__MB_STACK`, `__MB_STUB`) keep the worker
stack, TLV area and trampoline valid for `mem_ok()` and capture the full
64-bit return value (DA1 option c). `src/tls.c` holds the per-thread
Darwin TLV/TLS state.

`src/mach_ipc.c` is the DA2(b) local-port bridge: a 64-entry
process-local port table under one lock, an AF_UNIX SOCK_DGRAM socketpair
per port, inline payload, reply ports and per-name SEND/RECEIVE/SEND_ONCE
right refcounts. `mach_port_mod_refs` adds/releases rights; msgh_bits
type names are validated on send, MOVE_*/COPY_*/MAKE_* dispositions
adjust counts, and the reply-port disposition is reported in the
received header's bits (DA-E3 option a: rights/refcounts only).

The x86-64 JIT in `src/arm64.c` is shared by all guest threads: one
global JIT lock (DA-E1 option a) serialises block-cache lookup/insert,
lazy code-cache setup, code-buffer reservation, emission, `mprotect` and
the published cache stats; generated blocks execute outside the lock and
the block/fallback counters are atomic. Each cached block owns whole
fresh pages sealed `PROT_READ|PROT_EXEC` before publication and never
reopened (DA-E2, W^X).

Known gaps (explicit, not silent): the `macho.c` stack-bounds window
write in `mb_build_stack()` races when workers start (bypassed by the
synthetic stack segments); `shims.c` exit globals are unlocked; there is
no negative JIT block cache (PR #7 unmerged); concurrent receivers on
one port name race between the peek and the consume; OOL/complex
messages, cross-process ports and notification ports are deferred
(DA-E3 option a). Thread-safety is claimed only for the locked JIT paths
and the locked port table, not globally. The temporary branch-only
`.github/workflows/agent-a.yml` validation workflow has been removed
before merge; shared CI is the merge gate.
"""
    compat_section = """## Threading, TLS and local Mach IPC (agent A)

| Feature | Status | Notes |
|---|---|---|
| Guest threads (`pthread_create`/join/exit/detach; host pthreads) | CI-tested | `src/thread.c`; synthetic `__MB_STACK`/`__MB_STUB` segments; workers run the same engine mode as the main thread |
| Mutexes / condition variables / rwlocks / once / TLV | CI-tested | Darwin arm64 opaque sizes, static/zero initialisers, lazy init; one process-local registry lock |
| JIT with multiple guest threads | CI-tested | one global lock around block-cache lookup/insert, emission, mprotect and stats; blocks execute outside the lock; W^X whole fresh pages |
| Local Mach ports (`mach_msg`, allocate/deallocate, reply ports) | CI-tested | 64-entry process-local port table over AF_UNIX SOCK_DGRAM socketpairs under one lock |
| Mach port rights/refcounts (`mach_port_mod_refs`, MOVE_*/COPY_*/MAKE_* dispositions) | CI-tested | SEND/RECEIVE/SEND_ONCE counts, reply-port disposition reporting, refcount dealloc |
| Cross-process (task) ports, port sets, notification ports | missing | deferred (DA-E3 option a) |
| Out-of-line / complex messages | missing | OOL structs published ABI only; not interpreted |
| Negative JIT block cache | missing | PR #7 unmerged; misses re-probe and fall back to the interpreter |
| Concurrent receivers on one port name | limited | race between the peek and the consuming recvmsg (pre-existing local bridge) |
| `macho.c` stack-bounds window (`g_stack_lo/hi`) | limited | `mb_build_stack()` writes the process-wide window unlocked when workers start; worker stacks resolve through the synthetic segments |
| `shims.c` exit globals (`mb_guest_exit_requested`/`mb_guest_exit_code`) | limited | unlocked; only the main guest exits in current tests |
| Branch-only validation workflow | removed | `.github/workflows/agent-a.yml` removed before merge; shared CI gates the branch |

Thread-safety is claimed only for the locked JIT paths (`src/arm64.c`)
and the locked local port table (`src/mach_ipc.c`), not globally.
"""
    add_doc_section(
        p("ARCHITECTURE.md"),
        "## Threading, TLS and local Mach IPC (agent A)",
        arch_section,
        "ARCHITECTURE.md agent A section",
    )
    add_doc_section(
        p("COMPATIBILITY.md"),
        "## Threading, TLS and local Mach IPC (agent A)",
        compat_section,
        "COMPATIBILITY.md agent A section",
    )

    # 10. Wave 3 docs: full-register shim ABI, by-value CG/CT adapters,
    #     os_log, platform probes, libm and the libSystem additions.
    #     Appended (marker-checked) so every Wave 1/2 anchor stays intact.
    arch_wave3_section = """## Full-register shim ABI, by-value CG/CT and os_log (agent A Wave 3)

`src/mb_shim_abi.h` publishes the full-register shim ABI (DA3.1 option a):
`mb_shim_abi_kind_t { MB_SHIM_ABI_INT, MB_SHIM_ABI_FP }` and
`mb_shim_abi_v_t { x[8], d[8], v[4][2] }` (x0..x7 and d0..d7 in; x0/x1 and
v0..v3 out).  `mb_shim_call()` keeps its x0..x5/RAX signature; the ARM64
engine publishes the argument registers with `mb_shim_abi_prepare()`
before the unchanged `mb_shim_call()` call inside the agent G unwind
window and merges x1/v0..v3 with `mb_shim_abi_finish()` after x0 is
stored (only for MB_SHIM_ABI_FP results; INT shims keep the legacy
path).  `mb_shim_call_fp()` dispatches one register file,
`mb_shim_lookup_by_abi()`/`mb_shim_abi_for_fn()` report the convention.
`mb_shim_abi_guest_readable()` exposes the current thread's readable
guest memory (image segments, worker synthetic segments, guest stack).

By-value CoreGraphics/CoreText symbols (Apple names) are FP adapters that
translate a CGRect/CGPoint/CGColorComponents/CGFloat/CFString call into
agent F's pointer-form core (`_CGContextFillRect`, `_CGContextStrokeRect`,
`_CGContextClearRect`, `_CGContextDrawImage`, `_CGContextSetRGB*Color`,
`_CGContextSetAlpha`, `_CGContextSetLineWidth`, `_CGContextMoveToPoint`,
`_CGContextAddLineToPoint`, `_CGContextAddCurveToPoint`,
`_CTFontCreateWithName`, `_CTLineDraw`, `_CTLineGetTypographicBounds`).
The same Apple names still accept F's legacy pointer-form register shape
(readable guest struct pointer in x1/x2 and the live CGContext registry
for `_CTLineDraw`), so F's existing guest tests pass unchanged (DA3.2
option a).  `_os_log`/`_os_log_with_type` format Apple variadic stack
slots at the caller SP (minimal `%d %u %x %s %p %f %@`/`%{public}@`
formatter) and write `mb-oslog: subsystem: category: type: message` to
stderr; `MB_OSLOG=0` silences and `_os_log_impl`/`_os_log_error_impl`
print the format only (DA3.3 option a).  `___isPlatformVersionAtLeast`
and `___isOSVersionAtLeast` compare against 14.0.0 (or
`MB_MACOS_VERSION`/`MB_PLATFORM_VERSION`), and `clock_gettime_nsec_np`,
`getpagesize`, `uname`, `strlcpy/strlcat/strnlen/strspn/strcspn/strpbrk/
memmem/bcmp`, `dlopen/dlsym/dlclose` plus 31 libm double functions are
added (DA3.4 option a).  Known gaps: the pointer-form probe can misread
an Apple by-value call whose unspecified x1/x2 points at a plausible
guest struct; `_CTFontCreateWithName` ignores the transform matrix;
`_CTLineDraw` uses origin (0,0); `_os_log_impl` does not decode the
binary argument buffer; `_getpagesize` is the host page size; `sysctl`,
`fcntl`, signals, `posix_spawn`, `_os_unfair_lock_*` and float libm stay
unshimmed.  See `tests/programs/agent-a/SHIM_ABI_DESIGN.md`.
"""
    compat_wave3_section = """## Full-register shim ABI and libSystem additions (agent A Wave 3)

| Feature | Status | Notes |
|---|---|---|
| `mb_shim_abi_v_t` full-register ABI (x0..x7 + d0..d7 in; x0/x1 + v0..v3 out) | CI-tested | `src/mb_shim_abi.h`; `mb_shim_call()` keeps its x0..x5 signature for legacy callers; `mb_shim_call_fp()`/`mb_shim_lookup_by_abi()` expose the convention |
| By-value CG/CT symbols (Apple names) | CI-tested (guest) | adapters translate CGRect/CGPoint/CGColorComponents/CGFloat/CFString into agent F's pointer-form core; the legacy pointer-form register shape is still accepted for F's tests (heuristic probe, documented) |
| libm double functions (31: sin/cos/tan/asin/acos/atan/atan2/sinh/cosh/tanh/sqrt/pow/exp/exp2/expm1/log/log2/log10/log1p/cbrt/hypot/fabs/floor/ceil/round/fmod/fmin/fmax/copysign/ldexp/modf) | CI-tested (guest) | `MB_SHIM_ABI_FP` (d0/d0-d1 in, v0 out); `modf` writes its integer out pointer through x0 |
| os_log family (`_os_log`, `_os_log_create`, `_os_log_with_type`, `_os_log_impl`, `_os_log_error_impl`, `_os_log_default`) | CI-tested (guest + stderr assertion) | `mb-oslog: subsystem: category: type: message` on stderr; stack-slot varargs at the caller SP; `%@`/`%{public}@` as a C string; `_os_log_impl` prints the format only; `MB_OSLOG=0` silences; no syslog |
| Platform version probes (`___isPlatformVersionAtLeast`, `___isOSVersionAtLeast`) | CI-tested (guest) | default current version 14.0.0; `MB_MACOS_VERSION`/`MB_PLATFORM_VERSION` override (untested) |
| `clock_gettime_nsec_np`, `getpagesize`, `uname`, `dlopen`/`dlsym`/`dlclose` | CI-tested (guest) | `clock_gettime_nsec_np` maps the Darwin clock ids; `uname` fills the Darwin 5x256 `utsname`; `dlopen`/`dlsym`/`dlclose` wrap agent B's `mb_dyld_*`; `getpagesize` returns the host page size (4 KiB, not Apple's 16 KiB) |
| `strlcpy`, `strlcat`, `strnlen`, `strspn`, `strcspn`, `strpbrk`, `memmem`, `bcmp` | CI-tested (guest) | BSD/glibc-missing string helpers as INT shims |
| `sysctl`/`sysctlbyname`, `fcntl`/`ioctl`/`poll`, signals, `posix_spawn`, `_os_unfair_lock_*`, float libm, `dlerror` | missing | explicit gaps (`SHIM_GAP_AUDIT.md`) |
| By-value probe limitation | limited | an Apple by-value caller whose unspecified x1/x2 happens to be a readable guest pointer to a plausible struct is treated as the pointer form; the `_CTLineDraw` context registry is deterministic |

`src/shims.c` stays the source of truth for guest bind resolution:
agent B's replacement libSystem dylib re-exports the same shim names and
does not define duplicate symbols; XPC symbols remain agent I's and
libdispatch symbols agent E's.
"""
    changelog_wave3 = """- full-register shim ABI (agent A Wave 3): `src/mb_shim_abi.h`
  publishes `mb_shim_abi_v_t`/`mb_shim_abi_kind_t` (x0..x7 and d0..d7 in;
  x0/x1 and v0..v3 out); `mb_shim_call()` keeps its x0..x5 signature and
  routes through `mb_shim_call_fp()` inside the agent G unwind window,
  with `mb_shim_abi_prepare()`/`mb_shim_abi_finish()` in `src/arm64.c`.
  Apple by-value CG/CT symbols translate into agent F's pointer-form
  core (dual-form probe keeps F's tests passing).  Added os_log family
  (`mb-oslog: ...` on stderr, stack-slot formatter, `MB_OSLOG=0`
  silences), `___isPlatformVersionAtLeast`/`___isOSVersionAtLeast`
  (14.0.0 default), `clock_gettime_nsec_np`, `getpagesize`, `uname`,
  `strlcpy/strlcat/strnlen/strspn/strcspn/strpbrk/memmem/bcmp`,
  `dlopen/dlsym/dlclose` and 31 libm double functions.  Guest tests:
  `agent-a-shim-fp`, `agent-a-cg-byvalue`, `agent-a-ct-byvalue`,
  `agent-a-oslog`, `agent-a-platform`, `agent-a-libsystem-audit`.
"""
    add_doc_section(
        p("ARCHITECTURE.md"),
        "## Full-register shim ABI, by-value CG/CT and os_log (agent A Wave 3)",
        arch_wave3_section,
        "ARCHITECTURE.md agent A Wave 3 section",
    )
    add_doc_section(
        p("COMPATIBILITY.md"),
        "## Full-register shim ABI and libSystem additions (agent A Wave 3)",
        compat_wave3_section,
        "COMPATIBILITY.md agent A Wave 3 section",
    )
    add_doc_section(
        p("CHANGELOG.md"),
        "- full-register shim ABI (agent A Wave 3)",
        changelog_wave3,
        "CHANGELOG.md agent A Wave 3 entry",
        before="## 0.3.5 (in development)\n",
    )

    print("registration check passed (dry run)" if CHECK
          else "registration applied successfully")


if __name__ == "__main__":
    main()
