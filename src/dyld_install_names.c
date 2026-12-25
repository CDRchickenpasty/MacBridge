/*
 * dyld_install_names.c — load-time Apple install-name interception (Wave 3).
 *
 * Owned by agent B; included by dyld.c (unity build).
 * DB3.1 A: map at load time to the libSystem shim table or to a standalone
 * replacement dylib under MB_REPLACE_PREFIX / MB_DYLD_MAP. Anything under
 * /usr/lib/ or /System/Library/ that is not one of our replacements is an
 * explicit "not provided" error (DB3.5) naming the quoted path and framework.
 */
#ifndef MB_DYLD_INSTALL_NAMES_C
#define MB_DYLD_INSTALL_NAMES_C

/* Only the unity include from dyld.c has the shared helpers/types above it.
 * Some test builders compile every src C file as its own translation unit
 * (and exclude the other dyld_*.c fragments); keep this file empty there so
 * it neither depends on those helpers nor defines duplicate symbols. */
#ifdef MB_DYLD_UNITY_BUILD

typedef struct {
    const char *apple;       /* canonical Apple install name */
    const char *file;        /* replacement file basename, NULL for a shim */
    mb_dyld_map_kind_t kind;
    const char *framework;   /* framework/library label for diagnostics */
} dyld_known_install_name_t;

