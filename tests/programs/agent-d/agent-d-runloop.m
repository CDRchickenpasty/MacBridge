#import "AppKit.h"
#include "../arm64_test.h"

extern uint64_t dispatch_get_main_queue(void);
extern uint64_t dispatch_async_f(uint64_t q, uint64_t ctx, uint64_t fn);
extern int mb_appkit_runloop_pump(int wait_ms);

@interface DRunLoopMarker : NSObject
@end
@implementation DRunLoopMarker
@end

static int ran;
static void main_job(void *ctx) {
    (void)ctx;
    ran++;
}

static int ok = 1;
#define CK(cond, tag) do { if (!(cond)) { mb_puts("!" tag "\n"); ok = 0; } } while (0)

int main(void) {
    @autoreleasepool {
        uint64_t q = dispatch_get_main_queue();
        CK(q != 0, "queue");
        dispatch_async_f(q, 0, (uint64_t)(uintptr_t)&main_job);
        (void)mb_appkit_runloop_pump(0);
        CK(ran == 1, "dispatch main queue");
        (void)mb_appkit_runloop_pump(0);
        CK(ran == 1, "no duplicate");
        if (ok) mb_puts("OK agent-d-runloop\n");
        else { mb_puts("FAIL agent-d-runloop\n"); mb_fail("agent-d-runloop", 1); }
    }
    return 0;
}
