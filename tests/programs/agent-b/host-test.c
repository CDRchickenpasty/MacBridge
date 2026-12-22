/*
 * host-test.c — host-side checks for agent B's dlopen/dlsym/dlclose and
 * ObjC section readout contracts. No ARM64 guest code executes here; the
 * stub main is parsed, mapped and linked to exercise the NULL (main) handle.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>

#include "macho.h"
#include "dyld.h"
#include "mb_dyld.h"

static int g_checks, g_failures;

/* Agent B's dyld calls C's mb_objc_register_image() for every linked image
 * in dependency-first order (main last). Until C's runtime is linked here,
 * this recording implementation checks B's ordering, idempotency and error
 * propagation without executing any guest ObjC code. */
static void *g_objc_registered[64];
static int g_nobjc_registered;
static const char *g_objc_fail_substr;

int mb_objc_register_image(void *handle_or_img);

int mb_objc_register_image(void *handle_or_img) {
    const char *path = mb_image_path((mb_image_t *)handle_or_img);
    if (g_objc_fail_substr && path && strstr(path, g_objc_fail_substr))
        return MB_ERR_FORMAT;
    if (g_nobjc_registered <
        (int)(sizeof(g_objc_registered) / sizeof(g_objc_registered[0])))
        g_objc_registered[g_nobjc_registered++] = handle_or_img;
    return MB_OK;
}

static void reset_objc_regs(void) {
    memset(g_objc_registered, 0, sizeof(g_objc_registered));
    g_nobjc_registered = 0;
    g_objc_fail_substr = NULL;
}

static void *test_lookup_shim(const char *name) {
    if (!name) return NULL;
    if (strcmp(name, "_write") == 0) return (void *)(uintptr_t)0x11110000ULL;
    if (strcmp(name, "_exit") == 0) return (void *)(uintptr_t)0x22220000ULL;
    if (strcmp(name, "_objc_msgSend") == 0)
        return (void *)(uintptr_t)0x33330000ULL;
    if (strcmp(name, "_sel_registerName") == 0)
        return (void *)(uintptr_t)0x44440000ULL;
    if (strcmp(name, "_OBJC_CLASS_$_NSObject") == 0)
        return (void *)(uintptr_t)0x55550000ULL;
    if (strcmp(name, "_NSLog") == 0) return (void *)(uintptr_t)0x66660000ULL;
    if (strcmp(name, "_CFStringCreateWithBytes") == 0)
        return (void *)(uintptr_t)0x77770000ULL;
    return NULL;
}

static void check(int cond, const char *what) {
    g_checks++;
    if (cond) {
        printf("PASS: %s\n", what);
    } else {
        g_failures++;
        printf("FAIL: %s\n", what);
    }
}

static int check_objc(void *handle, const char *label) {
    void *cl = NULL, *sr = NULL, *pl = NULL, *cs = NULL;
    size_t cln = 0, srn = 0, pln = 0, csn = 0;
    int rc = mb_dyld_objc_sections(handle, &cl, &cln, &sr, &srn, &pl, &pln,
                                    &cs, &csn);
    char what[256];
    snprintf(what, sizeof(what), "%s: objc_sections returns MB_OK", label);
    check(rc == 0, what);
    snprintf(what, sizeof(what), "%s: classlist count 2", label);
    check(cln == 2 && cl != NULL, what);
    snprintf(what, sizeof(what), "%s: classlist pointers 0x1111/0x2222", label);
    check(cl && ((const uint64_t *)cl)[0] == 0x1111 &&
          ((const uint64_t *)cl)[1] == 0x2222, what);
    snprintf(what, sizeof(what), "%s: selrefs count 3", label);
    check(srn == 3 && sr != NULL, what);
    snprintf(what, sizeof(what), "%s: selrefs pointers 0x3333..0x5555", label);
    check(sr && ((const uint64_t *)sr)[0] == 0x3333 &&
          ((const uint64_t *)sr)[1] == 0x4444 &&
          ((const uint64_t *)sr)[2] == 0x5555, what);
    snprintf(what, sizeof(what), "%s: protolist count 1/0x6666", label);
    check(pln == 1 && pl && ((const uint64_t *)pl)[0] == 0x6666, what);
    snprintf(what, sizeof(what), "%s: objc_cstring byte count 12", label);
    check(csn == 12 && cs != NULL, what);
    snprintf(what, sizeof(what), "%s: objc_cstring bytes hello/world", label);
    check(cs && memcmp(cs, "hello\0world\0", 12) == 0, what);

    void *data = NULL;
    size_t size = 0;
    snprintf(what, sizeof(what), "%s: generic get_section classlist", label);
    check(mb_dyld_get_section(handle, "__DATA", "__objc_classlist", &data, &size) == 1 &&
          data == cl && size == 16, what);
    snprintf(what, sizeof(what), "%s: generic get_section methname", label);
    check(mb_dyld_get_section(handle, "__TEXT", "__objc_methname", &data, &size) == 1 &&
          data == cs && size == 12, what);
    data = (void *)0x1;
    size = 99;
    snprintf(what, sizeof(what), "%s: get_section missing returns 0/empty", label);
    check(mb_dyld_get_section(handle, "__DATA", "__objc_missing", &data, &size) == 0 &&
          data == NULL && size == 0, what);
    snprintf(what, sizeof(what), "%s: get_section selrefs data pointer", label);
    check(mb_dyld_get_section(handle, "__DATA", "__objc_selrefs", &data, &size) == 1 &&
          size == 24 && data && *(const uint64_t *)data == 0x3333, what);
    data = NULL;
    size = 0;
    snprintf(what, sizeof(what), "%s: get_section catlist pointers 0x7777/0x8888",
             label);
    check(mb_dyld_get_section(handle, "__DATA", "__objc_catlist", &data, &size) == 1 &&
          size == 16 && data && ((const uint64_t *)data)[0] == 0x7777 &&
          ((const uint64_t *)data)[1] == 0x8888, what);
    snprintf(what, sizeof(what), "%s: invalid handle is an error", label);
    check(mb_dyld_get_section((void *)0x1234, "__DATA", "__objc_selrefs",
                              &data, &size) < 0, what);
    snprintf(what, sizeof(what), "%s: objc_sections invalid handle error", label);
    check(mb_dyld_objc_sections((void *)0x1234, NULL, NULL, NULL, NULL, NULL,
                                NULL, NULL, NULL) < 0, what);
    return g_failures;
}

