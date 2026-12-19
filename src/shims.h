/*
 * shims.h — libSystem-compatible symbol shims for MacBridge.
 */
#ifndef MB_SHIMS_H
#define MB_SHIMS_H

#include <stdio.h>

/* Initialize host-side data symbols (stdout/stderr/stdin, environ...). */
void mb_shims_init(void);

/* Look up a Mach-O symbol name (with its leading underscore, e.g. "_write").
 * Returns the address of the shim function or data symbol, or NULL. */
void *mb_shim_lookup(const char *name);

/* Provide the guest process name/argv for _NXArgv / ___progname symbols. */
void mb_shims_set_args(int argc, char **argv);

/* Call a libSystem shim by its host address with up to 6 integer/pointer
 * arguments (used by the ARM64 engine to dispatch bound imports).
 * Returns 1 and sets *ret when fn is a registered shim function, 0 otherwise. */
int mb_shim_call(void *fn, const uint64_t args[6], uint64_t *ret);

/* Set when a guest call to exit()/_exit()/abort() was made through a shim;
 * the ARM64 engine polls these after each shim call. */
extern int mb_guest_exit_requested;
extern int mb_guest_exit_code;

#endif
