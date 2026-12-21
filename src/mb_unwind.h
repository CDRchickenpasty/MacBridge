/*
 * mb_unwind.h — Itanium C++ ABI unwinder for ARM64 guest code and the
 * Objective-C exception runtime that sits on top of it.
 *
 * The guest engine (src/arm64.c) executes ARM64 frames on the host.  This
 * module walks those frames using clang's compact unwind table
 * (__TEXT,__unwind_info) or standard DWARF CFI (.eh_frame CIE/FDE records),
 * parses the language-specific data area (LSDA) and calls the personality
 * routine that the FDE or compact unwind entry names.
 *
 * Engine hook (see apply_registration.py and tests/programs/agent-g):
 *   do_branch() publishes the live CPU register state with
 *   mb_unwind_set_current() around mb_shim_call(), and after the shim returns
 *   calls mb_unwind_take_redirect().  When the unwinder installs a landing
 *   pad it rewrites the published state in place (registers, SP, PC) and sets
 *   the redirect flag, so do_branch() resumes at the landing pad instead of
 *   returning to the shim's link register.
 */
#ifndef MB_UNWIND_H
#define MB_UNWIND_H

#include <stdint.h>
#include <stddef.h>

/* ---------------------------------------------------------------- Itanium ABI */

typedef enum {
    _URC_NO_REASON = 0,
    _URC_FOREIGN_EXCEPTION_CAUGHT = 1,
    _URC_FATAL_PHASE2_ERROR = 2,
    _URC_FATAL_PHASE1_ERROR = 3,
    _URC_NORMAL_STOP = 4,
    _URC_END_OF_STACK = 5,
    _URC_HANDLER_FOUND = 6,
    _URC_INSTALL_CONTEXT = 7,
    _URC_CONTINUE_UNWIND = 8
} _Unwind_Reason_Code;

typedef enum {
    _UA_SEARCH_PHASE = 1,
    _UA_CLEANUP_PHASE = 2,
    _UA_HANDLER_FRAME = 4,
    _UA_FORCE_UNWIND = 8,
    _UA_END_OF_STACK = 16
} _Unwind_Action;

struct _Unwind_Exception;
struct _Unwind_Context;

typedef void (*_Unwind_Exception_Cleanup_Fn)(_Unwind_Reason_Code reason,
                                             struct _Unwind_Exception *exc);
typedef _Unwind_Reason_Code (*_Unwind_Personality_Fn)(
    int version, _Unwind_Action actions, uint64_t exceptionClass,
    struct _Unwind_Exception *exceptionObject, struct _Unwind_Context *context);
typedef _Unwind_Reason_Code (*_Unwind_Trace_Fn)(struct _Unwind_Context *context,
                                                void *ref);
typedef _Unwind_Reason_Code (*_Unwind_Stop_Fn)(
    int version, _Unwind_Action actions, uint64_t exceptionClass,
    struct _Unwind_Exception *exceptionObject, struct _Unwind_Context *context,
    void *stop_parameter);

/* Itanium ABI exception header (ARM64, 64-bit). */
struct _Unwind_Exception {
    uint64_t exception_class;
    _Unwind_Exception_Cleanup_Fn exception_cleanup;
    uint64_t private_1;
    uint64_t private_2;
};

/* Exported Itanium unwinding entry points (C symbol names).  The Mach-O
 * symbols are these names with the Darwin underscore prefix (for example
 * _Unwind_RaiseException is imported as __Unwind_RaiseException). */
_Unwind_Reason_Code _Unwind_RaiseException(struct _Unwind_Exception *exc);
void _Unwind_Resume(struct _Unwind_Exception *exc);
void _Unwind_DeleteException(struct _Unwind_Exception *exc);
_Unwind_Reason_Code _Unwind_Resume_or_Rethrow(struct _Unwind_Exception *exc);
_Unwind_Reason_Code _Unwind_ForcedUnwind(struct _Unwind_Exception *exc,
                                         _Unwind_Stop_Fn stop, void *param);
