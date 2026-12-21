/*
 * objc_exception.c — Objective-C zero-cost exceptions on top of the
 * MacBridge ARM64 unwinder.
 *
 * @throw compiles to a call to objc_exception_throw().  That creates an
 * exception record whose first member is the Itanium _Unwind_Exception,
 * retains the NSException object for the duration of unwinding and starts
 * _Unwind_RaiseException().  The personality routine
 * ___objc_personality_v0 parses the LSDA emitted by clang in
 * __TEXT,__gcc_except_tab and matches the catch type table against the
 * thrown object's class hierarchy.  The landing pad receives the raw
 * unwind exception pointer in x0 (objc_begin_catch() turns it back into the
 * NSException object) and the 1-based catch type table index in x1.
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#include "mb_unwind.h"
#include "mb_objc.h"
#include "mb_foundation.h"
#include "mb_dyld.h"
#include "shims.h"

/* The loader build picks up src/objc_*.c through its wildcard while
 * src/unwind.c is only added to the Makefile / tests/run.sh source lists by
 * tests/programs/agent-g/apply_registration.py.  These weak definitions
 * keep a tree where that registration has not been applied yet (this branch
 * before registration, shared PR CI) linkable; the strong definitions in
 * src/unwind.c win in every registered tree. */
#if defined(__GNUC__) || defined(__clang__)
#define MB_WEAK __attribute__((weak))
#else
#define MB_WEAK
#endif

MB_WEAK int mb_unwind_mem_read(uintptr_t addr, void *dst, size_t len) {
    if (len == 0) return 1;
    if (!addr || !dst) return 0;
    memcpy(dst, (const void *)addr, len);
    return 1;
}

MB_WEAK int mb_unwind_uleb_read(uintptr_t *p, uint64_t *out) {
    if (!p) return 0;
    uint64_t result = 0;
    unsigned shift = 0;
    for (int i = 0; i < 10; i++) {
        uint8_t b = 0;
        memcpy(&b, (const void *)(*p), 1);
        (*p)++;
        result |= (uint64_t)(b & 0x7f) << shift;
        if (!(b & 0x80)) {
            if (out) *out = result;
            return 1;
        }
        shift += 7;
    }
    return 0;
}

MB_WEAK int mb_unwind_sleb_read(uintptr_t *p, int64_t *out) {
    if (!p) return 0;
    uint64_t result = 0;
    unsigned shift = 0;
    for (int i = 0; i < 10; i++) {
        uint8_t b = 0;
        memcpy(&b, (const void *)(*p), 1);
        (*p)++;
        result |= (uint64_t)(b & 0x7f) << shift;
        shift += 7;
        if (!(b & 0x80)) {
            if (shift < 64 && (b & 0x40)) result |= ~(uint64_t)0 << shift;
            if (out) *out = (int64_t)result;
            return 1;
        }
    }
    return 0;
}

MB_WEAK int mb_unwind_encoded_read(uintptr_t *p, uint8_t enc, uintptr_t *out) {
    if (!p) return 0;
    if (enc == 0xff) {
        if (out) *out = 0;
        return 1;
    }
    uintptr_t field = *p;
    uint64_t uval = 0;
    int64_t sval = 0;
    int is_signed = 0;
    switch (enc & 0x0f) {
    case 0x00: /* absptr */
    case 0x04: /* udata8 */
        memcpy(&uval, (const void *)(*p), 8);
        *p += 8;
        break;
    case 0x0c: /* sdata8 */
        memcpy(&sval, (const void *)(*p), 8);
        is_signed = 1;
        *p += 8;
        break;
    case 0x02: { /* udata2 */
        uint16_t v = 0;
        memcpy(&v, (const void *)(*p), 2);
        *p += 2;
        uval = v;
        break;
    }
    case 0x0a: { /* sdata2 */
        int16_t v = 0;
        memcpy(&v, (const void *)(*p), 2);
        *p += 2;
        sval = v;
        is_signed = 1;
        break;
    }
    case 0x03: { /* udata4 */
        uint32_t v = 0;
        memcpy(&v, (const void *)(*p), 4);
        *p += 4;
        uval = v;
        break;
    }
    case 0x0b: { /* sdata4 */
        int32_t v = 0;
        memcpy(&v, (const void *)(*p), 4);
        *p += 4;
        sval = v;
        is_signed = 1;
        break;
    }
    case 0x01: /* uleb128 */
        if (!mb_unwind_uleb_read(p, &uval)) return 0;
        break;
    case 0x09: /* sleb128 */
        if (!mb_unwind_sleb_read(p, &sval)) return 0;
        is_signed = 1;
        break;
    default:
        return 0;
    }
    uintptr_t result = is_signed ? (uintptr_t)sval : (uintptr_t)uval;
    if (result) {
        switch (enc & 0x70) {
        case 0x00: break;
        case 0x10: result += field; break; /* pcrel */
        case 0x20: case 0x30: case 0x40: break; /* textrel/datarel/funcrel */
        default: return 0;
        }
        if (enc & 0x80) {
            uint64_t v = 0;
            memcpy(&v, (const void *)result, 8);
            result = (uintptr_t)v;
        }
    }
    if (out) *out = result;
    return 1;
}