static const dyld_known_install_name_t g_dyld_install_names[] = {
    /* libSystem is the host shim table, never a file read. */
    { "/usr/lib/libSystem.B.dylib", NULL, MB_DYLD_MAP_SHIM, "libSystem" },
    { "/usr/lib/libSystem.dylib", NULL, MB_DYLD_MAP_SHIM, "libSystem" },

    /* libobjc.A and the Swift/libclosure/ObjC runtime surface (agent C). */
    { "/usr/lib/libobjc.A.dylib", "libobjc.A.dylib",
      MB_DYLD_MAP_REPLACEMENT, "libobjc" },
    { "/usr/lib/libobjc.dylib", "libobjc.A.dylib",
      MB_DYLD_MAP_REPLACEMENT, "libobjc" },

    /* Foundation (agent C/H classes via the C/D lookup chain). */
    { "/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation",
      "Foundation", MB_DYLD_MAP_REPLACEMENT, "Foundation" },
    { "/System/Library/Frameworks/Foundation.framework/Versions/A/Foundation",
      "Foundation", MB_DYLD_MAP_REPLACEMENT, "Foundation" },
    { "/System/Library/Frameworks/Foundation.framework/Foundation",
      "Foundation", MB_DYLD_MAP_REPLACEMENT, "Foundation" },

    /* AppKit (agent D). */
    { "/System/Library/Frameworks/AppKit.framework/Versions/C/AppKit",
      "AppKit", MB_DYLD_MAP_REPLACEMENT, "AppKit" },
    { "/System/Library/Frameworks/AppKit.framework/Versions/A/AppKit",
      "AppKit", MB_DYLD_MAP_REPLACEMENT, "AppKit" },
    { "/System/Library/Frameworks/AppKit.framework/AppKit",
      "AppKit", MB_DYLD_MAP_REPLACEMENT, "AppKit" },

    /* CoreFoundation / CoreGraphics / CoreText. */
    { "/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation",
      "CoreFoundation", MB_DYLD_MAP_REPLACEMENT, "CoreFoundation" },
    { "/System/Library/Frameworks/CoreFoundation.framework/Versions/C/CoreFoundation",
      "CoreFoundation", MB_DYLD_MAP_REPLACEMENT, "CoreFoundation" },
    { "/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation",
      "CoreFoundation", MB_DYLD_MAP_REPLACEMENT, "CoreFoundation" },
    { "/System/Library/Frameworks/CoreGraphics.framework/Versions/A/CoreGraphics",
      "CoreGraphics", MB_DYLD_MAP_REPLACEMENT, "CoreGraphics" },
    { "/System/Library/Frameworks/CoreGraphics.framework/Versions/C/CoreGraphics",
      "CoreGraphics", MB_DYLD_MAP_REPLACEMENT, "CoreGraphics" },
    { "/System/Library/Frameworks/CoreGraphics.framework/CoreGraphics",
      "CoreGraphics", MB_DYLD_MAP_REPLACEMENT, "CoreGraphics" },
    { "/System/Library/Frameworks/CoreText.framework/Versions/A/CoreText",
      "CoreText", MB_DYLD_MAP_REPLACEMENT, "CoreText" },
    { "/System/Library/Frameworks/CoreText.framework/Versions/C/CoreText",
      "CoreText", MB_DYLD_MAP_REPLACEMENT, "CoreText" },
    { "/System/Library/Frameworks/CoreText.framework/CoreText",
      "CoreText", MB_DYLD_MAP_REPLACEMENT, "CoreText" },

    /* Dispatch (agent E). */
    { "/usr/lib/system/libdispatch.dylib", "libdispatch.dylib",
      MB_DYLD_MAP_REPLACEMENT, "libdispatch" },
    { "/usr/lib/libdispatch.dylib", "libdispatch.dylib",
      MB_DYLD_MAP_REPLACEMENT, "libdispatch" },
    { "/System/Library/Frameworks/Dispatch.framework/Versions/A/Dispatch",
      "libdispatch.dylib", MB_DYLD_MAP_REPLACEMENT, "Dispatch" },
    { "/System/Library/Frameworks/Dispatch.framework/Dispatch",
      "libdispatch.dylib", MB_DYLD_MAP_REPLACEMENT, "Dispatch" },

    /* Wave 4 framework shells (DB4.1 A): apps load and bind; calling any
     * whitelisted entry runs a guest not-implemented stub that prints the
     * framework + symbol and exits 127. Unknown symbols stay unresolved. */
    { "/System/Library/Frameworks/CoreServices.framework/Versions/A/CoreServices",
      "CoreServices", MB_DYLD_MAP_REPLACEMENT, "CoreServices" },
    { "/System/Library/Frameworks/CoreServices.framework/Versions/C/CoreServices",
      "CoreServices", MB_DYLD_MAP_REPLACEMENT, "CoreServices" },
    { "/System/Library/Frameworks/CoreServices.framework/CoreServices",
      "CoreServices", MB_DYLD_MAP_REPLACEMENT, "CoreServices" },
    { "/System/Library/Frameworks/IOKit.framework/Versions/A/IOKit",
      "IOKit", MB_DYLD_MAP_REPLACEMENT, "IOKit" },
    { "/System/Library/Frameworks/IOKit.framework/Versions/C/IOKit",
      "IOKit", MB_DYLD_MAP_REPLACEMENT, "IOKit" },
    { "/System/Library/Frameworks/IOKit.framework/IOKit",
      "IOKit", MB_DYLD_MAP_REPLACEMENT, "IOKit" },
    { "/System/Library/Frameworks/QuartzCore.framework/Versions/A/QuartzCore",
      "QuartzCore", MB_DYLD_MAP_REPLACEMENT, "QuartzCore" },
    { "/System/Library/Frameworks/QuartzCore.framework/Versions/C/QuartzCore",
      "QuartzCore", MB_DYLD_MAP_REPLACEMENT, "QuartzCore" },
    { "/System/Library/Frameworks/QuartzCore.framework/QuartzCore",
      "QuartzCore", MB_DYLD_MAP_REPLACEMENT, "QuartzCore" },
    { "/System/Library/Frameworks/Metal.framework/Versions/A/Metal",
      "Metal", MB_DYLD_MAP_REPLACEMENT, "Metal" },
    { "/System/Library/Frameworks/Metal.framework/Versions/C/Metal",
      "Metal", MB_DYLD_MAP_REPLACEMENT, "Metal" },
    { "/System/Library/Frameworks/Metal.framework/Metal",
      "Metal", MB_DYLD_MAP_REPLACEMENT, "Metal" },
    { "/System/Library/Frameworks/CoreAnimation.framework/Versions/A/CoreAnimation",
      "CoreAnimation", MB_DYLD_MAP_REPLACEMENT, "CoreAnimation" },
    { "/System/Library/Frameworks/CoreAnimation.framework/Versions/C/CoreAnimation",
      "CoreAnimation", MB_DYLD_MAP_REPLACEMENT, "CoreAnimation" },
    { "/System/Library/Frameworks/CoreAnimation.framework/CoreAnimation",
      "CoreAnimation", MB_DYLD_MAP_REPLACEMENT, "CoreAnimation" },
    { "/System/Library/Frameworks/AVFoundation.framework/Versions/A/AVFoundation",
      "AVFoundation", MB_DYLD_MAP_REPLACEMENT, "AVFoundation" },
    { "/System/Library/Frameworks/AVFoundation.framework/Versions/C/AVFoundation",
      "AVFoundation", MB_DYLD_MAP_REPLACEMENT, "AVFoundation" },
    { "/System/Library/Frameworks/AVFoundation.framework/AVFoundation",
      "AVFoundation", MB_DYLD_MAP_REPLACEMENT, "AVFoundation" },
    { "/System/Library/Frameworks/CoreData.framework/Versions/A/CoreData",
      "CoreData", MB_DYLD_MAP_REPLACEMENT, "CoreData" },
    { "/System/Library/Frameworks/CoreData.framework/Versions/C/CoreData",
      "CoreData", MB_DYLD_MAP_REPLACEMENT, "CoreData" },
    { "/System/Library/Frameworks/CoreData.framework/CoreData",
      "CoreData", MB_DYLD_MAP_REPLACEMENT, "CoreData" },
    { "/System/Library/Frameworks/WebKit.framework/Versions/A/WebKit",
      "WebKit", MB_DYLD_MAP_REPLACEMENT, "WebKit" },
    { "/System/Library/Frameworks/WebKit.framework/Versions/C/WebKit",
      "WebKit", MB_DYLD_MAP_REPLACEMENT, "WebKit" },
    { "/System/Library/Frameworks/WebKit.framework/WebKit",
      "WebKit", MB_DYLD_MAP_REPLACEMENT, "WebKit" },

    /* Security: replacement exists as a thin shell; no Security symbols are
     * implemented in this wave (documented known gap). */
    { "/System/Library/Frameworks/Security.framework/Versions/A/Security",
      "Security", MB_DYLD_MAP_REPLACEMENT, "Security" },
    { "/System/Library/Frameworks/Security.framework/Versions/C/Security",
      "Security", MB_DYLD_MAP_REPLACEMENT, "Security" },
    { "/System/Library/Frameworks/Security.framework/Security",
      "Security", MB_DYLD_MAP_REPLACEMENT, "Security" },
};

