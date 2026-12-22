/*
 * main.c — MacBridge loader entry point (Apple Silicon / ARM64 target).
 *
 * Usage: mb-loader [--dry-run] [--verbose] [--] <arm64-macho> [args...]
 *
 * Loads an ARM64 macOS Mach-O executable, links it against the
 * Darwin/libSystem compatibility layer and executes its ARM64 instructions
 * through the userspace engine (src/arm64.c) on this x86-64 host.
 *
 * Exit codes:
 *   125  MB_ERR_ARCH (x86-64 or non-arm64 Mach-O — out of scope)
 *   126  MB_ERR_FORMAT / MB_ERR_MAP / MB_ERR_OVERLAP
 *   124  MB_ERR_ENTRY (no valid entry point)
 *   123  MB_ERR_SYMBOL (unresolved imports)
 *   2    loader usage error
 * Otherwise the exit status of the executed ARM64 Mach-O process itself.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>

#include "macho.h"
#include "dyld.h"
#include "shims.h"
#include "mb_app_bundle.h"
#include "mb_appkit.h"
#include "mb_app_bundle.h"
#include "mb_xpc.h"
#include "mb_app_bundle.h"
#include "arm64.h"
#include "mb_dispatch.h"
#include "mb_objc.h"
#include "mb_foundation_io.h"

static void *lookup_shim(const char *name) {
    void *p = mb_shim_lookup(name);
    return p ? p : mb_objc_lookup_symbol(name);
}

static void usage(void) {
    fprintf(stderr,
            "usage: mb-loader [--dry-run] [--verbose] [--] <arm64-macho> [args...]\n"
            "  --dry-run   parse, map and link, print diagnostics, do not execute\n");
    exit(2);
}

static int exit_for_rc(int rc) {
    switch (rc) {
        case MB_OK: return 0;
        case MB_ERR_ARCH: return 125;
        case MB_ERR_ENTRY: return 124;
        case MB_ERR_SYMBOL: return 123;
        default: return 126;
    }
}

int main(int argc, char **argv) {
    int dry_run = 0, verbose = 0;
    int argi = 1;
    while (argi < argc) {
        if (strcmp(argv[argi], "--dry-run") == 0) { dry_run = 1; argi++; }
        else if (strcmp(argv[argi], "--verbose") == 0 || strcmp(argv[argi], "-v") == 0) { verbose++; argi++; }
        else if (strcmp(argv[argi], "-vv") == 0) { verbose += 2; argi++; }
        else if (strcmp(argv[argi], "--") == 0) { argi++; break; }
        else if (argv[argi][0] == '-' && argv[argi][1] != '\0') usage();
        else break;
    }
    if (argi >= argc) usage();
    const char *path = argv[argi];
    int guest_argc = argc - argi;
    char **guest_argv = argv + argi;

    char err[1024] = {0};
    mb_image_t image;
    mb_link_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.lookup_shim = lookup_shim;
    ctx.verbose = verbose;

    if (mb_app_bundle_is_app(path)) {
        int arc = mb_app_bundle_launch(path);
        if (arc < 0) {
            fprintf(stderr, "mb-loader: %s: %s\n", path, mb_app_bundle_last_error());
            return exit_for_rc(arc);
        }
        return arc;
    }
    int rc = mb_macho_open(path, &image, err, sizeof(err));
    if (rc != MB_OK) {
        fprintf(stderr, "mb-loader: %s: %s\n", path, err);
        return exit_for_rc(rc);
    }
    ctx.img = &image;
    if (verbose) {
        fprintf(stderr, "mb-loader: %s: %s slice, %zu segments, %zu dylibs, entry_kind=%s\n",
                path, image.arch_name, image.nsegs, image.ndylibs,
                image.entry_kind == MB_ENTRY_MAIN ? "LC_MAIN" :
                image.entry_kind == MB_ENTRY_UNIXTHREAD ? "LC_UNIXTHREAD" : "none");
    }
    rc = mb_macho_map(&image, err, sizeof(err));
    if (rc != MB_OK) {
        fprintf(stderr, "mb-loader: %s: %s\n", path, err);
        mb_macho_close(&image);
        return exit_for_rc(rc);
    }
    if (verbose)
        fprintf(stderr, "mb-loader: mapped, entry 0x%llx\n", (unsigned long long)image.entry);

    rc = mb_link_image(&ctx, err, sizeof(err));
    if (rc != MB_OK) {
        fprintf(stderr, "mb-loader: linking %s failed: %s\n", path, err);
        for (size_t i = 0; i < ctx.missing_count; i++)
            fprintf(stderr, "  missing symbol: %s\n", ctx.missing[i]);
        mb_macho_close(&image);
        mb_link_ctx_free(&ctx);
        return exit_for_rc(rc);
    }
    if (verbose)
        fprintf(stderr, "mb-loader: linked (%zu bind, %zu lazy, %zu weak, %zu chained, %zu rebase)\n",
                ctx.bind_count, ctx.lazy_bind_count, ctx.weak_bind_count,
                ctx.chained_fixups_count, ctx.rebase_count);

    /* Optional external ARM64 dylibs from DYLD_LIBRARY_PATH. */
    const char *dlpath = getenv("DYLD_LIBRARY_PATH");
    for (size_t i = 0; i < image.ndylibs; i++) {
        const char *dname = image.dylibs[i].name;
        if (strstr(dname, "libSystem.B.dylib")) continue;
        if (!dlpath) continue;
        char buf[4096];
        const char *base = strrchr(dname, '/');
        snprintf(buf, sizeof(buf), "%s/%s", dlpath, base ? base + 1 : dname);
        if (access(buf, R_OK) != 0) continue;
        char derr[512] = {0};
        mb_image_t *dim = NULL;
        if (mb_link_add_dylib_file(&ctx, buf, &dim, derr, sizeof(derr)) != MB_OK) {
            fprintf(stderr, "mb-loader: warning: dylib %s not loaded: %s\n", buf, derr);
        } else if (verbose) {
            fprintf(stderr, "mb-loader: loaded dylib %s\n", buf);
        }
    }
    if (ctx.missing_count > 0) {
        fprintf(stderr, "mb-loader: unresolved symbols:\n");
        for (size_t i = 0; i < ctx.missing_count; i++)
            fprintf(stderr, "  %s\n", ctx.missing[i]);
        mb_macho_close(&image);
        mb_link_ctx_free(&ctx);
        return exit_for_rc(MB_ERR_SYMBOL);
    }

    if (dry_run) {
        printf("OK: %s maps and links cleanly (entry 0x%llx, %zu segments)\n",
               path, (unsigned long long)image.entry, image.nsegs);
        mb_macho_close(&image);
        mb_link_ctx_free(&ctx);
        return 0;
    }

    rc = mb_objc_bootstrap(&image);
    if (rc != MB_OK) {
        fprintf(stderr, "mb-loader: objc bootstrap failed: %s\n", err);
        mb_macho_close(&image);
        mb_link_ctx_free(&ctx);
        return exit_for_rc(rc);
    }
    if (mb_objc_image_has_classes(&image))
        mb_appkit_objc_bridge_install();
    mb_appkit_set_link_ctx(&ctx);
    mb_dispatch_set_link_ctx(&ctx);
    mb_foundation_io_set_link_ctx(&ctx);

    mb_xpc_set_link_ctx(&ctx);
    mb_shims_init();
    mb_shims_set_args(guest_argc, guest_argv);

    fflush(stdout);
    fflush(stderr);

    int exit_code = 126;
    rc = mb_a64_run(&ctx, guest_argc, guest_argv, environ, verbose, &exit_code, err, sizeof(err));
    mb_xpc_set_link_ctx(NULL);
    mb_appkit_set_link_ctx(NULL);
    mb_foundation_io_set_link_ctx(NULL);
    if (rc != MB_OK) {
        fprintf(stderr, "mb-loader: arm64 engine: %s\n", err);
        mb_macho_close(&image);
        mb_link_ctx_free(&ctx);
        return exit_for_rc(rc);
    }
    if (verbose) fprintf(stderr, "mb-loader: guest exited %d\n", exit_code);
    mb_macho_close(&image);
    mb_link_ctx_free(&ctx);
    return exit_code;
}