struct expected_slot {
    char name[64];
    uint64_t addr;
    uint64_t value;
    int width;
};

static int read_expected(const char *manifest, struct expected_slot *slots,
                         int max) {
    FILE *f = fopen(manifest, "r");
    if (!f) return -1;
    int n = 0;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        char name[64];
        unsigned long long addr = 0, value = 0;
        int width = 8;
        if (line[0] == '#' || line[0] == '\n') continue;
        if (sscanf(line, "%63s %llx %llx %d", name, &addr, &value, &width) < 3)
            continue;
        if (n < max) {
            snprintf(slots[n].name, sizeof(slots[n].name), "%s", name);
            slots[n].addr = (uint64_t)addr;
            slots[n].value = (uint64_t)value;
            slots[n].width = width == 4 ? 4 : 8;
            n++;
        }
    }
    fclose(f);
    return n;
}

static void check_chained_positive(const char *dir, const char *name,
                                     int expected_count,
                                     const struct expected_slot *slots,
                                     int nslots) {
    char path[4096], what[512];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    mb_image_t img;
    mb_link_ctx_t ctx;
    char err[1024] = {0};
    memset(&img, 0, sizeof(img));
    memset(&ctx, 0, sizeof(ctx));
    int rc = mb_macho_open(path, &img, err, sizeof(err));
    snprintf(what, sizeof(what), "%s: open chained-fixups fixture", name);
    check(rc == MB_OK, what);
    if (rc != MB_OK) return;
    rc = mb_macho_map(&img, err, sizeof(err));
    snprintf(what, sizeof(what), "%s: map chained-fixups fixture", name);
    check(rc == MB_OK, what);
    if (rc != MB_OK) { mb_macho_close(&img); return; }
    ctx.img = &img;
    ctx.lookup_shim = test_lookup_shim;
    reset_objc_regs();
    rc = mb_link_image(&ctx, err, sizeof(err));
    snprintf(what, sizeof(what), "%s: mb_link_image succeeds", name);
    check(rc == MB_OK, what);
    if (rc != MB_OK) fprintf(stderr, "%s: %s\n", name, err);
    if (rc == MB_OK) {
        snprintf(what, sizeof(what), "%s: chained_fixups_count %d",
                 name, expected_count);
        check(ctx.chained_fixups_count == (size_t)expected_count, what);
        int matched = 0;
        for (int i = 0; i < nslots; i++) {
            if (strcmp(slots[i].name, name) != 0) continue;
            uint64_t got = 0;
            if (slots[i].width == 4) {
                uint32_t got32 = 0;
                memcpy(&got32, (const void *)(uintptr_t)slots[i].addr, 4);
                got = got32;
            } else {
                memcpy(&got, (const void *)(uintptr_t)slots[i].addr, 8);
            }
            snprintf(what, sizeof(what),
                     "%s: slot 0x%llx got 0x%llx want 0x%llx (%d-byte)",
                     name, (unsigned long long)slots[i].addr,
                     (unsigned long long)got,
                     (unsigned long long)slots[i].value, slots[i].width);
            check(got == slots[i].value, what);
            matched++;
        }
        snprintf(what, sizeof(what), "%s: expected slot count %d", name,
                 expected_count);
        check(matched == expected_count && matched > 0, what);
    }
    mb_link_ctx_free(&ctx);
    mb_macho_close(&img);
    reset_objc_regs();
}

static void check_chained_error(const char *dir, const char *name,
                                  const char *needle) {
    char path[4096], what[512], quoted[4104];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    mb_image_t img;
    mb_link_ctx_t ctx;
    char err[1024] = {0};
    memset(&img, 0, sizeof(img));
    memset(&ctx, 0, sizeof(ctx));
    int rc = mb_macho_open(path, &img, err, sizeof(err));
    snprintf(what, sizeof(what), "%s: open malformed fixture", name);
    check(rc == MB_OK, what);
    if (rc != MB_OK) return;
    rc = mb_macho_map(&img, err, sizeof(err));
    snprintf(what, sizeof(what), "%s: map malformed fixture", name);
    check(rc == MB_OK, what);
    if (rc != MB_OK) { mb_macho_close(&img); return; }
    ctx.img = &img;
    ctx.lookup_shim = test_lookup_shim;
    reset_objc_regs();
    rc = mb_link_image(&ctx, err, sizeof(err));
    snprintf(quoted, sizeof(quoted), "\"%s\"", path);
    snprintf(what, sizeof(what),
             "%s: quoted path + LC_DYLD_CHAINED_FIXUPS error (%s)", name,
             needle);
    check(rc == MB_ERR_FORMAT && strstr(err, quoted) != NULL &&
          strstr(err, "LC_DYLD_CHAINED_FIXUPS") != NULL &&
          strstr(err, needle) != NULL, what);
    if (rc != MB_ERR_FORMAT || !strstr(err, needle))
        fprintf(stderr, "%s: rc=%d err=%s\n", name, rc, err);
    mb_link_ctx_free(&ctx);
    mb_macho_close(&img);
    reset_objc_regs();
}

