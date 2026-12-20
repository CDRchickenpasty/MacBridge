/*
 * host-test.c — host-side checks for agent B's dlopen/dlsym/dlclose and
 * ObjC section readout contracts. No ARM64 guest code executes here; the
 * stub main is parsed, mapped and linked to exercise the NULL (main) handle.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "macho.h"
#include "dyld.h"
#include "mb_dyld.h"

static int g_checks, g_failures;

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
    snprintf(what, sizeof(what), "%s: invalid handle is an error", label);
    check(mb_dyld_get_section((void *)0x1234, "__DATA", "__objc_selrefs",
                              &data, &size) < 0, what);
    snprintf(what, sizeof(what), "%s: objc_sections invalid handle error", label);
    check(mb_dyld_objc_sections((void *)0x1234, NULL, NULL, NULL, NULL, NULL,
                                NULL, NULL, NULL) < 0, what);
    return g_failures;
}

int main(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "usage: host-test <stub-objc.dylib> <stub-objc-main> <libsym.dylib>\n");
        return 2;
    }
    const char *objc_dylib = argv[1];
    const char *objc_main = argv[2];
    const char *libsym = argv[3];
    char lasterr[512] = {0};

    void *h = mb_dyld_dlopen(objc_dylib);
    mb_dyld_last_error(lasterr, sizeof(lasterr));
    check(h != NULL, "dlopen absolute objc stub dylib");
    if (!h) fprintf(stderr, "dlopen failed: %s\n", lasterr);
    if (h) {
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

    printf("Host checks: %d passed, %d failed\n", g_checks - g_failures, g_failures);
    return g_failures ? 1 : 0;
}
