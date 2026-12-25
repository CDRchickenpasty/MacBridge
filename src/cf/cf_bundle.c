/*
 * cf_bundle.c — CFBundle over a binary or caller-supplied Info.plist.
 *
 * Agent D (T4/Wave 4). CFBundleCreate reads <bundle>/Contents/Info.plist as
 * bplist00 and retains the root dictionary; the .app loader parses XML
 * Info.plist through agent H's NSPropertyListSerialization and builds the
 * same CFBundle object with mb_cf_bundle_create_with_info. Both expose
 * CFBundleExecutable / identifier / info lookups. The main bundle is
 * registered by mb_app_bundle_launch via mb_cf_bundle_set_main.
 */
#define _GNU_SOURCE
#define MB_CF_IMPL
#include "../mb_cf.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MB_INFO_PLIST_MAX (16U * 1024U * 1024U)

static CFBundleRef g_main_bundle;

static CFBundleRef bundle_alloc_from_url(CFURLRef bundleURL, const void *info,
                                         const char *caller) {
    UInt8 pathbuf[4096];
    if (!CFURLGetFileSystemRepresentation(bundleURL, 1, pathbuf,
                                          (CFIndex)sizeof(pathbuf))) {
        mb_cf_set_error("%s: invalid bundle URL", caller);
        return NULL;
    }
    size_t path_len = strlen((const char *)pathbuf);
    while (path_len > 1 && pathbuf[path_len - 1] == '/') path_len--;
    struct __CFBundle *b = (struct __CFBundle *)mb_cf_alloc(MB_CF_KIND_BUNDLE,
                                                            sizeof(*b));
    if (!b) {
        mb_cf_set_error("%s: out of memory", caller);
        return NULL;
    }
    b->path = (char *)malloc(path_len + 1);
    if (!b->path) {
        free(b);
        mb_cf_set_error("%s: out of memory", caller);
        return NULL;
    }
    memcpy(b->path, pathbuf, path_len);
    b->path[path_len] = '\0';
    b->info = CFRetain(info); /* +1 retained by the bundle */
    b->executable = NULL;
    return b;
}

void mb_cf_bundle_set_main(CFBundleRef bundle) {
    struct __CFBundle *b = (struct __CFBundle *)(uintptr_t)bundle;
    if (b && CFGetTypeID(bundle) != CFBundleGetTypeID()) b = NULL;
    if (b == (struct __CFBundle *)(uintptr_t)g_main_bundle) return;
    CFBundleRef old = g_main_bundle;
    if (b) CFRetain(b);
    g_main_bundle = b;
    if (old) CFRelease(old);
}

CFBundleRef CFBundleGetMainBundle(void) {
    return g_main_bundle;
}

CFBundleRef CFBundleCreate(CFAllocatorRef allocator, CFURLRef bundleURL) {
    (void)allocator;
    UInt8 pathbuf[4096];
    if (!CFURLGetFileSystemRepresentation(bundleURL, 1, pathbuf, (CFIndex)sizeof(pathbuf))) {
        mb_cf_set_error("CFBundleCreate: invalid bundle URL");
        return NULL;
    }
    size_t path_len = strlen((const char *)pathbuf);
    while (path_len > 1 && pathbuf[path_len - 1] == '/') path_len--;
    const char *suffix = "/Contents/Info.plist";
    size_t suffix_len = strlen(suffix);
    if (path_len + suffix_len + 1 > sizeof(pathbuf)) {
        mb_cf_set_error("CFBundleCreate: bundle path too long");
        return NULL;
    }
    char info_path[4200];
    memcpy(info_path, pathbuf, path_len);
    memcpy(info_path + path_len, suffix, suffix_len + 1);

    FILE *f = fopen(info_path, "rb");
    if (!f) {
        mb_cf_set_error("CFBundleCreate: cannot open %s", info_path);
        return NULL;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        mb_cf_set_error("CFBundleCreate: cannot size %s", info_path);
        return NULL;
    }
    long sz = ftell(f);
    if (sz < 0 || (unsigned long)sz > MB_INFO_PLIST_MAX) {
        fclose(f);
        mb_cf_set_error("CFBundleCreate: %s is %ld bytes (limit %u)",
                        info_path, sz, (unsigned)MB_INFO_PLIST_MAX);
        return NULL;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        mb_cf_set_error("CFBundleCreate: cannot rewind %s", info_path);
        return NULL;
    }
    size_t size = (size_t)sz;
    uint8_t *bytes = (uint8_t *)malloc(size ? size : 1);
    if (!bytes) {
        fclose(f);
        mb_cf_set_error("out of memory");
        return NULL;
    }
    if (size && fread(bytes, 1, size, f) != size) {
        fclose(f);
        free(bytes);
        mb_cf_set_error("CFBundleCreate: short read from %s", info_path);
        return NULL;
    }
    fclose(f);

    char perr[256] = {0};
    CFTypeRef root = mb_cf_bplist_parse(bytes, size, perr, sizeof(perr));
    free(bytes);
    if (!root) {
        mb_cf_set_error("CFBundleCreate: %s: %s", info_path,
                        perr[0] ? perr : "invalid Info.plist");
        return NULL;
    }
    if (CFGetTypeID(root) != CFDictionaryGetTypeID()) {
        CFRelease(root);
        mb_cf_set_error("CFBundleCreate: %s root is not a dictionary", info_path);
        return NULL;
    }
    CFBundleRef bundle = bundle_alloc_from_url(bundleURL, root,
                                               "CFBundleCreate");
    CFRelease(root);
    return bundle;
}

