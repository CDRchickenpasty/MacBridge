/*
 * smoke_main.c — agent D validation driver (not part of the shipped loader).
 *
 * Compiles the existing loader sources plus the D CF/AppKit/.app modules and
 * links with -Wl,--wrap=mb_shim_call so guest calls to the D shim table are
 * dispatched without editing src/shims.c (the coordinator's wiring is a
 * separate registration request). Used by the agent-D validation workflow.
 */
#define _GNU_SOURCE
#include "../../../src/mb_app_bundle.h"
#include "../../../src/mb_cf.h"
#include "../../../src/mb_appkit.h"
#include "../../../src/macho.h"
#include "../../../src/dyld.h"
#include "../../../src/shims.h"
#include "../../../src/arm64.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern int __real_mb_shim_call(void *fn, const uint64_t args[6], uint64_t *ret);

int __wrap_mb_shim_call(void *fn, const uint64_t args[6], uint64_t *ret) {
    if (__real_mb_shim_call(fn, args, ret)) return 1;
    if (mb_cf_shim_call(fn, args, ret)) return 1;
    if (mb_appkit_shim_call(fn, args, ret)) return 1;
    return 0;
}

static void *combined_lookup(const char *name) {
    void *p = mb_shim_lookup(name);
    if (p) return p;
    p = mb_cf_shim_lookup(name);
    if (p) return p;
    return mb_appkit_shim_lookup(name);
}

static int is_app(const char *path) {
    return mb_app_bundle_is_app(path);
}

static int run_macho(const char *path, int argc, char **argv) {
    mb_image_t image;
    memset(&image, 0, sizeof(image));
    char err[1024] = {0};
    int rc = mb_macho_open(path, &image, err, sizeof(err));
    if (rc != MB_OK) {
        fprintf(stderr, "smoke: %s: %s\n", path, err);
        return 126;
    }
    rc = mb_macho_map(&image, err, sizeof(err));
    if (rc != MB_OK) {
        fprintf(stderr, "smoke: map %s: %s\n", path, err);
        mb_macho_close(&image);
        return 126;
    }
    mb_link_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.img = &image;
    ctx.lookup_shim = combined_lookup;
    rc = mb_link_image(&ctx, err, sizeof(err));
    if (rc != MB_OK) {
        fprintf(stderr, "smoke: link %s: %s\n", path, err);
        for (size_t i = 0; i < ctx.missing_count; i++)
            fprintf(stderr, "  missing symbol: %s\n", ctx.missing[i]);
        mb_link_ctx_free(&ctx);
        mb_macho_close(&image);
        return 123;
    }
    mb_shims_init();
    mb_shims_set_args(argc, argv);
    int exit_code = 126;
    rc = mb_a64_run(&ctx, argc, argv, NULL, 0, &exit_code, err, sizeof(err));
    if (rc != MB_OK)
        fprintf(stderr, "smoke: run %s: %s\n", path, err);
    mb_link_ctx_free(&ctx);
    mb_macho_close(&image);
    return rc == MB_OK ? exit_code : 126;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: mb-agent-d-smoke <arm64-macho|app.app> [args...]\n");
        return 2;
    }
    const char *path = argv[1];
    int rc;
    if (is_app(path)) {
        rc = mb_app_bundle_launch_ex(path, 0, NULL, NULL, 0);
        if (rc < 0) {
            fprintf(stderr, "smoke: %s: %s\n", path, mb_app_bundle_last_error());
            return 126;
        }
    } else {
        rc = run_macho(path, argc - 1, argv + 1);
    }
    return rc;
}
