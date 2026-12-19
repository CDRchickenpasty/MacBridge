/*
 * arm64.h — AArch64 (Apple Silicon) instruction execution engine for MacBridge.
 *
 * Executes ARM64 Mach-O code on x86-64 Linux via userspace decoding of
 * AArch64 instructions (interpreter backend; x86-64 dynamic recompilation is
 * the next stage of the same engine). Host shim calls and Darwin syscalls are
 * dispatched from here.
 */
#ifndef MB_ARM64_H
#define MB_ARM64_H

#include <stdint.h>
#include <stddef.h>
#include "dyld.h"

/* Run ctx->img (must be an ARM64 Mach-O image). Sets *exit_code to the guest
 * exit status. Returns MB_OK or an MB_ERR_* code with `err` filled. */
int mb_a64_run(mb_link_ctx_t *ctx, int argc, char **argv, char **envp,
               int verbose, int *exit_code, char *err, size_t errlen);

#endif