CFBundleRef mb_cf_bundle_create_with_info(CFAllocatorRef allocator,
                                          CFURLRef bundleURL,
                                          CFDictionaryRef info) {
    (void)allocator;
    if (!bundleURL) {
        mb_cf_set_error("mb_cf_bundle_create_with_info: invalid bundle URL");
        return NULL;
    }
    if (!info || CFGetTypeID(info) != CFDictionaryGetTypeID()) {
        mb_cf_set_error("mb_cf_bundle_create_with_info: Info.plist is not a "
                        "CFDictionary");
        return NULL;
    }
    return bundle_alloc_from_url(bundleURL, info,
                                 "mb_cf_bundle_create_with_info");
}

CFStringRef CFBundleGetExecutableName(CFBundleRef bundle) {
    struct __CFBundle *b = (struct __CFBundle *)(uintptr_t)bundle;
    if (!b || CFGetTypeID(bundle) != CFBundleGetTypeID()) return NULL;
    if (b->executable) return b->executable;
    CFStringRef key = CFStringCreateWithCString(NULL, "CFBundleExecutable",
                                                 kCFStringEncodingUTF8);
    if (!key) return NULL;
    const void *v = CFDictionaryGetValue((CFDictionaryRef)b->info, key);
    CFRelease(key);
    if (!v || CFGetTypeID(v) != CFStringGetTypeID()) return NULL;
    b->executable = (CFStringRef)v;
    return b->executable;
}

CFStringRef CFBundleGetValueForInfoDictionaryKey(CFBundleRef bundle,
                                                  CFStringRef key) {
    struct __CFBundle *b = (struct __CFBundle *)(uintptr_t)bundle;
    if (!b || CFGetTypeID(bundle) != CFBundleGetTypeID()) return NULL;
    const void *v = CFDictionaryGetValue((CFDictionaryRef)b->info, key);
    return (CFStringRef)v; /* borrowed; may be any CF type, like Apple */
}

CFStringRef CFBundleGetIdentifier(CFBundleRef bundle) {
    struct __CFBundle *b = (struct __CFBundle *)(uintptr_t)bundle;
    if (!b || CFGetTypeID(bundle) != CFBundleGetTypeID()) return NULL;
    CFStringRef key = CFStringCreateWithCString(NULL, "CFBundleIdentifier",
                                                kCFStringEncodingUTF8);
    if (!key) return NULL;
    const void *v = CFDictionaryGetValue((CFDictionaryRef)b->info, key);
    CFRelease(key);
    if (!v || CFGetTypeID(v) != CFStringGetTypeID()) return NULL;
    return (CFStringRef)v;
}

CFTypeID CFBundleGetTypeID(void) { return MB_CF_KIND_BUNDLE; }

void mb_cf_bundle_free(struct __CFBundle *b) {
    if (!b) return;
    if (b->info) CFRelease((CFTypeRef)b->info);
    free(b->path);
    free(b);
}
