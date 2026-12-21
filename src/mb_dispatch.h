/*
 * mb_dispatch.h — libdispatch / GCD core and NSOperationQueue surface for
 * MacBridge (agent E).  Contract between guest Mach-O code, the loader's
 * shim table and the host implementation in src/libdispatch/.
 *
 * Scope (owner sign-off DE-E1..DE-E5, see tests/programs/agent-e/DESIGN.md):
 *   - serial/concurrent/main/global queues, async/sync/after/once/apply,
 *     semaphores, groups, a minimal timer source, dispatch_main,
 *     dispatch_set_target_queue;
 *   - NSOperation / NSOperationQueue minimal Objective-C classes;
 *   - libclosure blocks when src/mb_blocks.h is present (__has_include);
 *     the _f variants always work without blocks.
 *
 * Guest ARM64 calls arrive through ordinary integer/pointer ABI bridges
 * (uint64_t arguments, as in src/shims.c); dispatch_queue_t and friends are
 * opaque 64-bit handles.  Darwin Mach-O symbol names carry a leading
 * underscore (_dispatch_async, _dispatch_queue_create, _dispatch_once,
 * _dispatch_semaphore_wait, _dispatch_group_enter, _dispatch_main,
 * _dispatch_source_create, _dispatch_queue_attr_concurrent,
 * _dispatch_source_type_timer, _OBJC_CLASS_$_NSOperationQueue, ...).
 */
#ifndef MB_DISPATCH_H
#define MB_DISPATCH_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------------------------------------------------------- init */

/* Supplies the main image's link context used to re-enter the ARM64 engine
 * for guest blocks/handlers.  Called by src/main.c before mb_a64_run();
 * dispatch_* calls without it fail loudly (documented in DESIGN.md). */
void mb_dispatch_set_link_ctx(void *link_ctx);

/* Exported to the loader's combined shim resolver (wired by the agent E
 * registration script into mb_shim_lookup).  Resolves _dispatch_* function
 * symbols, the dispatch data symbols and the NSOperation class symbols.
 * Returns NULL for anything else. */
void *mb_dispatch_shim_lookup(const char *name);

/* Main-queue drain hook for agent D / run loops: runs queued main-queue
 * items once and returns how many were executed.  Safe to call when empty. */
int mb_dispatch_main_queue_pump(void);

/* Initialise libdispatch and register the NSOperation classes with agent C's
 * runtime.  Idempotent; also called lazily by every entry point. */
void mb_dispatch_init(void);

/* --------------------------------------------------------------- types */

typedef void *mb_dispatch_queue_t;
typedef void *mb_dispatch_queue_attr_t;
typedef void *mb_dispatch_block_t;
typedef void *mb_dispatch_function_t;      /* void (*)(void *context) */
typedef void *mb_dispatch_apply_fn_t;      /* void (*)(void *, size_t) */
typedef void *mb_dispatch_semaphore_t;
typedef void *mb_dispatch_group_t;
typedef void *mb_dispatch_source_t;
typedef void *mb_dispatch_source_type_t;
typedef uint64_t mb_dispatch_time_t;

#define MB_DISPATCH_TIME_NOW      ((mb_dispatch_time_t)0)
#define MB_DISPATCH_TIME_FOREVER  (~(mb_dispatch_time_t)0)

/* Darwin dispatch_queue_attr_t values: DISPATCH_QUEUE_SERIAL is NULL and
 * DISPATCH_QUEUE_CONCURRENT is the address of _dispatch_queue_attr_concurrent. */
extern const void *mb_dispatch_queue_attr_concurrent;
extern const void *mb_dispatch_source_type_timer;

/* ---------------------------------------------------- guest ABI bridges */
/* All arguments are uint64_t (x0..x5) and return values are x0-compatible.
 * Block variants take a guest Block_layout pointer; _f variants take a guest
 * ARM64 function pointer plus an opaque context. */

uint64_t mb_dispatch_queue_create(uint64_t label, uint64_t attr);
void    *mb_dispatch_get_main_queue(void);
uint64_t mb_dispatch_get_global_queue(uint64_t identifier, uint64_t flags);
uint64_t mb_dispatch_queue_get_label(uint64_t queue);
uint64_t mb_dispatch_async(uint64_t queue, uint64_t block);
uint64_t mb_dispatch_async_f(uint64_t queue, uint64_t context, uint64_t fn);
uint64_t mb_dispatch_sync(uint64_t queue, uint64_t block);
uint64_t mb_dispatch_sync_f(uint64_t queue, uint64_t context, uint64_t fn);
uint64_t mb_dispatch_after(uint64_t when, uint64_t queue, uint64_t block);
uint64_t mb_dispatch_after_f(uint64_t when, uint64_t queue,
                             uint64_t context, uint64_t fn);
