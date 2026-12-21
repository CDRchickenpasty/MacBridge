/*
 * agent_e_main.c — .bss-resident main stack trampoline for the agent-e guest
 * tests.
 *
 * mb_a64_run() replaces the process-wide stack-bounds window whenever a
 * dispatch worker runs, so main's stack lives in .bss (inside the mapped
 * __DATA image segment) and stays valid for mem_ok() afterwards.  Same
 * technique as tests/programs/agent-a/agent_a_thread_test.h.
 */
static unsigned char ae_main_stack[131072] __attribute__((used, aligned(16)));

extern int ae_main(void);

__attribute__((naked, used)) int main(void) {
    __asm__ volatile(
        "adrp x9, _ae_main_stack@PAGE\n"
        "add x9, x9, _ae_main_stack@PAGEOFF\n"
        "movz x10, #2, lsl #16\n"
        "add x9, x9, x10\n"
        "add sp, x9, #0\n"
        "stp x29, x30, [sp, #-16]!\n"
        "bl _ae_main\n"
        "ldp x29, x30, [sp], #16\n"
        "ret\n");
}