static void check_objc_registration_tests(const char *dir) {
    char b_path[4096], a_path[4096], main_path[4096], fail_main[4096];
    char err[1024] = {0};
    snprintf(b_path, sizeof(b_path), "%s/agent-b-objc-order-b.dylib", dir);
    snprintf(a_path, sizeof(a_path), "%s/agent-b-objc-order-a.dylib", dir);
    snprintf(main_path, sizeof(main_path), "%s/agent-b-objc-order-main", dir);
    snprintf(fail_main, sizeof(fail_main), "%s/agent-b-objc-fail-main", dir);

    mb_image_t img;
    mb_link_ctx_t ctx;
    memset(&img, 0, sizeof(img));
    memset(&ctx, 0, sizeof(ctx));
    reset_objc_regs();
    int rc = mb_macho_open(main_path, &img, err, sizeof(err));
    check(rc == MB_OK, "objc order: open main with two dylib deps");
    if (rc == MB_OK) {
        rc = mb_macho_map(&img, err, sizeof(err));
        check(rc == MB_OK, "objc order: map main with two dylib deps");
        if (rc == MB_OK) {
            ctx.img = &img;
            ctx.lookup_shim = test_lookup_shim;
            rc = mb_link_image(&ctx, err, sizeof(err));
            check(rc == MB_OK, "objc order: mb_link_image succeeds");
            if (rc != MB_OK) fprintf(stderr, "objc order: %s\n", err);
            if (rc == MB_OK) {
                check(g_nobjc_registered == 3,
                      "objc order: registers all three images");
                const char *p0 = g_nobjc_registered > 0 ?
                    mb_image_path((mb_image_t *)g_objc_registered[0]) : NULL;
                const char *p1 = g_nobjc_registered > 1 ?
                    mb_image_path((mb_image_t *)g_objc_registered[1]) : NULL;
                const char *p2 = g_nobjc_registered > 2 ?
                    mb_image_path((mb_image_t *)g_objc_registered[2]) : NULL;
                check(p0 && strstr(p0, "agent-b-objc-order-b.dylib") &&
                      p1 && strstr(p1, "agent-b-objc-order-a.dylib") &&
                      p2 && strcmp(p2, main_path) == 0,
                      "objc order: dependency-first B, A, then main last");
                void *ha = mb_dyld_dlopen(a_path);
                check(g_nobjc_registered == 3 && g_nobjc_registered > 2 &&
                      ha == g_objc_registered[1],
                      "objc order: repeated dlopen does not re-register");
                char err2[1024] = {0};
                int rc2 = mb_link_image(&ctx, err2, sizeof(err2));
                check(rc2 == MB_OK && g_nobjc_registered == 3,
                      "objc order: second mb_link_image is idempotent");
            }
        }
    }
    mb_link_ctx_free(&ctx);
    mb_macho_close(&img);
    reset_objc_regs();

    /* Registration failure must propagate with the image path quoted. */
    memset(&img, 0, sizeof(img));
    memset(&ctx, 0, sizeof(ctx));
    memset(err, 0, sizeof(err));
    reset_objc_regs();
    g_objc_fail_substr = "agent-b-objc-fail.dylib";
    rc = mb_macho_open(fail_main, &img, err, sizeof(err));
    check(rc == MB_OK, "objc fail: open main with failing dylib");
    if (rc == MB_OK) {
        rc = mb_macho_map(&img, err, sizeof(err));
        check(rc == MB_OK, "objc fail: map main with failing dylib");
        if (rc == MB_OK) {
            ctx.img = &img;
            ctx.lookup_shim = test_lookup_shim;
            rc = mb_link_image(&ctx, err, sizeof(err));
            check(rc == MB_ERR_FORMAT &&
                  strstr(err, "agent-b-objc-fail.dylib") != NULL &&
                  strstr(err, "mb_objc_register_image failed (-1)") != NULL,
                  "objc fail: error quotes image path and propagates");
            if (rc != MB_ERR_FORMAT)
                fprintf(stderr, "objc fail: rc=%d err=%s\n", rc, err);
        }
    }
    mb_link_ctx_free(&ctx);
    mb_macho_close(&img);
    reset_objc_regs();
}

