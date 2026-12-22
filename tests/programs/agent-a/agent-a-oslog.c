/*
 * agent-a-oslog.c — guest test: os_log family shims (Wave 3).
 *
 * Calls _os_log_create, _os_log, _os_log_with_type, _os_log_impl and
 * _os_log_error_impl (stack-slot varargs, %{public}@ handling) and
 * references the _os_log_default data symbol (its GOT address must
 * resolve; it is not dereferenced because the host variable lives
 * outside guest memory).  The runner asserts the emitted "mb-oslog: ..."
 * stderr lines.  Prints "OK agent-a-oslog" on success.
 */
#include "agent_a_test.h"

extern void *os_log_create(const char *subsystem, const char *category);
extern void os_log(void *log, const char *format, ...);
extern void os_log_with_type(void *log, unsigned char type,
                             const char *format, ...);
extern void os_log_impl(void *dso, void *log, const char *format,
                        const unsigned char *buf, unsigned int size);
extern void os_log_error_impl(void *dso, void *log, const char *format,
                              const unsigned char *buf, unsigned int size);
extern void *os_log_default;

static const char *const kName = "agent-a-oslog";

int main(void) {
    void *log = os_log_create("com.example.sub", "cat");
    if (!log) aa_fail(kName, 1);
    void **volatile def_addr = &os_log_default;
    if (!def_addr) aa_fail(kName, 2);

    os_log(log, "hello %d %s", 42, "world");
    os_log_with_type(log, 16, "error %{public}s %d", "boom", 7);
    os_log_with_type(log, 2, "debug %@", "obj");
    os_log_impl(0, log, "impl %{public}@ unchanged", 0, 0);
    os_log_error_impl(0, log, "impl error", 0, 0);
    os_log(0, "percent %% and float %.2f", 1.5);
    return aa_pass(kName);
}