static char g_dyld_map_requested[1024];
static char g_dyld_map_name[4096];
static char g_dyld_map_replacement[4096];
static char g_dyld_map_framework[256];

static int dyld_install_name_is_apple_path(const char *p) {
    if (!p) return 0;
    if (strncmp(p, "/usr/lib/", 9) == 0) return 1;
    if (strncmp(p, "/System/Library/", 16) == 0) return 1;
    return 0;
}

/* Extract a readable framework/library label for an Apple path. */
static void dyld_install_name_framework(const char *path, char *out,
                                          size_t outn) {
    if (!out || !outn) return;
    out[0] = 0;
    if (!path) return;
    const char *fw = strstr(path, ".framework/");
    if (fw) {
        const char *start = fw;
        while (start > path && start[-1] != '/') start--;
        size_t n = (size_t)(fw - start);
        if (n >= outn) n = outn - 1;
        memcpy(out, start, n);
        out[n] = 0;
        return;
    }
    const char *slash = strrchr(path, '/');
    const char *base = slash ? slash + 1 : path;
    if (!base[0]) { dyld_cpy(out, outn, path); return; }
    const char *dot = strchr(base, '.');
    size_t n = dot ? (size_t)(dot - base) : strlen(base);
    if (n >= outn) n = outn - 1;
    memcpy(out, base, n);
    out[n] = 0;
}

/* Join prefix + "/" + file into out. */
static void dyld_join_file(char *out, size_t outn, const char *prefix,
                             const char *file) {
    if (!out || !outn) return;
    out[0] = 0;
    if (!prefix) prefix = "";
    if (!file) file = "";
    size_t pl = strlen(prefix);
    while (pl > 1 && prefix[pl - 1] == '/') pl--;
    if (pl >= outn) pl = outn - 1;
    memcpy(out, prefix, pl);
    if (pl && out[pl - 1] != '/') out[pl++] = '/';
    dyld_cpy(out + pl, outn - pl, file);
}

/* Find the replacement file for basename `file`. Returns 1 and fills
 * `out` when the file exists; otherwise fills `out` with the first
 * candidate prefix and returns 0. */
