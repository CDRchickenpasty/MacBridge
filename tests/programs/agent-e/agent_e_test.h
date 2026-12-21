/*
 * agent_e_test.h — minimal libdispatch / GCD declarations and helpers for the
 * agent-e ARM64 guest tests (no Apple SDK).  Mirrors src/mb_dispatch.h's
 * public contract; block variants are only used when src/mb_blocks.h exists
 * (libclosure, agent C-E junction).
 */
#ifndef AGENT_E_TEST_H
#define AGENT_E_TEST_H

typedef unsigned long ae_size;
typedef unsigned long ae_u64;
typedef long ae_i64;
typedef unsigned int ae_u32;
typedef int ae_i32;
typedef unsigned char ae_u8;
typedef long dispatch_once_t;

typedef void *dispatch_queue_t;
typedef void *dispatch_queue_attr_t;
typedef void *dispatch_semaphore_t;
typedef void *dispatch_group_t;
typedef void *dispatch_source_t;
typedef void *dispatch_source_type_t;
typedef unsigned long dispatch_time_t;

#define DISPATCH_TIME_NOW ((dispatch_time_t)0)
#define DISPATCH_TIME_FOREVER (~(dispatch_time_t)0)
#define DISPATCH_QUEUE_SERIAL ((dispatch_queue_attr_t)0)

/* C identifiers chosen so the Mach-O symbols are _dispatch_queue_attr_concurrent
 * and _dispatch_source_type_timer (the lookup table also accepts the Apple
 * double-underscore names). */
extern const char dispatch_queue_attr_concurrent;
extern const char dispatch_source_type_timer;
#define DISPATCH_QUEUE_CONCURRENT ((dispatch_queue_attr_t)&dispatch_queue_attr_concurrent)
#define DISPATCH_SOURCE_TYPE_TIMER ((dispatch_source_type_t)&dispatch_source_type_timer)

extern dispatch_queue_t dispatch_queue_create(const char *label,
                                               dispatch_queue_attr_t attr);
extern dispatch_queue_t dispatch_get_main_queue(void);
extern dispatch_queue_t dispatch_get_global_queue(long identifier,
                                                   unsigned long flags);
extern void dispatch_async_f(dispatch_queue_t q, void *ctx,
                             void (*fn)(void *));
extern void dispatch_sync_f(dispatch_queue_t q, void *ctx,
                            void (*fn)(void *));
extern void dispatch_after_f(dispatch_time_t when, dispatch_queue_t q,
                             void *ctx, void (*fn)(void *));
extern void dispatch_apply_f(ae_size iterations, dispatch_queue_t q, void *ctx,
                             void (*fn)(void *, ae_size));
extern void dispatch_once_f(dispatch_once_t *pred, void *ctx,
                            void (*fn)(void *));
extern dispatch_semaphore_t dispatch_semaphore_create(long value);
extern long dispatch_semaphore_wait(dispatch_semaphore_t s,
                                    dispatch_time_t timeout);
extern long dispatch_semaphore_signal(dispatch_semaphore_t s);
extern dispatch_group_t dispatch_group_create(void);
extern void dispatch_group_enter(dispatch_group_t g);
extern void dispatch_group_leave(dispatch_group_t g);
extern long dispatch_group_wait(dispatch_group_t g, dispatch_time_t timeout);
extern void dispatch_group_notify_f(dispatch_group_t g, dispatch_queue_t q,
                                    void *ctx, void (*fn)(void *));
extern void dispatch_group_async_f(dispatch_group_t g, dispatch_queue_t q,
                                   void *ctx, void (*fn)(void *));
extern dispatch_source_t dispatch_source_create(dispatch_source_type_t type,
                                                 ae_u64 handle, ae_u64 mask,
                                                 dispatch_queue_t q);
extern void dispatch_source_set_timer(dispatch_source_t s,
                                      dispatch_time_t start, ae_u64 interval,
                                      ae_u64 leeway);