uint64_t mb_dispatch_once(uint64_t predicate, uint64_t block);
uint64_t mb_dispatch_once_f(uint64_t predicate, uint64_t context,
                            uint64_t fn);
uint64_t mb_dispatch_apply(uint64_t iterations, uint64_t queue,
                           uint64_t block);
uint64_t mb_dispatch_apply_f(uint64_t iterations, uint64_t queue,
                             uint64_t context, uint64_t fn);
uint64_t mb_dispatch_semaphore_create(uint64_t value);
uint64_t mb_dispatch_semaphore_wait(uint64_t sema, uint64_t timeout);
uint64_t mb_dispatch_semaphore_signal(uint64_t sema);
uint64_t mb_dispatch_group_create(void);
uint64_t mb_dispatch_group_enter(uint64_t group);
uint64_t mb_dispatch_group_leave(uint64_t group);
uint64_t mb_dispatch_group_wait(uint64_t group, uint64_t timeout);
uint64_t mb_dispatch_group_notify(uint64_t group, uint64_t queue,
                                  uint64_t block);
uint64_t mb_dispatch_group_notify_f(uint64_t group, uint64_t queue,
                                    uint64_t context, uint64_t fn);
uint64_t mb_dispatch_group_async(uint64_t group, uint64_t queue,
                                 uint64_t block);
uint64_t mb_dispatch_group_async_f(uint64_t group, uint64_t queue,
                                   uint64_t context, uint64_t fn);
uint64_t mb_dispatch_source_create(uint64_t type, uint64_t handle,
                                   uint64_t mask, uint64_t queue);
uint64_t mb_dispatch_source_set_timer(uint64_t source, uint64_t start,
                                      uint64_t interval, uint64_t leeway);
uint64_t mb_dispatch_source_set_event_handler(uint64_t source,
                                               uint64_t block);
uint64_t mb_dispatch_source_set_event_handler_f(uint64_t source,
                                                 uint64_t fn);
uint64_t mb_dispatch_source_cancel(uint64_t source);
uint64_t mb_dispatch_source_testcancel(uint64_t source);
uint64_t mb_dispatch_suspend(uint64_t object);
uint64_t mb_dispatch_resume(uint64_t object);
uint64_t mb_dispatch_set_target_queue(uint64_t object, uint64_t target);
uint64_t mb_dispatch_set_context(uint64_t object, uint64_t context);
uint64_t mb_dispatch_get_context(uint64_t object);
uint64_t mb_dispatch_retain(uint64_t object);
uint64_t mb_dispatch_release(uint64_t object);
uint64_t mb_dispatch_main(void);
uint64_t mb_dispatch_time(uint64_t when, int64_t delta);
uint64_t mb_dispatch_walltime(uint64_t when, int64_t delta);

/* ------------------------------------------------ test probes (agent E) */

long mb_dispatch_test_queue_count(void);
long mb_dispatch_test_nsop_completed(void);
long mb_dispatch_test_nsopqueue_count(void);
int  mb_dispatch_test_blocks_available(void);

/* ------------------------------------------- internal helpers (agent E) */

/* Create a queue for the NSOperationQueue wrapper (max_concurrent <= 1 is
 * serial; otherwise an internal concurrent queue with that active cap). */
uint64_t mb_dispatch_queue_create_internal(int max_concurrent);

/* Submit a job that runs guest fn(context, x1) when fn != 0 and then calls
 * done(done_ctx) on the executing host thread.  Used by NSOperationQueue. */
int mb_dispatch_submit_guest(uint64_t queue, uint64_t fn, uint64_t x0,
                             uint64_t x1, void (*done)(void *), void *ctx);

/* Run a guest function directly on the calling host thread (which must not
 * be the main guest thread).  Returns 1 on success. */
int mb_dispatch_guest_call(uint64_t fn, uint64_t x0, uint64_t x1);

/* NSOperation class symbols (_OBJC_CLASS_$_NSOperation[Queue] and their
 * metaclasses); implemented in src/foundation/ns_operation_queue.c. */
void *mb_dispatch_nsoperation_lookup(const char *name);
void  mb_dispatch_test_note_nsop_completed(void);
void  mb_dispatch_test_note_nsopqueue(void);

/* Fallback dispatch for guest branches into a dispatch host shim.  Wired by
 * the agent E registration script into src/shims.c mb_shim_call(). */
int mb_dispatch_shim_call(void *fn, const uint64_t args[6], uint64_t *ret);

#ifdef __cplusplus
}
#endif

#endif /* MB_DISPATCH_H */
