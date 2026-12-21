/*
 * app_bundle.c — .app bundle loader for MacBridge (agent D, T10).
 *
 * Launch sequence (DD4, owner-approved):
 *   1. locate <app>/Contents/Info.plist, parse bplist00 via CFBundleCreate;
 *   2. resolve CFBundleExecutable -> <app>/Contents/MacOS/<name>;
 *   3. open + map the ARM64 main Mach-O;
 *   4. resolve the main image's LC_LOAD_DYLIB entries from Contents/Frameworks
 *      (and @executable_path/@loader_path) BEFORE linking the main image,
 *      because mb_link_lookup_loaded only searches already-loaded dylibs and
 *      mb_link_image fails on unresolved binds;
 *   5. mb_link_image, mb_shims_init/set_args, mb_a64_run;
 *   6. return the guest exit status (0..255) or a negative MB_ERR_* code.
 *
 * Fallback: mb_link_add_dylib_file is used instead of agent B's
 * mb_dyld_dlopen until its contract is merged; the site is a documented
 * fallback for a tree without mb_dyld.h.
 */
#define _GNU_SOURCE
#include "mb_app_bundle.h"

#include "mb_appkit.h"
#include "mb_cf.h"
#include "mb_objc.h"
#include "macho.h"
#include "dyld.h"
#include "shims.h"
#include "arm64.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#if defined(__has_include)
#if __has_include("mb_dyld.h")
#include "mb_dyld.h"
#define MB_HAVE_DYLD_API 1
#endif
#endif
#ifndef MB_HAVE_DYLD_API
#define MB_HAVE_DYLD_API 0
#endif

static char g_err[1024];

/* Combined shim lookup used by this loader: existing libSystem shims first,
 * then the CoreFoundation and AppKit modules. This makes the .app loader
 * work before the coordinator wires mb_cf/mb_appkit into src/shims.c; the
 * production shims.c wiring (registration request) remains the canonical
 * path for direct mb-loader runs. */
static void *app_bundle_lookup(const char *name) {
    void *p = mb_shim_lookup(name);
    if (p) return p;
    p = mb_cf_shim_lookup(name);
    if (p) return p;
    p = mb_appkit_shim_lookup(name);
    if (p) return p;
    p = mb_objc_lookup_symbol(name);
    if (p) return p;
#if MB_HAVE_DYLD_API
    /* Agent B's image graph (dlopen handles + dependencies): the main bind
     * pass resolves imports from dlopen'd Contents/Frameworks images through
     * this lookup, so no image is duplicated into ctx.loaded and B owns the
     * dylib mapping exclusively (single free). */
    p = mb_dyld_lookup_flat(name);
    if (p) return p;
#endif
    return NULL;
}

static void set_err(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_err, sizeof(g_err), fmt, ap);
    va_end(ap);
}

const char *mb_app_bundle_last_error(void) {
    return g_err;
}

int mb_app_bundle_is_app(const char *app_path) {
    if (!app_path || !app_path[0]) return 0;
    size_t n = strlen(app_path);
    while (n > 1 && app_path[n - 1] == '/') n--;
    if (n > 4 && memcmp(app_path + n - 4, ".app", 4) == 0) return 1;
    if (n >= 20 && memcmp(app_path + n - 20, "/Contents/Info.plist", 20) == 0)
        return 1;
    if (n >= 9 && memcmp(app_path + n - 9, "/Contents", 9) == 0) return 1;
    char probe[4096];
    int r = snprintf(probe, sizeof(probe), "%.*s/Contents/Info.plist",
                     (int)n, app_path);
    if (r > 0 && (size_t)r < sizeof(probe) && access(probe, F_OK) == 0)
        return 1;
    return 0;
}

#if !MB_HAVE_DYLD_API
/* Fallback dylib loader used until agent B's mb_dyld.h is merged.
 * mb_link_add_dylib_file -> mb_macho_open -> mb_macho_map currently rejects
 * an image without LC_MAIN/LC_UNIXTHREAD even though it has already mapped
 * the dylib's segments. A real MH_DYLIB has no entry point, so this fallback
 * tolerates that single MB_ERR_ENTRY from map and performs the same
 * registration + own-fixups link as dyld.c. A zero-base dylib is slid to a
 * high free address before mapping (mmap_min_addr). Replaced by agent B's
 * mb_dyld_dlopen after merge, aligned with its published contract
 * (absolute paths, dlclose no-op). */