/* Exception class tag for exceptions thrown by objc_exception_throw(). */
#define MB_OBJC_EXC_CLASS 0x4d424f424a430001ULL

typedef struct mb_objc_exc {
    struct _Unwind_Exception unwind; /* must stay first */
    void *obj;                       /* NSException (or any id) */
    int caught;
} mb_objc_exc_t;

static _Thread_local mb_objc_exc_t *g_catch_stack[64];
static _Thread_local int g_catch_depth;
static _Thread_local mb_objc_exc_t *g_last_thrown;

static void mb_objc_exc_cleanup(_Unwind_Reason_Code reason,
                                struct _Unwind_Exception *exc) {
    (void)reason;
    mb_objc_exc_t *rec = (mb_objc_exc_t *)exc;
    if (!rec) return;
    if (rec->obj) {
        objc_release(rec->obj);
        rec->obj = NULL;
    }
}

/* ------------------------------------------------------- class matching */

static int obj_is_kind_of_name(void *obj, const char *name) {
    if (!obj || !name) return 0;
    void *cls = object_getClass(obj);
    for (int i = 0; i < 64 && cls; i++) {
        const char *cn = class_getName(cls);
        if (cn && strcmp(cn, name) == 0) return 1;
        cls = class_getSuperclass(cls);
    }
    return 0;
}

static int obj_is_kind_of_class(void *obj, void *target) {
    if (!obj || !target) return 0;
    void *cls = object_getClass(obj);
    for (int i = 0; i < 64 && cls; i++) {
        if (cls == target) return 1;
        cls = class_getSuperclass(cls);
    }
    return 0;
}

static int read_cstr_safe(uintptr_t addr, char *buf, size_t cap) {
    if (!buf || cap == 0) return 0;
    for (size_t i = 0; i + 1 < cap; i++) {
        uint8_t b = 0;
        if (!mb_unwind_mem_read(addr + i, &b, 1)) return 0;
        buf[i] = (char)b;
        if (b == 0) return 1;
    }
    buf[cap - 1] = 0;
    return 0;
}

static int exc_is_ours(const void *p) {
    if (!p) return 0;
    const struct _Unwind_Exception *u =
        (const struct _Unwind_Exception *)p;
    return u->exception_class == MB_OBJC_EXC_CLASS;
}

/* Match one LSDA catch type table entry against the thrown object.
 * A null entry is catch(...).  _OBJC_EHTYPE_id matches any Objective-C
 * object.  Class ehtype records carry the class name and class pointer
 * emitted by clang in the object's own __DATA,__data section. */
