/*
 * ns_locale.c — NSLocale with a small built-in locale table (agent H,
 * Wave 3; DH3.2).  Supported identifiers: en_US, en_US_POSIX, en_GB,
 * de_DE, fr_FR.  Unknown identifiers keep their identifier and language/
 * country split; their symbols fall back to en_US_POSIX (documented).
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "../objc_internal.h"
#define MB_FOUNDATION_IO_IMPL
#include "../mb_foundation_io.h"

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5
#define UNUSED6 (void)sel; (void)a2; (void)a3; (void)a4; (void)a5

#define LOC_MAX_ID 127

typedef struct {
    mb_class_t *isa;
    char *identifier;
} loc_obj_t;

static mb_class_t *g_locale_cls;

typedef struct {
    const char *identifier;
    const char *language;
    const char *country;
    const char *decimal;
    const char *grouping;
    const char *currency;
    const char *code;
} loc_entry_t;

static const loc_entry_t g_locales[] = {
    { "en_US", "en", "US", ".", ",", "$", "USD" },
    { "en_US_POSIX", "en", "US", ".", ",", "$", "USD" },
    { "en_GB", "en", "GB", ".", ",", "\xC2\xA3", "GBP" },
    { "de_DE", "de", "DE", ",", ".", "\xE2\x82\xAC", "EUR" },
    { "fr_FR", "fr", "FR", ",", ",", "\xE2\x82\xAC", "EUR" }
};

static mb_class_t *loc_cls(void) {
    if (!g_locale_cls) mb_h_io_register_locale();
    return g_locale_cls;
}

static const loc_entry_t *loc_find(const char *id) {
    if (!id) return NULL;
    for (size_t i = 0; i < sizeof(g_locales) / sizeof(g_locales[0]); i++)
        if (strcmp(g_locales[i].identifier, id) == 0) return &g_locales[i];
    return NULL;
}

static int loc_valid_id(const char *id) {
    if (!id || !*id) return 0;
    size_t n = strlen(id);
    if (n > LOC_MAX_ID) return 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)id[i];
        if (c <= 0x20 || c >= 0x7F) return 0;
    }
    return 1;
}

void *mb_h_io_locale_with_identifier(const char *identifier) {
    if (!loc_valid_id(identifier)) return NULL;
    mb_class_t *cls = loc_cls();
    if (!cls) return NULL;
    void *obj = mb_objc_alloc_raw(cls, 0);
    if (!obj) return NULL;
    size_t n = strlen(identifier);
    char *g = (char *)mb_objc_guest_alloc(n + 1);
    if (!g) { objc_release(obj); return NULL; }
    memcpy(g, identifier, n + 1);
    ((loc_obj_t *)obj)->identifier = g;
    return objc_autorelease(obj);
}

const char *mb_h_io_locale_decimal_separator(void *locale) {
    if (!locale || object_getClass(locale) != (void *)loc_cls())
        return ".";
    const loc_entry_t *e = loc_find(((loc_obj_t *)locale)->identifier);
    return e ? e->decimal : ".";
}

const char *mb_h_io_locale_grouping_separator(void *locale) {
    if (!locale || object_getClass(locale) != (void *)loc_cls())
        return ",";
    const loc_entry_t *e = loc_find(((loc_obj_t *)locale)->identifier);
    return e ? e->grouping : ",";
}

static u64 loc_class_current(ARGS6) {
    (void)self; (void)sel; (void)a3; (void)a4; (void)a5;
    (void)a2;
    const char *env = getenv("LC_ALL");
    if (!env || !*env) env = getenv("LC_NUMERIC");
    if (!env || !*env) env = getenv("LANG");
    char id[LOC_MAX_ID + 1];
    snprintf(id, sizeof(id), "en_US_POSIX");
    if (env && *env) {
        size_t n = 0;
        while (env[n] && env[n] != '.' && env[n] != '@' &&
               env[n] != ':' && n < LOC_MAX_ID) {
            char c = env[n];
            if (c == '-') c = '_';
            id[n] = c;
            n++;
        }
        id[n] = 0;
        if (strcmp(id, "C") == 0 || strcmp(id, "POSIX") == 0 ||
            strcmp(id, "C_UTF_8") == 0 || strcmp(id, "C_utf_8") == 0)
            snprintf(id, sizeof(id), "en_US_POSIX");
    }
    void *o = mb_h_io_locale_with_identifier(id);
    return o ? U(o) : U(mb_h_io_locale_with_identifier("en_US_POSIX"));
}

static u64 loc_class_with_id(ARGS6) {
    (void)self; (void)sel; (void)a4; (void)a5;
    if (!a2 || !mb_nsstring_is_obj(P(a2))) return 0;
    size_t len = 0;
    const char *s = mb_h_io_nsstring_cstr(P(a2), &len);
    if (!s || len > LOC_MAX_ID) return 0;
    char id[LOC_MAX_ID + 1];
    memcpy(id, s, len);
    id[len] = 0;
    for (size_t i = 0; i < len; i++)
        if (id[i] == '-') id[i] = '_';
    void *o = mb_h_io_locale_with_identifier(id);
    return o ? U(o) : 0;
}

static u64 loc_identifier(ARGS6) {
    UNUSED6;
    if (object_getClass(P(self)) != (void *)loc_cls()) return 0;
    const char *id = ((loc_obj_t *)P(self))->identifier;
    return id ? U(mb_h_io_string(id)) : 0;
}

static u64 loc_object_for_key(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    if (object_getClass(P(self)) != (void *)loc_cls()) return 0;
    if (!a2 || !mb_nsstring_is_obj(P(a2))) return 0;
    size_t klen = 0;
    const char *key = mb_h_io_nsstring_cstr(P(a2), &klen);
    if (!key) return 0;
    const char *id = ((loc_obj_t *)P(self))->identifier;
    const loc_entry_t *e = loc_find(id);
    const char *val = NULL;
    if (strcmp(key, MBFIO_LOCALE_IDENTIFIER) == 0) {
        return U(mb_h_io_string(id ? id : ""));
    }
    if (strcmp(key, MBFIO_LOCALE_LANGUAGE_CODE) == 0) {
        if (e) val = e->language;
        else {
            const char *u = strchr(id ? id : "", '_');
            static char lang[LOC_MAX_ID + 1];
            size_t n = u ? (size_t)(u - id) : strlen(id ? id : "");
            if (n > LOC_MAX_ID) n = LOC_MAX_ID;
            memcpy(lang, id ? id : "", n);
            lang[n] = 0;
            return U(mb_h_io_string(lang));
        }
    } else if (strcmp(key, MBFIO_LOCALE_COUNTRY_CODE) == 0) {
        if (e) val = e->country;
        else {
            const char *u = strchr(id ? id : "", '_');
            return u ? U(mb_h_io_string(u + 1)) : 0;
        }
    } else if (strcmp(key, MBFIO_LOCALE_DECIMAL_SEPARATOR) == 0) {
        val = e ? e->decimal : ".";
    } else if (strcmp(key, MBFIO_LOCALE_GROUPING_SEPARATOR) == 0) {
        val = e ? e->grouping : ",";
    } else if (strcmp(key, MBFIO_LOCALE_CURRENCY_SYMBOL) == 0) {
        val = e ? e->currency : "$";
    } else if (strcmp(key, MBFIO_LOCALE_CURRENCY_CODE) == 0) {
        val = e ? e->code : "USD";
    } else {
        return 0;
    }
    return val ? U(mb_h_io_string(val)) : 0;
}

static const mb_host_method_t *locale_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"localeIdentifier", "@16@0:8", (void *)loc_identifier},
        {"objectForKey:", "@24@0:8@16", (void *)loc_object_for_key},
        {NULL, NULL, NULL}
    };
    return m;
}

static const mb_host_method_t *locale_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"currentLocale", "@16@0:8", (void *)loc_class_current},
        {"localeWithLocaleIdentifier:", "@24@0:8@16", (void *)loc_class_with_id},
        {NULL, NULL, NULL}
    };
    return m;
}

void *mb_h_io_register_locale(void) {
    if (g_locale_cls) return g_locale_cls;
    mb_objc_runtime_init();
    mb_class_t *super = mb_foundation_nsobject_class();
    if (!super) return NULL;
    g_locale_cls = (mb_class_t *)mb_h_io_new_host_class(
        "NSLocale", (void *)super, 16, locale_instance_methods(),
        locale_class_methods());
    return g_locale_cls;
}

void *NSLocale_class(void) {
    return (void *)mb_h_io_register_locale();
}