static int load_dylib_fallback(mb_link_ctx_t *ctx, const char *path) {
    if (ctx->nloaded >= MB_MAX_LOADED_DYLIBS) {
        set_err("too many loaded dylibs (%d max)", MB_MAX_LOADED_DYLIBS);
        return MB_ERR_MAP;
    }
    mb_loaded_dylib_t *slot = &ctx->loaded[ctx->nloaded];
    memset(slot, 0, sizeof(*slot));
    char derr[512] = {0};
    int rc = mb_macho_open(path, &slot->img, derr, sizeof(derr));
    if (rc != MB_OK) {
        set_err("cannot open dylib %s: %s", path, derr[0] ? derr : "open error");
        return rc;
    }
    /* A dylib linked at address 0 cannot be mapped with MAP_FIXED_NOREPLACE
     * (mmap_min_addr). Slide all its segments to a high, free image base
     * before mapping; export-trie lookups use mb_image_base() so they follow
     * the slide. */
    uint64_t base = mb_image_base(&slot->img);
    if (base < 0x10000ULL) {
        uint64_t slide = 0x200000000ULL - base;
        for (size_t si = 0; si < slot->img.nsegs; si++) {
            if (strcmp(slot->img.segs[si].segname, "__PAGEZERO") != 0)
                slot->img.segs[si].vmaddr += slide;
        }
    }
    rc = mb_macho_map(&slot->img, derr, sizeof(derr));
    if (rc != MB_OK) {
        if (slot->img.entry_kind == MB_ENTRY_NONE && rc == MB_ERR_ENTRY) {
            /* Expected for MH_DYLIB: segments are mapped; only the entry
             * check failed. */
            rc = MB_OK;
        } else {
            set_err("cannot map dylib %s: %s", path, derr[0] ? derr : "map error");
            mb_macho_close(&slot->img);
            return rc;
        }
    }
    size_t nlen = strlen(path);
    if (nlen >= sizeof(slot->name)) nlen = sizeof(slot->name) - 1;
    memcpy(slot->name, path, nlen);
    slot->name[nlen] = '\0';
    ctx->nloaded++;
    mb_image_t *saved = ctx->img;
    size_t saved_counts[4] = {
        ctx->bind_count, ctx->lazy_bind_count,
        ctx->weak_bind_count, ctx->chained_fixups_count
    };
    ctx->img = &slot->img;
    rc = mb_link_image(ctx, derr, sizeof(derr));
    ctx->img = saved;
    ctx->bind_count = saved_counts[0];
    ctx->lazy_bind_count = saved_counts[1];
    ctx->weak_bind_count = saved_counts[2];
    ctx->chained_fixups_count = saved_counts[3];
    if (rc != MB_OK) {
        set_err("cannot link dylib %s: %s", path, derr[0] ? derr : "link error");
        ctx->nloaded--;
        mb_macho_close(&slot->img);
        return rc;
    }
    return MB_OK;
}
#endif /* !MB_HAVE_DYLD_API */

static int normalize_app_dir(const char *app_path, char *out, size_t outlen) {
    if (!app_path || !app_path[0]) return -1;
    size_t n = strlen(app_path);
    while (n > 1 && app_path[n - 1] == '/') n--;
    if (n >= 20 && memcmp(app_path + n - 20, "/Contents/Info.plist", 20) == 0)
        n -= 20;
    else if (n >= 9 && memcmp(app_path + n - 9, "/Contents", 9) == 0)
        n -= 9;
    if (n == 0 || n >= outlen) return -1;
    memcpy(out, app_path, n);
    out[n] = '\0';
    return 0;
}

/* Resolve one LC_LOAD_DYLIB name. Returns 1 with a path in out when it should
 * be loaded from the bundle, 0 when it is a system dylib handled by shims,
 * and -1 with an error message for a missing non-system dependency. */
static int resolve_dylib(const char *app_dir, const char *name,
                         char *out, size_t outlen) {
    static const char *skip_system[] = {
        "libSystem.B.dylib", "libSystem.dylib", "/usr/lib/libSystem",
        "/System/Library/", NULL
    };
    if (!name || !name[0]) return 0;
    for (int i = 0; skip_system[i]; i++)
        if (strstr(name, skip_system[i])) return 0;
    if (strstr(name, ".framework/")) return 0; /* system/embedded framework: shims/B */

    const char *rest = NULL;
    if (strncmp(name, "@executable_path/", 17) == 0) {
        rest = name + 17;
        int r = snprintf(out, outlen, "%s/Contents/MacOS/%s", app_dir, rest);
        if (r < 0 || (size_t)r >= outlen) return -1;
    } else if (strncmp(name, "@loader_path/", 13) == 0) {
        rest = name + 13;
        int r = snprintf(out, outlen, "%s/Contents/MacOS/%s", app_dir, rest);
        if (r < 0 || (size_t)r >= outlen) return -1;
    } else {
        const char *base = strrchr(name, '/');
        base = base ? base + 1 : name;
        if (name[0] == '/') {
            if (strncmp(name, "/usr/", 5) == 0 || strncmp(name, "/System/", 8) == 0)
                return 0;
        }
        int r = snprintf(out, outlen, "%s/Contents/Frameworks/%s", app_dir, base);
        if (r < 0 || (size_t)r >= outlen) return -1;
    }
    if (access(out, R_OK) != 0) {
        set_err("required dylib not found: %s (tried %s)", name, out);
        return -1;
    }
    return 1;
}