static int catch_type_matches(uintptr_t tptr, struct _Unwind_Exception *exc) {
    if (tptr == 0) return 1; /* catch(...) */
    if (!exc_is_ours(exc)) return 0; /* foreign exception: only catch(...) */
    mb_objc_exc_t *rec = (mb_objc_exc_t *)exc;
    void *obj = rec->obj;
    if (!obj) return 0;
    uintptr_t id_type = (uintptr_t)mb_objc_lookup_symbol("_OBJC_EHTYPE_id");
    if (id_type && tptr == id_type) return 1;
    uintptr_t ns_type =
        (uintptr_t)mb_objc_lookup_symbol("_OBJC_EHTYPE_$_NSException");
    if (ns_type && tptr == ns_type)
        return obj_is_kind_of_name(obj, "NSException");
    uint64_t words[3];
    if (!mb_unwind_mem_read(tptr, words, sizeof(words))) {
        if (getenv("MB_UNWIND_DEBUG"))
            fprintf(stderr, "unwind: catch tptr=%llx unreadable\n",
                    (unsigned long long)tptr);
        return 0;
    }
    uintptr_t name = (uintptr_t)words[1];
    uintptr_t cls = (uintptr_t)words[2];
    if (getenv("MB_UNWIND_DEBUG"))
        fprintf(stderr,
                "unwind: catch tptr=%llx id=%llx ns=%llx name=%llx cls=%llx\n",
                (unsigned long long)tptr, (unsigned long long)id_type,
                (unsigned long long)ns_type, (unsigned long long)name,
                (unsigned long long)cls);
    if (name) {
        char cname[128];
        if (read_cstr_safe(name, cname, sizeof(cname))) {
            if (getenv("MB_UNWIND_DEBUG"))
                fprintf(stderr, "unwind: catch name=%s\n", cname);
            if (strcmp(cname, "id") == 0) return 1;
            if (obj_is_kind_of_name(obj, cname)) return 1;
        }
    }
    if (cls) return obj_is_kind_of_class(obj, (void *)cls);
    return 0;
}

/* ----------------------------------------------------------- LSDA scan */

typedef struct {
    uintptr_t landing_pad;
    uint64_t action_entry;
    uintptr_t action_table;
    uintptr_t class_info;
    uint8_t ttype_enc;
    uintptr_t lp_start;
    uintptr_t func_start;
} mb_lsda_t;

static int lsda_find_call_site(uintptr_t lsda, uintptr_t func_start,
                               uintptr_t ip_off, mb_lsda_t *out) {
    uintptr_t p = lsda;
    uint8_t lp_enc = 0;
    if (!mb_unwind_mem_read(p, &lp_enc, 1)) return 0;
    p++;
    uintptr_t lp_start = func_start;
    if (lp_enc != 0xff) {
        uintptr_t v = 0;
        if (!mb_unwind_encoded_read(&p, lp_enc, &v)) return 0;
        lp_start = v;
    }
    uint8_t tenc = 0;
    if (!mb_unwind_mem_read(p, &tenc, 1)) return 0;
    p++;
    uintptr_t class_info = 0;
    if (tenc != 0xff) {
        uint64_t off = 0;
        if (!mb_unwind_uleb_read(&p, &off)) return 0;
        if (off > 0xffffffu) return 0;
        class_info = p + (uintptr_t)off;
    }
    uint8_t cs_enc = 0;
    if (!mb_unwind_mem_read(p, &cs_enc, 1)) return 0;
    p++;
    uint64_t cs_len = 0;
    if (!mb_unwind_uleb_read(&p, &cs_len)) return 0;
    if (cs_len > 0x100000u) return 0;
    uintptr_t cs_start = p;
    uintptr_t cs_end = p + (uintptr_t)cs_len;
    uintptr_t action_table = cs_end;
    uintptr_t q = cs_start;
    for (int i = 0; i < 4096 && q < cs_end; i++) {
        uintptr_t start = 0, len = 0, pad = 0;
        uint64_t act = 0;
        uintptr_t r = q;
        if (!mb_unwind_encoded_read(&r, cs_enc, &start)) return 0;
        if (!mb_unwind_encoded_read(&r, cs_enc, &len)) return 0;
        if (!mb_unwind_encoded_read(&r, cs_enc, &pad)) return 0;
        if (!mb_unwind_uleb_read(&r, &act)) return 0;
        q = r;
        if (ip_off >= start && ip_off < start + len) {
            out->landing_pad = pad ? lp_start + pad : 0;
            out->action_entry = act;
            out->action_table = action_table;
            out->class_info = class_info;
            out->ttype_enc = tenc;
            out->lp_start = lp_start;
            out->func_start = func_start;
            return 1;
        }
    }
    return 0;
}

