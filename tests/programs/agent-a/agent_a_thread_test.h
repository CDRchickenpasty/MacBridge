/*
 * agent_a_thread_test.h — thread test entry with an image-resident stack.
 *
 * mb_a64_run() reallocates the engine's single global stack-bounds window
 * whenever a guest thread starts.  Main's stack therefore lives in .bss
 * (inside the mapped __DATA image segment) so its accesses stay valid for
 * mem_ok() after workers run.  main() is a naked trampoline that switches SP
 * to the top of the .bss stack and calls aa_main().
 */
#ifndef AGENT_A_THREAD_TEST_H
#define AGENT_A_THREAD_TEST_H

#include "agent_a_test.h"

static unsigned char aa_main_stack[65536] __attribute__((used, aligned(16)));

int aa_main(void);

__attribute__((naked, used)) int main(void) {
    __asm__ volatile(
        "adrp x9, _aa_main_stack@PAGE\n"
        "add x9, x9, _aa_main_stack@PAGEOFF\n"
        "movz x10, #1, lsl #16\n"
        "add x9, x9, x10\n"
        "add sp, x9, #0\n"
        "stp x29, x30, [sp, #-16]!\n"
        "bl _aa_main\n"
        "ldp x29, x30, [sp], #16\n"
        "ret\n");
}

#endif