int mb_app_bundle_launch_ex(const char *app_path, int argc, char **argv,
                            char **envp, int verbose) {
    g_err[0] = '\0';
    char app_dir[4096];
    if (normalize_app_dir(app_path, app_dir, sizeof(app_dir)) != 0) {
        set_err("invalid .app path: %s", app_path ? app_path : "(null)");
        return MB_ERR_FORMAT;
    }

    UInt8 app_path_bytes[4096];
    size_t app_dir_len = strlen(app_dir);
    if (app_dir_len >= sizeof(app_path_bytes)) {
        set_err("app path too long");
        return MB_ERR_FORMAT;
    }
    memcpy(app_path_bytes, app_dir, app_dir_len + 1);
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(
        NULL, app_path_bytes, (CFIndex)app_dir_len, 1);
    if (!url) {
        set_err("cannot create bundle URL for %s: %s", app_dir, mb_cf_last_error());
        return MB_ERR_FORMAT;
    }
    CFBundleRef bundle = CFBundleCreate(NULL, url);
    CFRelease(url);
    if (!bundle) {
        set_err("%s", mb_cf_last_error());
        return MB_ERR_FORMAT;
    }

    CFStringRef exec_name = CFBundleGetExecutableName(bundle);
    if (!exec_name) {
        set_err("Info.plist lacks a string CFBundleExecutable in %s", app_dir);
        CFRelease(bundle);
        return MB_ERR_FORMAT;
    }
    char name[1024];
    if (!CFStringGetCString(exec_name, name, (CFIndex)sizeof(name),
                            kCFStringEncodingUTF8) || !name[0]) {
        set_err("CFBundleExecutable is empty or not valid UTF-8");
        CFRelease(bundle);
        return MB_ERR_FORMAT;
    }
    if (strchr(name, '/') || strchr(name, '\\') || strcmp(name, ".") == 0 ||
        strcmp(name, "..") == 0) {
        set_err("invalid CFBundleExecutable value: %s", name);
        CFRelease(bundle);
        return MB_ERR_FORMAT;
    }
    char exec_path[4200];
    int er = snprintf(exec_path, sizeof(exec_path), "%s/Contents/MacOS/%s",
                      app_dir, name);
    if (er < 0 || (size_t)er >= sizeof(exec_path)) {
        set_err("executable path too long");
        CFRelease(bundle);
        return MB_ERR_FORMAT;
    }
    struct stat st;
    if (stat(exec_path, &st) != 0 || !S_ISREG(st.st_mode) ||
        access(exec_path, X_OK) != 0) {
        set_err("bundle executable is missing or not executable: %s", exec_path);
        CFRelease(bundle);
        return MB_ERR_ENTRY;
    }

    char *default_argv[2];
    default_argv[0] = exec_path;
    default_argv[1] = NULL;
    int g_argc = (argc > 0 && argv) ? argc : 1;
    char **g_argv = (argc > 0 && argv) ? argv : default_argv;
    char **g_envp = envp ? envp : environ;

    mb_image_t image;
    memset(&image, 0, sizeof(image));
    char err[1024] = {0};
    int rc = mb_macho_open(exec_path, &image, err, sizeof(err));
    if (rc != MB_OK) {
        set_err("%s", err[0] ? err : "cannot open bundle executable");
        CFRelease(bundle);
        return rc;
    }
    rc = mb_macho_map(&image, err, sizeof(err));
    if (rc != MB_OK) {
        set_err("%s", err[0] ? err : "cannot map bundle executable");
        mb_macho_close(&image);
        CFRelease(bundle);
        return rc;
    }

    mb_link_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.lookup_shim = app_bundle_lookup;
    ctx.verbose = verbose;
    ctx.img = &image;

    /* Dylibs must be registered before mb_link_image: the main image's
     * binds are resolved against already-loaded dylibs only. */
    for (size_t i = 0; i < image.ndylibs; i++) {
        const char *dname = image.dylibs[i].name;
        char dpath[4200];
        int dr = resolve_dylib(app_dir, dname, dpath, sizeof(dpath));
        if (dr < 0) {
            set_err("%s", g_err);
            mb_link_ctx_free(&ctx);
            mb_macho_close(&image);
            CFRelease(bundle);
            return MB_ERR_SYMBOL;
        }
        if (dr == 0) {
            if (verbose) fprintf(stderr, "mb-app-bundle: %s: system dylib (shims)\n", dname);
            continue;
        }
        char abspath[4096];
        if (!realpath(dpath, abspath)) {
            set_err("cannot resolve dylib path %s: %s", dpath, strerror(errno));
            mb_link_ctx_free(&ctx);
            mb_macho_close(&image);
            CFRelease(bundle);
            return MB_ERR_SYMBOL;
        }
#if MB_HAVE_DYLD_API
        /* Agent B contract: mb_dyld_dlopen takes an absolute path and returns
         * an opaque handle (mb_image_t * / NULL). mb_dyld_dlclose is a
         * documented no-op and the handle stays valid. B owns the image's
         * mapping; the main bind pass resolves its symbols through
         * app_bundle_lookup -> mb_dyld_lookup_flat(), so the image is NOT
         * copied into ctx.loaded (no double free). */
        void *dim = mb_dyld_dlopen(abspath);
        if (!dim) {
            set_err("mb_dyld_dlopen failed for %s", abspath);
            mb_link_ctx_free(&ctx);
            mb_macho_close(&image);
            CFRelease(bundle);
            return MB_ERR_SYMBOL;
        }
#else
        /* Fallback only when mb_dyld.h is absent: map/register the dylib
         * directly from Contents/Frameworks (absolute path), tolerating
         * a true MH_DYLIB (no entry point) and sliding a zero-base image. */
        rc = load_dylib_fallback(&ctx, abspath);
        if (rc != MB_OK) {
            if (!g_err[0])
                set_err("cannot load framework %s: %s", abspath,
                        err[0] ? err : "link error");
            mb_link_ctx_free(&ctx);
            mb_macho_close(&image);
            CFRelease(bundle);
            return rc;
        }
#endif
        if (verbose) fprintf(stderr, "mb-app-bundle: loaded dylib %s\n", abspath);
    }

    rc = mb_link_image(&ctx, err, sizeof(err));
    if (rc != MB_OK || ctx.missing_count > 0) {
        if (ctx.missing_count > 0)
            set_err("unresolved symbols: %s%s", ctx.missing[0],
                    ctx.missing_count > 1 ? " (and more)" : "");
        else
            set_err("%s", err[0] ? err : "cannot link bundle executable");
        mb_link_ctx_free(&ctx);
        mb_macho_close(&image);
        CFRelease(bundle);
        return MB_ERR_SYMBOL;
    }

    if (verbose)
        fprintf(stderr, "mb-app-bundle: %s: linked, entry 0x%llx\n", exec_path,
                (unsigned long long)image.entry);
    mb_cf_bundle_set_main(bundle);
    rc = mb_objc_bootstrap(&image);
    if (rc != MB_OK) {
        set_err("objc bootstrap failed: %s", err[0] ? err : "objc error");
        mb_link_ctx_free(&ctx);
        mb_macho_close(&image);
        CFRelease(bundle);
        return rc;
    }
    if (mb_objc_image_has_classes(&image))
        mb_appkit_objc_bridge_install();
    mb_shims_init();
    mb_shims_set_args(g_argc, g_argv);
    mb_appkit_set_link_ctx(&ctx);

    fflush(stdout);
    fflush(stderr);
    int exit_code = 126;
    rc = mb_a64_run(&ctx, g_argc, g_argv, g_envp, verbose, &exit_code,
                    err, sizeof(err));
    mb_appkit_set_link_ctx(NULL);
    mb_cf_bundle_set_main(NULL);
    mb_link_ctx_free(&ctx);
    mb_macho_close(&image);
    CFRelease(bundle);
    fflush(stdout);
    fflush(stderr);
    if (rc != MB_OK) {
        set_err("%s", err[0] ? err : "ARM64 engine failed");
        return rc;
    }
    return exit_code;
}

int mb_app_bundle_launch(const char *app_path) {
    return mb_app_bundle_launch_ex(app_path, 0, NULL, NULL, 0);
}
