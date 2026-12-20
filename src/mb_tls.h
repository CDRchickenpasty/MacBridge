/*
 * mb_tls.h — per-thread TLS block lifecycle for MacBridge (agent A).
 *
 * Two related facilities share one per-thread store:
 *
 * 1. Pointer-keyed per-thread storage (mb_thread_local_*).  Keys are opaque
 *    pointers: Darwin Mach-O TLV descriptors (for __thread / _Thread_local
 *    variables) and internal handles.  mb_thread_local_alloc() lazily creates
 *    zero-initialised storage for the calling thread.
 *
 * 2. Darwin pthread keys (mb_tls_key_*), exposed to guest code as
 *    pthread_key_create / getspecific / setspecific / key_delete.  Destructors
 *    are guest ARM64 function pointers and are invoked at thread exit through
 *    the guest-call bridge registered with mb_tls_set_guest_call().
 *
 * Darwin __thread layout: clang emits a 24-byte TLV descriptor in
 * (__DATA,__thread_vars) {thunk, key, offset}; the thunk is bound to
 * __tlv_bootstrap and called with x0 = descriptor address.  The linker stores
 * in `offset` the variable's offset from the start of the image's contiguous
 * thread-local data area (__thread_data + __thread_bss).  mb_tlv_bootstrap()
 * returns the calling thread's copy of that area + offset, matching
 * dyld's _tlv_get_addr() without needing MRS TPIDRRO_EL0 in the engine.
 */
#ifndef MB_TLS_H
#define MB_TLS_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Process-wide TLS subsystem init; also prepares the main thread's TLS state.
 * Idempotent.  Every other API lazily calls this as needed, so main.c does
 * not have to call it before guest code runs. */
int mb_tls_init(void);

/* Tear down the calling thread's TLS state: run pending key destructors
 * (up to 4 iterations) through the registered guest-call bridge, free all
 * per-thread storage, and clear the thread's TLS slot.  Safe to call when no
 * state exists. */
void mb_tls_teardown(void);

/* Per-thread pointer-keyed storage.  mb_thread_local_alloc returns zeroed
 * storage of `size` bytes for `key`, creating it on first use; if the key
 * already has storage it is returned unchanged.  mb_thread_local_get returns
 * NULL when absent.  mb_thread_local_set stores `value` for `key` (creating a
 * size-0 entry when needed); returns 0 or -1. */
void *mb_thread_local_alloc(const void *key, size_t size);
void *mb_thread_local_get(const void *key);
int   mb_thread_local_set(const void *key, void *value);

/* Per-thread initialisation for newly created threads (used by thread.c). */
int mb_tls_thread_begin(void);

/* Darwin __thread TLV bootstrap: `descriptor` is the guest address of the
 * 24-byte TLV descriptor ({thunk, key, offset}).  Returns the calling
 * thread's variable address (area copy + offset), or NULL when the descriptor
 * is not part of a recognised image TLV area. */
void *mb_tlv_bootstrap(const void *descriptor);

/* Register the guest-call bridge used to run guest ARM64 key destructors.
 * thread.c calls this with its engine bridge. */
void mb_tls_set_guest_call(void (*call)(void *ctx, uint64_t pc, void *arg),
                           void *ctx);

/* Register the guest-visible TLV area allocator (thread.c).  Returns 0 and
 * sets *out to a copy of the image TLV area that lies inside the current
 * guest thread's synthetic image segment; returns -1 when the caller is the
 * main image thread (which uses the image TLV area directly). */
void mb_tls_set_area_alloc(int (*alloc)(size_t size, void **out));

/* Darwin guest ABI bridge for the TLV descriptor thunk (Mach-O symbol
 * __tlv_bootstrap): argument is the guest address of the 24-byte TLV
 * descriptor; returns the guest address of the per-thread variable copy. */
uint64_t mb_darwin_tlv_bootstrap(uint64_t descriptor);

/* Darwin pthread-key API used by the guest ABI bridges in thread.c.
 * Keys are 32-bit ids; destructor is a guest ARM64 function pointer (0 for
 * none).  getspecific returns 0 and stores the value (NULL when unset). */
int mb_tls_key_create(uint32_t *key_out, void (*guest_destructor)(void *));
int mb_tls_key_delete(uint32_t key);
int mb_tls_getspecific(uint32_t key, void **value_out);
int mb_tls_setspecific(uint32_t key, void *value);

/* Per-thread self pointer (MacBridge-private syscalls __thread_self /
 * __thread_set_self); defaults to the host pthread identity. */
uint64_t mb_tls_get_self(void);
void     mb_tls_set_self(uint64_t value);

#ifdef __cplusplus
}
#endif

#endif /* MB_TLS_H */