static int ttype_entry_matches(const mb_lsda_t *lc, uint64_t ttype,
                               struct _Unwind_Exception *exc) {
    if (lc->ttype_enc == 0xff || lc->class_info == 0) return 0;
    uint64_t unit = 0;
    switch (lc->ttype_enc & 0x0f) {
    case 0x00: /* absptr */
    case 0x04: /* udata8 */
    case 0x0c: /* sdata8 */
        unit = 8;
        break;
    case 0x02: /* udata2 */
    case 0x0a: /* sdata2 */
        unit = 2;
        break;
    case 0x03: /* udata4 */
    case 0x0b: /* sdata4 */
        unit = 4;
        break;
    default:
        return 0;
    }
    uintptr_t off = (uintptr_t)(ttype * unit);
    if (off > lc->class_info) return 0;
    uintptr_t p = lc->class_info - off;
    uintptr_t tptr = 0;
    if (!mb_unwind_encoded_read(&p, lc->ttype_enc, &tptr)) return 0;
    return catch_type_matches(tptr, exc);
}

static int lsda_action_choose(const mb_lsda_t *lc,
                              struct _Unwind_Exception *exc,
                              _Unwind_Action actions, uint64_t *selector) {
    if (lc->action_entry == 0) {
        if (actions & _UA_CLEANUP_PHASE) {
            *selector = 0;
            return 1;
        }
        return 0;
    }
    if (lc->action_entry > 0x100000u) return 0;
    uintptr_t pos = lc->action_table + (uintptr_t)(lc->action_entry - 1);
    int has_cleanup = 0;
    for (int i = 0; i < 128; i++) {
        int64_t ttype = 0;
        if (!mb_unwind_sleb_read(&pos, &ttype)) break;
        if (ttype > 0) {
            if (!(actions & _UA_FORCE_UNWIND)) {
                int matched = ttype_entry_matches(lc, (uint64_t)ttype, exc);
                if (getenv("MB_UNWIND_DEBUG"))
                    fprintf(stderr, "unwind: action ttype=%lld match=%d\n",
                            (long long)ttype, matched);
                if (matched) {
                    *selector = (uint64_t)ttype;
                    return 1;
                }
            }
        } else if (ttype == 0) {
            has_cleanup = 1;
        }
        uintptr_t offset_field = pos;
        int64_t next = 0;
        if (!mb_unwind_sleb_read(&pos, &next)) break;
        if (next == 0) break;
        /* Negative offsets walk backwards through the table: clang lays the
         * action records out in reverse catch order (the first @catch clause
         * is the last record, and its "next" is a negative SLEB128). */
        if (next < -0x100000 || next > 0x100000) break;
        pos = (uintptr_t)((int64_t)offset_field + next);
        if (pos < lc->action_table) break;
    }
    if (has_cleanup && (actions & _UA_CLEANUP_PHASE)) {
        *selector = 0;
        return 1;
    }
    return 0;
}

/* ---------------------------------------------------------- personality */

_Unwind_Reason_Code __objc_personality_v0(
    int version, _Unwind_Action actions, uint64_t exceptionClass,
    struct _Unwind_Exception *exceptionObject,
    struct _Unwind_Context *context) {
    (void)exceptionClass;
    if (version != 1 || !exceptionObject || !context)
        return _URC_FATAL_PHASE1_ERROR;
    uintptr_t lsda = _Unwind_GetLanguageSpecificData(context);
    if (!lsda) return _URC_CONTINUE_UNWIND;
    uintptr_t func_start = _Unwind_GetRegionStart(context);
    uintptr_t ip = _Unwind_GetIP(context);
    if (ip == 0) return _URC_CONTINUE_UNWIND;
    uintptr_t site = ip - 1;
    if (site < func_start) return _URC_CONTINUE_UNWIND;
    uintptr_t ip_off = site - func_start;
    mb_lsda_t lc;
    memset(&lc, 0, sizeof(lc));
    if (!lsda_find_call_site(lsda, func_start, ip_off, &lc)) {
        if (getenv("MB_UNWIND_DEBUG"))
            fprintf(stderr,
                    "unwind: pers act=%d ip=%llx fs=%llx lsda=%llx no site\n",
                    (int)actions, (unsigned long long)ip,
                    (unsigned long long)func_start, (unsigned long long)lsda);
        return _URC_CONTINUE_UNWIND;
    }
    if (getenv("MB_UNWIND_DEBUG"))
        fprintf(stderr,
                "unwind: pers act=%d ip=%llx fs=%llx lsda=%llx pad=%llx actent=%llx\n",
                (int)actions, (unsigned long long)ip,
                (unsigned long long)func_start, (unsigned long long)lsda,
                (unsigned long long)lc.landing_pad,
                (unsigned long long)lc.action_entry);
    if (lc.landing_pad == 0) return _URC_CONTINUE_UNWIND;

    if (actions & _UA_SEARCH_PHASE) {
        uint64_t sel = 0;
        if (lsda_action_choose(&lc, exceptionObject, actions, &sel))
            return _URC_HANDLER_FOUND;
        return _URC_CONTINUE_UNWIND;
    }
    if (actions & _UA_CLEANUP_PHASE) {
        uint64_t sel = 0;
        if (!lsda_action_choose(&lc, exceptionObject, actions, &sel))
            return _URC_CONTINUE_UNWIND;
        _Unwind_SetGR(context, 0, (uintptr_t)exceptionObject);
        _Unwind_SetGR(context, 1, (uintptr_t)sel);
        _Unwind_SetIP(context, lc.landing_pad);
        return _URC_INSTALL_CONTEXT;
    }
    return _URC_CONTINUE_UNWIND;
}