static int dyld_install_name_locate(const char *file, char *out,
                                      size_t outn) {
    if (!out || !outn) return 0;
    out[0] = 0;
    if (!file) return 0;
    const char *env = getenv("MB_REPLACE_PREFIX");
    if (!env || !env[0]) env = getenv("MB_REPLACEMENTS_DIR");
    if (env && env[0]) {
        dyld_join_file(out, outn, env, file);
        return dyld_exists(out);
    }
    char candidates[4][PATH_MAX + 64];
    size_t ncand = 0;
    char exe[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (n > 0) {
        exe[n] = 0;
        char *slash = strrchr(exe, '/');
        if (slash) *slash = 0; else dyld_cpy(exe, sizeof(exe), ".");
        char one[PATH_MAX + 64];
        dyld_join_file(one, sizeof(one), exe, "replacements");
        if (ncand < 4) dyld_cpy(candidates[ncand++], sizeof(candidates[0]), one);
        dyld_join_file(one, sizeof(one), exe, "../share/macbridge/replacements");
        if (ncand < 4) dyld_cpy(candidates[ncand++], sizeof(candidates[0]), one);
    }
    const char *home = getenv("HOME");
    if (home && home[0]) {
        char one[PATH_MAX + 64];
        dyld_join_file(one, sizeof(one), home, ".local/share/macbridge/replacements");
        if (ncand < 4) dyld_cpy(candidates[ncand++], sizeof(candidates[0]), one);
    }
    if (ncand < 4) dyld_cpy(candidates[ncand++], sizeof(candidates[0]),
                           "/usr/local/share/macbridge/replacements");
    if (ncand < 4) dyld_cpy(candidates[ncand++], sizeof(candidates[0]),
                           "/usr/local/lib/macbridge/replacements");
    for (size_t i = 0; i < ncand; i++) {
        char cand[4096];
        dyld_join_file(cand, sizeof(cand), candidates[i], file);
        if (i == 0) dyld_cpy(out, outn, cand);
        if (dyld_exists(cand)) {
            dyld_cpy(out, outn, cand);
            return 1;
        }
    }
    if (ncand == 0) dyld_join_file(out, outn, "/usr/local/share/macbridge/replacements", file);
    return 0;
}

/* Parse MB_DYLD_MAP="apple=path;apple=shim;apple=missing". */
static int dyld_install_name_override(const char *requested,
                                        const char *canonical,
                                        mb_dyld_install_name_map_t *m) {
    const char *env = getenv("MB_DYLD_MAP");
    if (!env || !env[0]) return 0;
    const char *p = env;
    while (*p) {
        const char *end = strchr(p, ';');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        char entry[1024];
        if (len >= sizeof(entry)) len = sizeof(entry) - 1;
        memcpy(entry, p, len);
        entry[len] = 0;
        char *eq = strchr(entry, '=');
        if (eq) {
            *eq++ = 0;
            char *key = entry;
            while (*key == ' ' || *key == '\t') key++;
            size_t kl = strlen(key);
            while (kl && (key[kl - 1] == ' ' || key[kl - 1] == '\t')) key[--kl] = 0;
            char *val = eq;
            while (*val == ' ' || *val == '\t') val++;
            size_t vl = strlen(val);
            while (vl && (val[vl - 1] == ' ' || val[vl - 1] == '\t')) val[--vl] = 0;
            if (kl && (strcmp(key, requested) == 0 ||
                       (canonical && strcmp(key, canonical) == 0))) {
                if (strcmp(val, "shim") == 0) {
                    m->kind = MB_DYLD_MAP_SHIM;
                    dyld_cpy(g_dyld_map_name, sizeof(g_dyld_map_name),
                             "libSystem.B.dylib");
                    m->name = g_dyld_map_name;
                    dyld_cpy(g_dyld_map_framework, sizeof(g_dyld_map_framework),
                             "libSystem");
                    m->framework = g_dyld_map_framework;
                    return 1;
                }
                if (strcmp(val, "missing") == 0) {
                    m->kind = MB_DYLD_MAP_MISSING;
                    m->name = NULL;
                    return 1;
                }
                m->kind = MB_DYLD_MAP_REPLACEMENT;
                dyld_cpy(g_dyld_map_replacement, sizeof(g_dyld_map_replacement),
                         val);
                dyld_cpy(g_dyld_map_name, sizeof(g_dyld_map_name), val);
                m->name = g_dyld_map_name;
                m->replacement = g_dyld_map_replacement;
                if (canonical)
                    dyld_cpy(g_dyld_map_framework, sizeof(g_dyld_map_framework),
                             canonical);
                return 1;
            }
        }
        if (!end) break;
        p = end + 1;
    }
    return 0;
}

mb_dyld_install_name_map_t mb_dyld_install_name_map(const char *install_name) {
    mb_dyld_install_name_map_t m;
    memset(&m, 0, sizeof(m));
    m.kind = MB_DYLD_MAP_NONE;
    if (!install_name || !install_name[0]) return m;
    dyld_cpy(g_dyld_map_requested, sizeof(g_dyld_map_requested), install_name);
    m.requested = g_dyld_map_requested;
    g_dyld_map_name[0] = 0;
    g_dyld_map_replacement[0] = 0;
    g_dyld_map_framework[0] = 0;

    /* MB_DYLD_MAP overrides the built-in table and prefix. */
    if (dyld_install_name_override(install_name, NULL, &m)) return m;

    /* Exact built-in table lookup (path or bare basename). */
    const dyld_known_install_name_t *hit = NULL;
    const char *slash = strrchr(install_name, '/');
    const char *base = slash ? slash + 1 : install_name;
    for (size_t i = 0; i < sizeof(g_dyld_install_names) /
                            sizeof(g_dyld_install_names[0]); i++) {
        const dyld_known_install_name_t *k = &g_dyld_install_names[i];
        if (strcmp(k->apple, install_name) == 0) { hit = k; break; }
        if (!slash) {
            const char *kbase = strrchr(k->apple, '/');
            kbase = kbase ? kbase + 1 : k->apple;
            if (strcmp(kbase, base) == 0 ||
                (k->file && strcmp(k->file, base) == 0)) { hit = k; break; }
        }
    }
    if (hit) {
        /* Also apply an override keyed by the canonical name. */
        if (dyld_install_name_override(install_name, hit->apple, &m)) return m;
        dyld_cpy(g_dyld_map_framework, sizeof(g_dyld_map_framework),
                 hit->framework ? hit->framework : "");
        m.framework = g_dyld_map_framework[0] ? g_dyld_map_framework : NULL;
        if (hit->kind == MB_DYLD_MAP_SHIM) {
            m.kind = MB_DYLD_MAP_SHIM;
            dyld_cpy(g_dyld_map_name, sizeof(g_dyld_map_name),
                     "libSystem.B.dylib");
            if (strstr(install_name, "libSystem.dylib"))
                dyld_cpy(g_dyld_map_name, sizeof(g_dyld_map_name),
                         "libSystem.dylib");
            m.name = g_dyld_map_name;
            return m;
        }
        int present = dyld_install_name_locate(hit->file,
                                                 g_dyld_map_replacement,
                                                 sizeof(g_dyld_map_replacement));
        m.replacement = g_dyld_map_replacement;
        if (present) {
            m.kind = MB_DYLD_MAP_REPLACEMENT;
            dyld_cpy(g_dyld_map_name, sizeof(g_dyld_map_name),
                     g_dyld_map_replacement);
            m.name = g_dyld_map_name;
        } else {
            m.kind = MB_DYLD_MAP_MISSING;
            dyld_cpy(g_dyld_map_name, sizeof(g_dyld_map_name),
                     m.framework ? m.framework : hit->framework);
            m.name = g_dyld_map_name;
        }
        return m;
    }

    /* Historical libSystem matching: any path containing libSystem[.B].dylib
     * stays on the shim table (test fixtures use /usr/lib/libSystem.B.dylib). */
    if (strstr(install_name, "libSystem.B.dylib") ||
        strstr(install_name, "libSystem.dylib")) {
        m.kind = MB_DYLD_MAP_SHIM;
        dyld_cpy(g_dyld_map_name, sizeof(g_dyld_map_name),
                 "libSystem.B.dylib");
        dyld_cpy(g_dyld_map_framework, sizeof(g_dyld_map_framework),
                 "libSystem");
        m.name = g_dyld_map_name;
        m.framework = g_dyld_map_framework;
        return m;
    }

    /* Any other Apple system path is shared-cache-only in this wave. */
    if (dyld_install_name_is_apple_path(install_name)) {
        dyld_install_name_framework(install_name, g_dyld_map_framework,
                                     sizeof(g_dyld_map_framework));
        dyld_cpy(g_dyld_map_name, sizeof(g_dyld_map_name),
                 g_dyld_map_framework);
        m.kind = MB_DYLD_MAP_MISSING;
        m.name = g_dyld_map_name;
        m.framework = g_dyld_map_framework;
        return m;
    }
    return m;
}

#endif /* MB_DYLD_UNITY_BUILD */

#endif /* MB_DYLD_INSTALL_NAMES_C */