static void run_chained_and_order_tests(const char *dir) {
    char manifest[4096];
    struct expected_slot slots[64];
    snprintf(manifest, sizeof(manifest), "%s/chained-expected.txt", dir);
    int nslots = read_expected(manifest, slots, 64);
    check(nslots == 24, "chained manifest parsed (24 expected slots)");
    static const struct {
        const char *name;
        int count;
    } positive[] = {
        { "chain-ptr64", 2 },
        { "chain-ptr64-offset", 2 },
        { "chain-multi", 3 },
        { "chain-multi-offset", 3 },
        { "chain-ptr32", 2 },
        { "chain-ptr32-bind", 1 },
        { "chain-ptr32-nonptr", 1 },
        { "chain-ptr32-cache", 2 },
        { "chain-ptr32-firmware", 2 },
        { "chain-multi32", 3 },
        { "chain-zlib-stored", 1 },
        { "chain-zlib-fixed", 1 },
        { "chain-zlib-dynamic", 1 },
    };
    for (size_t i = 0; i < sizeof(positive) / sizeof(positive[0]); i++)
        check_chained_positive(dir, positive[i].name, positive[i].count,
                               slots, nslots);
    check_chained_error(dir, "chain-zlib-bad",
                        "LC_DYLD_CHAINED_FIXUPS compressed symbol pool zlib inflate failed");
    check_chained_error(dir, "chain-bad-format",
                        "LC_DYLD_CHAINED_FIXUPS pointer format 8 (DYLD_CHAINED_PTR_64_KERNEL_CACHE) not supported");
    check_chained_error(dir, "chain-arm64e-7",
                        "LC_DYLD_CHAINED_FIXUPS pointer format 7 (DYLD_CHAINED_PTR_ARM64E_KERNEL) is arm64e and not supported");
    check_chained_error(dir, "chain-arm64e-9",
                        "LC_DYLD_CHAINED_FIXUPS pointer format 9 (DYLD_CHAINED_PTR_ARM64E_USERLAND) is arm64e and not supported");
    check_chained_error(dir, "chain-arm64e-12",
                        "LC_DYLD_CHAINED_FIXUPS pointer format 12 (DYLD_CHAINED_PTR_ARM64E_USERLAND24) is arm64e and not supported");
    check_chained_error(dir, "chain-truncated-head",
                        "LC_DYLD_CHAINED_FIXUPS header too small");
    check_chained_error(dir, "chain-truncated-starts",
                        "LC_DYLD_CHAINED_FIXUPS offsets outside header");
    check_chained_error(dir, "chain-multi-bad",
                        "LC_DYLD_CHAINED_FIXUPS multi-start index 1 out of bounds");
    check_objc_registration_tests(dir);
}

/* ---------------------------------------------------------- Wave 3: Apple */

static void check_repl_map(const char *repl_dir, const char *apple,
                           const char *file) {
    char want[4096], what[512];
    snprintf(want, sizeof(want), "%s/%s", repl_dir, file);
    mb_dyld_install_name_map_t m = mb_dyld_install_name_map(apple);
    snprintf(what, sizeof(what), "install-name map %s -> %s", apple, file);
    check(m.kind == MB_DYLD_MAP_REPLACEMENT && m.name &&
          strcmp(m.name, want) == 0 && access(want, R_OK) == 0 &&
          m.framework && m.framework[0], what);
    if (m.kind != MB_DYLD_MAP_REPLACEMENT || !m.name ||
        strcmp(m.name, want) != 0)
        fprintf(stderr, "map %s: kind=%d name=%s want=%s\n", apple,
                (int)m.kind, m.name ? m.name : "(null)", want);
}

static void check_install_name_map_tests(const char *repl_dir) {
    char saved[4096] = {0};
    const char *old = getenv("MB_REPLACE_PREFIX");
    if (old) snprintf(saved, sizeof(saved), "%s", old);
    setenv("MB_REPLACE_PREFIX", repl_dir, 1);
    unsetenv("MB_DYLD_MAP");

    mb_dyld_install_name_map_t m =
        mb_dyld_install_name_map("/usr/lib/libSystem.B.dylib");
    check(m.kind == MB_DYLD_MAP_SHIM, "map libSystem.B.dylib -> shim");
    m = mb_dyld_install_name_map("/usr/lib/libSystem.dylib");
    check(m.kind == MB_DYLD_MAP_SHIM, "map libSystem.dylib -> shim");

    check_repl_map(repl_dir, "/usr/lib/libobjc.A.dylib", "libobjc.A.dylib");
    check_repl_map(repl_dir,
                   "/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation",
                   "Foundation");
    check_repl_map(repl_dir,
                   "/System/Library/Frameworks/AppKit.framework/Versions/C/AppKit",
                   "AppKit");
    check_repl_map(repl_dir,
                   "/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation",
                   "CoreFoundation");
    check_repl_map(repl_dir,
                   "/System/Library/Frameworks/CoreGraphics.framework/Versions/A/CoreGraphics",
                   "CoreGraphics");
    check_repl_map(repl_dir,
                   "/System/Library/Frameworks/CoreText.framework/Versions/A/CoreText",
                   "CoreText");
    check_repl_map(repl_dir, "/usr/lib/system/libdispatch.dylib",
                   "libdispatch.dylib");
    check_repl_map(repl_dir,
                   "/System/Library/Frameworks/Security.framework/Versions/A/Security",
                   "Security");

    m = mb_dyld_install_name_map(
        "/System/Library/Frameworks/QuickTime.framework/Versions/A/QuickTime");
    check(m.kind == MB_DYLD_MAP_MISSING && m.framework &&
          strcmp(m.framework, "QuickTime") == 0,
          "map unshipped Apple framework -> missing/QuickTime");

    setenv("MB_DYLD_MAP",
           "/usr/lib/libcustom.dylib=/tmp/custom-replacement.dylib", 1);
    m = mb_dyld_install_name_map("/usr/lib/libcustom.dylib");
    check(m.kind == MB_DYLD_MAP_REPLACEMENT && m.name &&
          strcmp(m.name, "/tmp/custom-replacement.dylib") == 0,
          "MB_DYLD_MAP override maps custom Apple path");
    setenv("MB_DYLD_MAP", "/usr/lib/libfake.dylib=shim", 1);
    m = mb_dyld_install_name_map("/usr/lib/libfake.dylib");
    check(m.kind == MB_DYLD_MAP_SHIM, "MB_DYLD_MAP override shim");
    setenv("MB_DYLD_MAP", "/usr/lib/libgone.dylib=missing", 1);
    m = mb_dyld_install_name_map("/usr/lib/libgone.dylib");
    check(m.kind == MB_DYLD_MAP_MISSING, "MB_DYLD_MAP override missing");
    unsetenv("MB_DYLD_MAP");

    if (saved[0]) setenv("MB_REPLACE_PREFIX", saved, 1);
    else unsetenv("MB_REPLACE_PREFIX");
}