uintptr_t _Unwind_GetIP(struct _Unwind_Context *ctx);
uintptr_t _Unwind_GetIPInfo(struct _Unwind_Context *ctx, int *ip_before_insn);
void _Unwind_SetIP(struct _Unwind_Context *ctx, uintptr_t ip);
uintptr_t _Unwind_GetGR(struct _Unwind_Context *ctx, int index);
void _Unwind_SetGR(struct _Unwind_Context *ctx, int index, uintptr_t value);
uintptr_t _Unwind_GetCFA(struct _Unwind_Context *ctx);
uintptr_t _Unwind_GetLanguageSpecificData(struct _Unwind_Context *ctx);
uintptr_t _Unwind_GetRegionStart(struct _Unwind_Context *ctx);
uintptr_t _Unwind_GetDataRelBase(struct _Unwind_Context *ctx);
uintptr_t _Unwind_GetTextRelBase(struct _Unwind_Context *ctx);
void *_Unwind_FindEnclosingFunction(void *pc);
_Unwind_Reason_Code _Unwind_Backtrace(_Unwind_Trace_Fn callback, void *ref);

/* Objective-C exception runtime (src/objc_exception.c). */
void objc_exception_throw(void *exception);
void objc_exception_rethrow(void);
void *objc_begin_catch(void *exception);
void objc_end_catch(void);
void *objc_exception_extract(void *data);
int objc_exception_match(void *cls, void *exception);
int objc_exception_try_enter(void *data);
void objc_exception_try_exit(void *data);
_Unwind_Reason_Code __objc_personality_v0(
    int version, _Unwind_Action actions, uint64_t exceptionClass,
    struct _Unwind_Exception *exceptionObject, struct _Unwind_Context *context);
/* Token returned for the guest symbol _objc_ehtype_vtable (the runtime does
 * not dereference the vtable, only the typeinfo name and class fields). */
void *mb_objc_ehtype_vtable(void);

/* ------------------------------------------------------- engine state hook */

/* CPU register prefix shared with src/arm64.c (identical layout to the
 * first fields of a64_cpu_t: x[31], sp, pc, v[32][2], nzcv). */
typedef struct mb_unwind_state {
    uint64_t x[31];
    uint64_t sp;
    uint64_t pc;
    uint64_t v[32][2];   /* Vn: [0] low 64 bits, [1] high 64 bits */
    uint32_t nzcv;
} mb_unwind_state_t;

/* do_branch() anchor: publish the live CPU state before mb_shim_call() and
 * clear it afterwards.  mb_unwind_take_redirect() returns 1 once when the
 * shim installed a landing pad; do_branch() then resumes with the rewritten
 * state (pc is the landing pad). */
void mb_unwind_set_current(mb_unwind_state_t *state);
int  mb_unwind_take_redirect(void);

/* ------------------------------------------------------------ diagnostics */

typedef struct mb_unwind_proc_info {
    uintptr_t start_ip;      /* function start */
    uintptr_t end_ip;        /* one past the function */
    uintptr_t lsda;          /* language-specific data area, 0 if none */
    uintptr_t personality;   /* personality routine, 0 if none */
    uint64_t  encoding;      /* compact unwinding encoding (0 for DWARF) */
    const void *fde;         /* DWARF FDE record, NULL for compact unwind */
    int compact;             /* 1 when the row came from __unwind_info */
} mb_unwind_proc_info_t;

/* Find unwind info for the instruction address pc (not a return address). */
int mb_unwind_find_proc(uintptr_t pc, mb_unwind_proc_info_t *info);

/* Host-side unit test hooks (tests/programs/agent-g/agent-g-host-unwind.c).
 * They are inert in normal guest runs. */
void mb_unwind_test_reset(void);
int  mb_unwind_test_add_eh_frame(const void *data, size_t size);
int  mb_unwind_test_add_unwind_info(const void *data, size_t size,
                                    uintptr_t image_base);
int  mb_unwind_test_add_memory(const void *data, size_t size);
int  mb_unwind_step_state(mb_unwind_state_t *state);

/* Low-level readers shared with src/objc_exception.c (safe: addresses are
 * checked against loaded images, the guest stack and host test spans). */
int mb_unwind_mem_read(uintptr_t addr, void *dst, size_t len);
int mb_unwind_uleb_read(uintptr_t *p, uint64_t *out);
int mb_unwind_sleb_read(uintptr_t *p, int64_t *out);
int mb_unwind_encoded_read(uintptr_t *p, uint8_t enc, uintptr_t *out);

#endif /* MB_UNWIND_H */
