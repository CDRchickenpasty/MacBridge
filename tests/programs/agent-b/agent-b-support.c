/* Local test-only dyld_stub_binder definition. ld64.lld looks for the
 * literal symbol dyld_stub_binder (no Mach-O leading underscore) when lazy
 * binding is enabled. Eager binding (DB1 c) fills every lazy pointer, so
 * the binder is never called; brk #0 traps if it ever is. */
__asm__(
".text\n"
".globl dyld_stub_binder\n"
".p2align 2\n"
"dyld_stub_binder:\n"
"  brk #0\n"
);