static void check_replacement_load_tests(const char *dir, const char *repl_dir) {
    char path[4096], err[1024] = {0}, lasterr[1024] = {0};
    char saved[4096] = {0};
    const char *old = getenv("MB_REPLACE_PREFIX");
    if (old) snprintf(saved, sizeof(saved), "%s", old);
    setenv("MB_REPLACE_PREFIX", repl_dir, 1);
    unsetenv("MB_DYLD_MAP");

    snprintf(path, sizeof(path), "%s/apple-objc-main", dir);
    mb_image_t img;
    mb_link_ctx_t ctx;
    memset(&img, 0, sizeof(img));
    memset(&ctx, 0, sizeof(ctx));
    reset_objc_regs();
    int rc = mb_macho_open(path, &img, err, sizeof(err));
    check(rc == MB_OK, "apple-objc-main: open");
    if (rc == MB_OK) {
        rc = mb_macho_map(&img, err, sizeof(err));
        check(rc == MB_OK, "apple-objc-main: map");
        if (rc == MB_OK) {
            ctx.img = &img;
            ctx.lookup_shim = test_lookup_shim;
            rc = mb_link_image(&ctx, err, sizeof(err));
            check(rc == MB_OK,
                  "apple-objc-main: install-name replacement links");
            if (rc != MB_OK) fprintf(stderr, "apple-objc-main: %s\n", err);
            if (rc == MB_OK) {
                uint64_t got = 0;
                memcpy(&got, (const void *)(uintptr_t)0x430002010ULL, 8);
                check(got == 0x33330000ULL,
                      "apple-objc-main: _objc_msgSend bound via replacement re-export");
                check(ctx.chained_fixups_count == 1,
                      "apple-objc-main: one chained fixup applied");
                check(mb_dyld_image_count() == 2,
                      "apple-objc-main: main + replacement images");
                mb_image_t *ri = mb_dyld_image_at(1);
                check(ri && mb_image_path(ri) &&
                      strstr(mb_image_path(ri), "libobjc.A.dylib") != NULL,
                      "apple-objc-main: replacement image path");
                check(mb_dyld_lookup(ri, "_objc_msgSend") ==
                      (void *)(uintptr_t)0x33330000ULL,
                      "apple-objc-main: mb_dyld_lookup via replacement trie");
                check(mb_dyld_lookup_flat("_objc_msgSend") ==
                      (void *)(uintptr_t)0x33330000ULL,
                      "apple-objc-main: flat lookup finds replacement symbol");
                void *h = mb_dyld_dlopen("/usr/lib/libobjc.A.dylib");
                check(h != NULL && h == ri,
                      "dlopen Apple install name returns loaded replacement");
                if (h) {
                    check(mb_dyld_dlsym(h, "_objc_msgSend") ==
                          (void *)(uintptr_t)0x33330000ULL,
                          "dlsym on replacement handle resolves re-export");
                    check(mb_dyld_dlclose(h) == 0,
                          "dlclose replacement handle is a no-op");
                }
                void *hs = mb_dyld_dlopen("/usr/lib/libSystem.B.dylib");
                check(hs != NULL, "dlopen libSystem.B.dylib returns shim handle");
                if (hs)
                    check(mb_dyld_dlsym(hs, "_write") ==
                          (void *)(uintptr_t)0x11110000ULL,
                          "dlsym on libSystem shim handle");
                void *hm = mb_dyld_dlopen(
                    "/System/Library/Frameworks/QuickTime.framework/Versions/A/QuickTime");
                mb_dyld_last_error(lasterr, sizeof(lasterr));
                check(hm == NULL && strstr(lasterr, "not provided") != NULL &&
                      strstr(lasterr, "\"QuickTime\"") != NULL,
                      "dlopen unshipped framework: explicit not provided");
            }
            mb_macho_close(&img);
        }
    }
    mb_link_ctx_free(&ctx);
    reset_objc_regs();

    /* Strong Apple framework dependency that is not shipped. */
    memset(&img, 0, sizeof(img));
    memset(&ctx, 0, sizeof(ctx));
    memset(err, 0, sizeof(err));
    snprintf(path, sizeof(path), "%s/apple-missing-main", dir);
    reset_objc_regs();
    rc = mb_macho_open(path, &img, err, sizeof(err));
    check(rc == MB_OK, "apple-missing-main: open");
    if (rc == MB_OK) {
        rc = mb_macho_map(&img, err, sizeof(err));
        check(rc == MB_OK, "apple-missing-main: map");
        if (rc == MB_OK) {
            ctx.img = &img;
            ctx.lookup_shim = test_lookup_shim;
            rc = mb_link_image(&ctx, err, sizeof(err));
            check(rc == MB_ERR_IO && strstr(err, "not provided") != NULL &&
                  strstr(err,
                         "\"/System/Library/Frameworks/QuickTime.framework/Versions/A/QuickTime\"") != NULL &&
                  strstr(err, "\"QuickTime\"") != NULL,
                  "apple-missing-main: strong missing framework error");
            if (rc == MB_OK) fprintf(stderr, "apple-missing-main unexpectedly linked\n");
        }
        mb_macho_close(&img);
    }
    mb_link_ctx_free(&ctx);
    reset_objc_regs();

    /* Known replacement, but MB_REPLACE_PREFIX points where it is absent. */
    setenv("MB_REPLACE_PREFIX", dir, 1);
    memset(&img, 0, sizeof(img));
    memset(&ctx, 0, sizeof(ctx));
    memset(err, 0, sizeof(err));
    snprintf(path, sizeof(path), "%s/apple-objc-main", dir);
    reset_objc_regs();
    rc = mb_macho_open(path, &img, err, sizeof(err));
    check(rc == MB_OK, "apple replacement missing: open main");
    if (rc == MB_OK) {
        rc = mb_macho_map(&img, err, sizeof(err));
        check(rc == MB_OK, "apple replacement missing: map main");
        if (rc == MB_OK) {
            ctx.img = &img;
            ctx.lookup_shim = test_lookup_shim;
            rc = mb_link_image(&ctx, err, sizeof(err));
            check(rc == MB_ERR_IO && strstr(err, "not provided") != NULL &&
                  strstr(err, "\"/usr/lib/libobjc.A.dylib\"") != NULL &&
                  strstr(err, "replacement dylib") != NULL &&
                  strstr(err, "missing") != NULL,
                  "apple replacement missing: explicit not provided error");
        }
        mb_macho_close(&img);
    }
    mb_link_ctx_free(&ctx);
    reset_objc_regs();
    if (saved[0]) setenv("MB_REPLACE_PREFIX", saved, 1);
    else unsetenv("MB_REPLACE_PREFIX");
}