/* ------------------------------------------------------- runtime entries */

void objc_exception_throw(void *exception) {
    mb_objc_exc_t *rec = (mb_objc_exc_t *)calloc(1, sizeof(*rec));
    if (!rec) {
        mb_guest_exit_requested = 1;
        mb_guest_exit_code = 134;
        return;
    }
    rec->unwind.exception_class = MB_OBJC_EXC_CLASS;
    rec->unwind.exception_cleanup = mb_objc_exc_cleanup;
    rec->unwind.private_1 = 0;
    rec->unwind.private_2 = 0;
    rec->obj = exception;
    if (exception) (void)objc_retain(exception);
    g_last_thrown = rec;
    if (getenv("MB_UNWIND_DEBUG"))
        fprintf(stderr, "unwind: throw rec=%p obj=%p\n", (void *)rec,
                exception);
    _Unwind_Reason_Code rc = _Unwind_RaiseException(&rec->unwind);
    if (getenv("MB_UNWIND_DEBUG"))
        fprintf(stderr, "unwind: throw rc=%d\n", (int)rc);
    if (rc != _URC_NO_REASON) {
        /* Uncaught: clang emits brk #1 after the noreturn call; end the guest
         * cleanly instead of reporting an unimplemented trap. */
        mb_guest_exit_requested = 1;
        mb_guest_exit_code = 134;
    }
}

void objc_exception_rethrow(void) {
    mb_objc_exc_t *rec = NULL;
    if (g_catch_depth > 0) rec = g_catch_stack[g_catch_depth - 1];
    if (!rec) rec = g_last_thrown;
    if (!rec) {
        mb_guest_exit_requested = 1;
        mb_guest_exit_code = 134;
        return;
    }
    g_last_thrown = rec;
    _Unwind_Reason_Code rc = _Unwind_RaiseException(&rec->unwind);
    if (rc != _URC_NO_REASON) {
        mb_guest_exit_requested = 1;
        mb_guest_exit_code = 134;
    }
}

void *objc_begin_catch(void *exception) {
    mb_objc_exc_t *rec = NULL;
    if (exc_is_ours(exception)) rec = (mb_objc_exc_t *)exception;
    if (g_catch_depth < 64) g_catch_stack[g_catch_depth++] = rec;
    if (rec) {
        rec->caught = 1;
        g_last_thrown = rec;
        return rec->obj;
    }
    return exception;
}

void objc_end_catch(void) {
    if (g_catch_depth > 0) g_catch_depth--;
}

void *objc_exception_extract(void *data) {
    if (data && exc_is_ours(data)) return ((mb_objc_exc_t *)data)->obj;
    if (g_last_thrown) return g_last_thrown->obj;
    return NULL;
}

int objc_exception_match(void *cls, void *exception) {
    if (!exception) return 0;
    if (!cls) return 1;
    return obj_is_kind_of_class(exception, cls);
}

int objc_exception_try_enter(void *data) {
    (void)data;
    return 0;
}

void objc_exception_try_exit(void *data) {
    (void)data;
}

void *mb_objc_ehtype_vtable(void) {
    static uint64_t token[8];
    return (void *)token;
}
