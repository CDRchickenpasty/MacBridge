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
    # 2b. Extend the agent A loop with the rights and worker-JIT tests
    #     (anchored separately so a tree that already has the block is
    #     updated in place instead of duplicating it).
    replace_after_step(
        p("tests", "run.sh"),
        "  for t in agent-a-pthread-basic agent-a-tls agent-a-mach-port \\\n"
        "           agent-a-mach-errors; do\n",
        "  for t in agent-a-pthread-basic agent-a-tls agent-a-mach-port \\\n"
        "           agent-a-mach-errors agent-a-mach-rights \\\n"
        "           agent-a-jit-threads; do\n",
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
    replace_once(
        p("scripts", "build-clang-programs.sh"),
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

    print("registration check passed (dry run)" if CHECK
          else "registration applied successfully")


if __name__ == "__main__":
    main()