static void check_wave3_objc_sections(const char *dir) {
    char path[4096], lasterr[1024] = {0};
    snprintf(path, sizeof(path), "%s/apple-sections.dylib", dir);
    reset_objc_regs();
    void *h = mb_dyld_dlopen(path);
    mb_dyld_last_error(lasterr, sizeof(lasterr));
    check(h != NULL, "dlopen apple-sections.dylib with LC_BUILD_VERSION tools");
    if (!h) fprintf(stderr, "apple-sections: %s\n", lasterr);
    if (h) {
        void *cr = NULL, *sr = NULL;
        size_t crn = 0, srn = 0;
        int rc = mb_dyld_objc_refs(h, &cr, &crn, &sr, &srn);
        check(rc == 0 && crn == 2 && cr &&
              ((const uint64_t *)cr)[0] == 0xa1a1 &&
              ((const uint64_t *)cr)[1] == 0xa2a2,
              "mb_dyld_objc_refs classrefs count/pointers");
        check(rc == 0 && srn == 1 && sr &&
              ((const uint64_t *)sr)[0] == 0xb1b1,
              "mb_dyld_objc_refs superrefs count/pointers");
        void *st = NULL;
        size_t stn = 0;
        uint32_t stub = 0;
        rc = mb_dyld_objc_stubs(h, &st, &stn, &stub);
        check(rc == 0 && st != NULL && stn == 32 && stub == 16 &&
              ((const uint32_t *)st)[0] == 0x90000001,
              "mb_dyld_objc_stubs exposes 16-byte clang stubs");
        void *gd = NULL;
        size_t gs = 0;
        check(mb_dyld_get_section(h, "__TEXT", "__objc_stubs", &gd, &gs) == 1 &&
              gd == st && gs == 32,
              "generic get_section finds __objc_stubs");
        check(mb_dyld_supports_objc_stubs() == 1,
              "mb_dyld_supports_objc_stubs reports clang stubs");
        check(mb_dyld_objc_refs((void *)0x1234, &cr, &crn, &sr, &srn) < 0,
              "mb_dyld_objc_refs invalid handle is an error");
        check(mb_dyld_objc_stubs((void *)0x1234, &st, &stn, &stub) < 0,
              "mb_dyld_objc_stubs invalid handle is an error");
    }
    mb_dyld_reset();
    reset_objc_regs();

    snprintf(path, sizeof(path), "%s/apple-bad-platform.dylib", dir);
    h = mb_dyld_dlopen(path);
    mb_dyld_last_error(lasterr, sizeof(lasterr));
    check(h == NULL && strstr(lasterr, "LC_BUILD_VERSION platform 13 unsupported") != NULL &&
          strstr(lasterr, path) != NULL,
          "bad LC_BUILD_VERSION platform is a quoted error");
    snprintf(path, sizeof(path), "%s/apple-bad-buildsize.dylib", dir);
    h = mb_dyld_dlopen(path);
    mb_dyld_last_error(lasterr, sizeof(lasterr));
    check(h == NULL && strstr(lasterr, "LC_BUILD_VERSION ntools 1 does not fit cmdsize 24") != NULL &&
          strstr(lasterr, path) != NULL,
          "bad LC_BUILD_VERSION ntools/cmdsize is a quoted error");
    mb_dyld_reset();
    reset_objc_regs();
}

