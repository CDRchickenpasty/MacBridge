/*
 * ns_nib_loader.c — Wave 3 nib loader (DD3.1 a).
 *
 * The loader is guarded by mb_appkit_nib_available(): on main 054dec2 agent
 * H has not published NSKeyedUnarchiver or mb_fio_keyed_unarchive_top yet,
 * so availability is 0 and the nib tests are attributed to H.  When H's
 * symbol is linked (feat/agent-h-wave-3), D calls it with this contract:
 *
 *   void *mb_fio_keyed_unarchive_top(const uint8_t *bytes, size_t len,
 *                                    const char *root_key, char *err,
 *                                    size_t errlen);
 *
 * It returns a Foundation graph (NSArray/NSDictionary via the $top object
 * with a dictionary fallback for unknown $classname entries) or NULL with a
 * NUL-terminated message in err.  D never parses $objects a second time.
 *
 * Compiled by ns_appkit_classes.c through the MB_WAVE3_UNITY include; a
 * standalone wildcard build sees an empty translation unit.
 */
#ifdef MB_WAVE3_UNITY
#define _GNU_SOURCE
#include "ns_appkit_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../mb_appkit.h"
#include "../mb_cf.h"

/* H Wave 3 contract.  Weak so D builds and passes its tests before H lands. */
extern void *mb_fio_keyed_unarchive_top(const uint8_t *bytes, size_t len,
                                       const char *root_key, char *err,
                                       size_t errlen) __attribute__((weak));

int mb_nib_load_available_internal(void) {
    return mb_fio_keyed_unarchive_top != NULL;
}

int mb_appkit_nib_available(void) {
    return mb_nib_load_available_internal();
}

static uint8_t *read_nib_file(const char *path, size_t *len_out) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long n = ftell(f);
    if (n < 0 || n > 64 * 1024 * 1024) { fclose(f); return NULL; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    uint8_t *buf = (uint8_t *)malloc((size_t)n ? (size_t)n : 1);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)n, f);
    fclose(f);
    if (got != (size_t)n) { free(buf); return NULL; }
    *len_out = got;
    return buf;
}

static void *load_file(const char *path, void *owner, const char *what) {
    (void)owner;
    if (!path || !path[0]) {
        mb_cf_set_error("nib loader: empty %s path", what);
        return NULL;
    }
    if (!mb_appkit_nib_available()) {
        mb_cf_set_error("nib loader: H NSKeyedUnarchiver "
                        "mb_fio_keyed_unarchive_top unavailable");
        mb_appkit_trace("nib %s \"%s\" attributed to H (NSKeyedUnarchiver "
                        "not linked)", what, path);
        return NULL;
    }
    size_t len = 0;
    uint8_t *bytes = read_nib_file(path, &len);
    if (!bytes) {
        mb_cf_set_error("nib loader: cannot read %s \"%s\"", what, path);
        return NULL;
    }
    char err[256] = {0};
    void *top = mb_fio_keyed_unarchive_top(bytes, len, NULL, err, sizeof(err));
    free(bytes);
    if (!top) {
        mb_cf_set_error("nib loader: %s \"%s\": %s", what, path,
                        err[0] ? err : "unarchive failed");
        return NULL;
    }
    mb_appkit_trace("nib %s \"%s\" loaded (H keyed archive, top=%p)",
                    what, path, top);
    return top;
}

void *mb_nib_load_path(const char *path, void *owner) {
    return load_file(path, owner, "path");
}

void *mb_nib_load_named(const char *nib_name, void *owner) {
    if (!nib_name || !nib_name[0]) {
        mb_cf_set_error("nib loader: empty nib name");
        return NULL;
    }
    if (!mb_appkit_nib_available()) {
        mb_cf_set_error("nib loader: H NSKeyedUnarchiver "
                        "mb_fio_keyed_unarchive_top unavailable");
        mb_appkit_trace("nib named \"%s\" attributed to H "
                        "(NSKeyedUnarchiver not linked)", nib_name);
        return NULL;
    }
    char path[1024];
    if (strchr(nib_name, '/')) {
        snprintf(path, sizeof(path), "%s", nib_name);
        return load_file(path, owner, "named");
    }
    snprintf(path, sizeof(path), "%s.nib", nib_name);
    void *top = load_file(path, owner, "named");
    if (top) return top;
    const char *bundle = getenv("MB_BUNDLE_PATH");
    if (bundle && bundle[0]) {
        snprintf(path, sizeof(path), "%s/Contents/Resources/%s.nib",
                 bundle, nib_name);
        top = load_file(path, owner, "named");
        if (top) return top;
    }
    snprintf(path, sizeof(path), "Contents/Resources/%s.nib", nib_name);
    return load_file(path, owner, "named");
}
#endif /* MB_WAVE3_UNITY */
