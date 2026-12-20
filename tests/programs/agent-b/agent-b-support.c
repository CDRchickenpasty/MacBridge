/* Local test-only dyld_stub_binder definition: ld64.lld needs the symbol
 * when an image imports an external dylib. Eager binding (DB1 c) fills every
 * lazy pointer, so the binder is never called; looping is a safe stub. */
void dyld_stub_binder(void) { for (;;) {} }