/* Wave 4: framework shell load/lookup checks and optional real dylib. */
static void check_framework_shell_tests(const char *repl_dir) {
    static const struct {
        const char *name;
        const char *apple;
        const char *symbol;
    } shells[] = {
        { "CoreServices",
          "/System/Library/Frameworks/CoreServices.framework/Versions/A/CoreServices",
          "_UTTypeCreatePreferredIdentifierForTag" },
        { "IOKit",
          "/System/Library/Frameworks/IOKit.framework/Versions/A/IOKit",
          "_IOServiceMatching" },
        { "QuartzCore",
          "/System/Library/Frameworks/QuartzCore.framework/Versions/A/QuartzCore",
          "_CATransactionBegin" },
        { "Metal",
          "/System/Library/Frameworks/Metal.framework/Versions/A/Metal",
          "_MTLCreateSystemDefaultDevice" },
        { "CoreAnimation",
          "/System/Library/Frameworks/CoreAnimation.framework/Versions/A/CoreAnimation",
          "_CAAnimationGetTypeID" },
        { "AVFoundation",
          "/System/Library/Frameworks/AVFoundation.framework/Versions/A/AVFoundation",
          "_AVCaptureDeviceRequestAccessForMediaType" },
        { "CoreData",
          "/System/Library/Frameworks/CoreData.framework/Versions/A/CoreData",
          "_OBJC_CLASS_$_NSManagedObject" },
        { "WebKit",
          "/System/Library/Frameworks/WebKit.framework/Versions/A/WebKit",
          "_OBJC_CLASS_$_WKWebView" },
    };
    for (size_t i = 0; i < sizeof(shells) / sizeof(shells[0]); i++) {
        char what[512], path[4096], lasterr[512] = {0};
        mb_dyld_install_name_map_t m =
            mb_dyld_install_name_map(shells[i].apple);
        snprintf(path, sizeof(path), "%s/%s", repl_dir, shells[i].name);
        snprintf(what, sizeof(what), "framework shell %s: install-name map",
                 shells[i].name);
        check(m.kind == MB_DYLD_MAP_REPLACEMENT && m.name &&
              strcmp(m.name, path) == 0 && access(path, R_OK) == 0,
              what);
        void *h = mb_dyld_dlopen(m.name ? m.name : path);
        mb_dyld_last_error(lasterr, sizeof(lasterr));
        snprintf(what, sizeof(what), "framework shell %s: dlopen", shells[i].name);
        check(h != NULL, what);
        if (!h) fprintf(stderr, "framework shell %s: %s\n", shells[i].name,
                        lasterr);
        if (h) {
            void *sym = mb_dyld_lookup(h, shells[i].symbol);
            snprintf(what, sizeof(what),
                     "framework shell %s: whitelist lookup %s", shells[i].name,
                     shells[i].symbol);
            check(sym != NULL, what);
            snprintf(what, sizeof(what),
                     "framework shell %s: dlsym whitelist", shells[i].name);
            check(mb_dyld_dlsym(h, shells[i].symbol) != NULL, what);
            snprintf(what, sizeof(what),
                     "framework shell %s: non-whitelist symbol unresolved",
                     shells[i].name);
            check(mb_dyld_lookup(h, "_MB_not_in_shell_whitelist") == NULL, what);
            void *tab = NULL;
            size_t tabsize = 0;
            snprintf(what, sizeof(what),
                     "framework shell %s: __TEXT,__mb_shell table", shells[i].name);
            check(mb_dyld_get_section(h, "__TEXT", "__mb_shell", &tab,
                                       &tabsize) == 1 &&
                  tab != NULL && tabsize >= 16 &&
                  memcmp(tab, "MBS1", 4) == 0, what);
        }
        mb_dyld_reset();
        reset_objc_regs();
    }
    /* Also load one shell through its Apple install name. */
    void *h = mb_dyld_dlopen(
        "/System/Library/Frameworks/CoreServices.framework/Versions/A/CoreServices");
    check(h != NULL && mb_dyld_lookup(h, "_UTTypeCreatePreferredIdentifierForTag") != NULL,
          "framework shell CoreServices: dlopen by Apple install name");
    mb_dyld_reset();
    reset_objc_regs();
}

static void *real_dylib_shim(const char *name) {
    if (!name) return NULL;
    return (void *)(uintptr_t)0x99990000ULL;
}

static void check_real_apple_dylib_fixture(const char *fixture_dir) {
    const char *dylib = getenv("MB_APPLE_DYLIB_FIXTURE");
    if (!dylib || !dylib[0]) {
        printf("SKIP: real Apple dylib fixture (MB_APPLE_DYLIB_FIXTURE unset; "
               "synthetic fixtures only)\n");
        return;
    }
    char path[4096], err[1024] = {0};
    mb_image_t img;
    mb_link_ctx_t ctx;
    memset(&img, 0, sizeof(img));
    memset(&ctx, 0, sizeof(ctx));
    snprintf(path, sizeof(path), "%s/apple-objc-main", fixture_dir);
    reset_objc_regs();
    int rc = mb_macho_open(path, &img, err, sizeof(err));
    check(rc == MB_OK, "real Apple dylib fixture: synthetic main open");
    if (rc == MB_OK) {
        rc = mb_macho_map(&img, err, sizeof(err));
        check(rc == MB_OK, "real Apple dylib fixture: synthetic main map");
        if (rc == MB_OK) {
            ctx.img = &img;
            ctx.lookup_shim = real_dylib_shim;
            rc = mb_link_image(&ctx, err, sizeof(err));
            check(rc == MB_OK, "real Apple dylib fixture: synthetic main link");
            if (rc == MB_OK) {
                void *h = mb_dyld_dlopen(dylib);
                char lasterr[512] = {0};
                mb_dyld_last_error(lasterr, sizeof(lasterr));
                check(h != NULL, "real Apple dylib fixture: dlopen");
                if (!h) fprintf(stderr, "real Apple dylib fixture: %s\n",
                                lasterr);
                if (h) {
                    const char *sym = getenv("MB_APPLE_DYLIB_SYMBOL");
                    if (sym && sym[0]) {
                        char what[512];
                        snprintf(what, sizeof(what),
                                 "real Apple dylib fixture: export trie symbol %s",
                                 sym);
                        check(mb_dyld_lookup(h, sym) != NULL &&
                              mb_dyld_dlsym(h, sym) != NULL, what);
                    } else {
                        printf("SKIP: real Apple dylib symbol check "
                               "(MB_APPLE_DYLIB_SYMBOL unset)\n");
                    }
                }
            }
            mb_macho_close(&img);
        }
    }
    mb_link_ctx_free(&ctx);
    reset_objc_regs();
}

