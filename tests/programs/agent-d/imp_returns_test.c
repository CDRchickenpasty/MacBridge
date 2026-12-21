/*
 * imp_returns_test.c — host-side proof of full-width guest IMP return
 * capture (DD-E4 a): int, pointer, double and 16-byte struct returns.
 *
 * Builds a tiny ARM64 guest code page with functions returning constants
 * (and one moving x2 bits into d0), installs it as a synthetic mapped
 * segment in the link context, and calls it through
 * mb_appkit_guest_imp_call[_typed]() from ns_objc_bridge_returns.c.
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

#include "../../../src/mb_appkit.h"
#include "../../../src/appkit/ns_objc_bridge_returns.h"
#include "../../../src/macho.h"
#include "../../../src/dyld.h"

static int failures;

#define CHECK(cond, msg) do { \
    if (!(cond)) { fprintf(stderr, "FAIL: %s\n", msg); failures++; } \
} while (0)

static uint32_t *emit_movz(uint32_t *p, int rd, uint16_t imm, int hw) {
    *p++ = 0xD2800000u | ((uint32_t)(hw & 3) << 21) |
           ((uint32_t)imm << 5) | (uint32_t)(rd & 31);
    return p;
}

static uint32_t *emit_movk(uint32_t *p, int rd, uint16_t imm, int hw) {
    *p++ = 0xF2800000u | ((uint32_t)(hw & 3) << 21) |
           ((uint32_t)imm << 5) | (uint32_t)(rd & 31);
    return p;
}

static uint32_t *emit_const64(uint32_t *p, int rd, uint64_t v) {
    p = emit_movz(p, rd, (uint16_t)(v & 0xffffu), 0);
    p = emit_movk(p, rd, (uint16_t)((v >> 16) & 0xffffu), 1);
    p = emit_movk(p, rd, (uint16_t)((v >> 32) & 0xffffu), 2);
    p = emit_movk(p, rd, (uint16_t)((v >> 48) & 0xffffu), 3);
    return p;
}

int main(void) {
    uint8_t *code = (uint8_t *)mmap(NULL, 4096, PROT_READ | PROT_WRITE,
                                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (code == MAP_FAILED) {
        fprintf(stderr, "FAIL: mmap code page\n");
        return 1;
    }
    uint32_t *p = (uint32_t *)code;
    /* fn_int(x0=self, x1=sel, ...): return 0x12345678 in full x0 */
    uint32_t *fn_int = p;
    p = emit_const64(p, 0, 0x12345678ULL);
    *p++ = 0xD65F03C0u; /* ret */
    /* fn_ptr: return 0x1122334455667788 in x0 */
    uint32_t *fn_ptr = p;
    p = emit_const64(p, 0, 0x1122334455667788ULL);
    *p++ = 0xD65F03C0u;
    /* fn_struct2: return {0x0102030405060708, 0x1112131415161718} in x0/x1 */
    uint32_t *fn_struct = p;
    p = emit_const64(p, 0, 0x0102030405060708ULL);
    p = emit_const64(p, 1, 0x1112131415161718ULL);
    *p++ = 0xD65F03C0u;
    /* fn_double: fmov d0, x2; ret (returns bits passed in x2 as double) */
    uint32_t *fn_double = p;
    *p++ = 0x9E670040u; /* fmov d0, x2 */
    *p++ = 0xD65F03C0u;
    if (mprotect(code, 4096, PROT_READ | PROT_EXEC) != 0) {
        fprintf(stderr, "FAIL: mprotect code page\n");
        munmap(code, 4096);
        return 1;
    }

    mb_seg_map_t seg;
    memset(&seg, 0, sizeof(seg));
    memcpy(seg.segname, "__TEXT", 7);
    seg.vmaddr = (uint64_t)(uintptr_t)code;
    seg.vmsize = 4096;
    seg.maxprot = 7;
    seg.initprot = 5;
    seg.mapped = 1;
    mb_image_t img;
    memset(&img, 0, sizeof(img));
    img.segs = &seg;
    img.nsegs = 1;
    img.entry_kind = MB_ENTRY_UNIXTHREAD;
    img.entry = (uint64_t)(uintptr_t)fn_int;
    mb_link_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.img = &img;

    CHECK(!mb_appkit_guest_imp_call_available(),
          "no link context before set");
    mb_appkit_set_link_ctx(&ctx);
    CHECK(mb_appkit_guest_imp_call_available(),
          "guest IMP call available with link context");

    mb_appkit_imp_result_t r;
    int ok = mb_appkit_guest_imp_call_typed((uint64_t)(uintptr_t)fn_int,
                                            0x1111, 0x2222, 0, 0, 0, 0,
                                            MB_APPKIT_RET_INT, &r);
    CHECK(ok && r.ok && r.x0 == 0x12345678ULL,
          "int return captures full x0 (0x12345678)");

    ok = mb_appkit_guest_imp_call_typed((uint64_t)(uintptr_t)fn_ptr,
                                        0x1111, 0x2222, 0, 0, 0, 0,
                                        MB_APPKIT_RET_INT, &r);
    CHECK(ok && r.ok && r.x0 == 0x1122334455667788ULL,
          "pointer return captures full 64-bit x0");

    ok = mb_appkit_guest_imp_call_typed((uint64_t)(uintptr_t)fn_struct,
                                        0x1111, 0x2222, 0, 0, 0, 0,
                                        MB_APPKIT_RET_STRUCT2, &r);
    CHECK(ok && r.ok && r.x0 == 0x0102030405060708ULL &&
          r.x1 == 0x1112131415161718ULL,
          "16-byte struct return captures x0 and x1");

    double want = 3.25;
    uint64_t bits = 0;
    memcpy(&bits, &want, sizeof(bits));
    ok = mb_appkit_guest_imp_call_typed((uint64_t)(uintptr_t)fn_double,
                                        0x1111, 0x2222, bits, 0, 0, 0,
                                        MB_APPKIT_RET_DOUBLE, &r);
    CHECK(ok && r.ok && r.v0 == want,
          "double return captures v0/d0");

    mb_appkit_set_link_ctx(NULL);
    CHECK(!mb_appkit_guest_imp_call_available(),
          "link context cleared after test");
    munmap(code, 4096);

    if (failures == 0) {
        printf("OK agent-d-imp-returns\n");
        return 0;
    }
    return 1;
}