extern void dispatch_source_set_event_handler_f(dispatch_source_t s,
                                                 void (*fn)(void *));
extern void dispatch_source_cancel(dispatch_source_t s);
extern long dispatch_source_testcancel(dispatch_source_t s);
extern void dispatch_suspend(void *obj);
extern void dispatch_resume(void *obj);
extern void dispatch_main(void);
extern dispatch_time_t dispatch_time(dispatch_time_t when, ae_i64 delta);
extern void dispatch_set_context(void *obj, void *ctx);
extern void *dispatch_get_context(void *obj);
extern void dispatch_set_target_queue(void *obj, void *target);
extern void dispatch_retain(void *obj);
extern void dispatch_release(void *obj);

/* Block variants (also declared without libclosure; only called when
 * AE_HAVE_BLOCKS is set). */
extern void dispatch_async(dispatch_queue_t q, void (^block)(void));
extern void dispatch_sync(dispatch_queue_t q, void (^block)(void));
extern void dispatch_after(dispatch_time_t when, dispatch_queue_t q,
                           void (^block)(void));
extern void dispatch_apply(ae_size iterations, dispatch_queue_t q,
                           void (^block)(ae_size));
extern void dispatch_once(dispatch_once_t *pred, void (^block)(void));
extern void dispatch_group_notify(dispatch_group_t g, dispatch_queue_t q,
                                  void (^block)(void));
extern void dispatch_group_async(dispatch_group_t g, dispatch_queue_t q,
                                 void (^block)(void));
extern void dispatch_source_set_event_handler(dispatch_source_t s,
                                               void (^block)(void));

/* Test probes exported by the loader (libdispatch). */
extern long mb_dispatch_test_queue_count(void);
extern long mb_dispatch_test_nsop_completed(void);
extern long mb_dispatch_test_nsopqueue_count(void);
extern int mb_dispatch_test_blocks_available(void);
extern int mb_dispatch_main_queue_pump(void);

/* Guest libc/libSystem shims used by the tests. */
extern unsigned long long mach_absolute_time(void);
extern int usleep(unsigned int usec);
typedef struct { unsigned long long o[8]; } ae_pthread_mutex_t;
extern int pthread_mutex_init(ae_pthread_mutex_t *m, const void *attr);
extern int pthread_mutex_lock(ae_pthread_mutex_t *m);
extern int pthread_mutex_unlock(ae_pthread_mutex_t *m);

#if defined(__has_include)
#  if __has_include("mb_blocks.h")
#    define AE_HAVE_BLOCKS 1
#  endif
#endif
#ifndef AE_HAVE_BLOCKS
#  define AE_HAVE_BLOCKS 0
#endif

#if AE_HAVE_BLOCKS
#  define AE_BLOCKS_MODE "blocks=present (block+_f variants)"
#else
#  define AE_BLOCKS_MODE "blocks=absent (_f variants only; libclosure attribution)"
#endif

#ifdef __OBJC__
typedef signed char AEBOOL;
typedef long NSInteger;
typedef unsigned long NSUInteger;

__attribute__((objc_root_class))
@interface NSObject {
    Class isa;
}
+ (instancetype)alloc;
+ (instancetype)new;
- (instancetype)init;
@end

@interface NSOperation : NSObject
+ (instancetype)blockOperationWithBlock:(void (^)(void))block;
@end

@interface NSOperationQueue : NSObject
+ (NSOperationQueue *)mainQueue;
- (void)addOperationWithBlock:(void (^)(void))block;
- (void)addOperation:(NSOperation *)op;
- (void)waitUntilAllOperationsAreFinished;
- (NSInteger)maxConcurrentOperationCount;
- (void)setMaxConcurrentOperationCount:(NSInteger)value;
- (NSUInteger)operationCount;
- (void)suspend;
- (void)resume;
@end
#endif

#endif /* AGENT_E_TEST_H */