int main(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "usage: host-test <stub-objc.dylib> <stub-objc-main> <libsym.dylib> [fixture-dir] [replacements-dir]\n");
        return 2;
    }
    const char *objc_dylib = argv[1];
    const char *objc_main = argv[2];
    const char *libsym = argv[3];
    const char *fixture_dir = argc >= 5 ? argv[4] : NULL;
    const char *repl_dir = argc >= 6 ? argv[5] : NULL;
    char lasterr[512] = {0};

    reset_objc_regs();
    void *h = mb_dyld_dlopen(objc_dylib);
    mb_dyld_last_error(lasterr, sizeof(lasterr));
    check(h != NULL, "dlopen absolute objc stub dylib");
    if (!h) fprintf(stderr, "dlopen failed: %s\n", lasterr);
    if (h) {
        check(g_nobjc_registered == 1 && g_objc_registered[0] == h,
              "dlopen registers the ObjC dylib image once");
        check_objc(h, "stub dylib");
        check(mb_image_path(h) && strcmp(mb_image_path(h), objc_dylib) == 0,
              "mb_image_path returns resolved dylib path");
        check(mb_dyld_image_count() == 1 && mb_dyld_image_at(0) == h &&
              mb_dyld_main_image() == NULL,
              "image graph without main: one handle, main NULL");
        void *base = mb_dyld_image_base(h);
        void *sdata = NULL;
        size_t ssize = 0;
        check(base != NULL &&
              mb_dyld_get_section(h, "__DATA", "__objc_classlist", &sdata, &ssize) == 1 &&
              (uintptr_t)sdata >= (uintptr_t)base,
              "mb_dyld_image_base lies below the mapped sections");
    }

    void *hs = mb_dyld_dlopen(libsym);
    mb_dyld_last_error(lasterr, sizeof(lasterr));
    check(hs != NULL, "dlopen libSym dylib (exports trie)");
    if (!hs) fprintf(stderr, "dlopen libSym failed: %s\n", lasterr);
    if (hs) {
        check(g_nobjc_registered == 2 && g_objc_registered[0] == h &&
              g_objc_registered[1] == hs,
              "second dlopen registers only the new image");
        void *pv = mb_dyld_dlsym(hs, "_dl_value");
        void *pd = mb_dyld_dlsym(hs, "_dl_data");
        check(pv != NULL, "dlsym _dl_value found");
        check(pd != NULL, "dlsym _dl_data found");
        if (pd) check(*(const volatile int *)pd == 7, "dlsym _dl_data value 7");
        check(mb_dyld_dlsym(hs, "_does_not_exist") == NULL,
              "dlsym missing symbol returns NULL");
        check(mb_dyld_lookup(hs, "_dl_value") == pv,
              "mb_dyld_lookup(handle) equals dlsym");
        check(mb_dyld_lookup_flat("_dl_value") == pv,
              "mb_dyld_lookup_flat finds loaded dylib export");
        check(mb_dyld_dlclose(hs) == 0, "dlclose returns 0 (no-op)");
        check(mb_dyld_dlsym(hs, "_dl_value") == pv,
              "dlclose no-op keeps the handle usable");
        check(mb_dyld_dlclose((void *)0x1234) < 0,
              "dlclose invalid handle is an error");
        check(mb_dyld_image_base(hs) != NULL &&
              (uintptr_t)pv >= (uintptr_t)mb_dyld_image_base(hs),
              "dlsym pointer lies above the dylib image base");
    }

    check(mb_dyld_dlopen("relative.dylib") == NULL,
          "dlopen rejects a non-absolute path");
    mb_dyld_last_error(lasterr, sizeof(lasterr));
    check(strstr(lasterr, "absolute") != NULL,
          "last_error explains the absolute-path rule");

    mb_dyld_reset();
    check(mb_dyld_image_count() == 0 && mb_dyld_main_image() == NULL,
          "mb_dyld_reset clears the explicit dlopen graph");
    reset_objc_regs();

    mb_image_t img;
    mb_link_ctx_t ctx;
    char err[1024] = {0};
    memset(&img, 0, sizeof(img));
    memset(&ctx, 0, sizeof(ctx));
    int rc = mb_macho_open(objc_main, &img, err, sizeof(err));
    check(rc == MB_OK, "open stub ObjC main image");
    if (rc == MB_OK) {
        rc = mb_macho_map(&img, err, sizeof(err));
        check(rc == MB_OK, "map stub ObjC main image");
        if (rc == MB_OK) {
            ctx.img = &img;
            ctx.verbose = 0;
            rc = mb_link_image(&ctx, err, sizeof(err));
            check(rc == MB_OK, "mb_link_image accepts the ObjC main image");
            if (rc == MB_OK) {
                check(g_nobjc_registered == 1 && g_objc_registered[0] == &img,
                      "mb_link_image registers the main image once");
                check(mb_dyld_main_image() == &img, "main image pointer");
                check(mb_image_path(&img) && strcmp(mb_image_path(&img), objc_main) == 0,
                      "mb_image_path(main) returns the executable path");
                check_objc(NULL, "main image NULL handle");
            } else {
                fprintf(stderr, "mb_link_image: %s\n", err);
            }
            mb_macho_close(&img);
            mb_link_ctx_free(&ctx);
            check(mb_dyld_main_image() == NULL,
                  "mb_link_ctx_free clears the main image graph");
        } else {
            mb_macho_close(&img);
        }
    }

    if (fixture_dir) run_chained_and_order_tests(fixture_dir);
    if (fixture_dir && repl_dir) {
        check_install_name_map_tests(repl_dir);
        check_replacement_load_tests(fixture_dir, repl_dir);
        check_wave3_objc_sections(fixture_dir);
        check_framework_shell_tests(repl_dir);
        check_real_apple_dylib_fixture(fixture_dir);
    }

    printf("Host checks: %d passed, %d failed\n", g_checks - g_failures, g_failures);
    return g_failures ? 1 : 0;
}
