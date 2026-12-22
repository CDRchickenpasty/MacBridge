#import "foundation_io_test.h"
#include "../arm64_test.h"

static int g_fires = 0;
static int g_timer_nonnull = 0;

@interface HTTimerTarget : NSObject
- (void)timerFired:(NSTimer *)timer;
@end

@implementation HTTimerTarget
- (void)timerFired:(NSTimer *)timer {
    g_fires++;
    g_timer_nonnull = (timer != nil);
}
@end

int main(void) {
    @autoreleasepool {
        HTTimerTarget *target = [[HTTimerTarget alloc] init];
        NSNumber *info = [NSNumber numberWithLongLong:7];

        NSTimer *t = [NSTimer timerWithTimeInterval:0.5
                                             target:target
                                           selector:@selector(timerFired:)
                                           userInfo:info
                                            repeats:NO];
        int props_ok = (t != nil && [t timeInterval] == 0.5 &&
                        [t isValid] == 1 &&
                        [[t userInfo] longLongValue] == 7 &&
                        g_fires == 0);
        if (t) [t fire];
        int fire_ok = (g_fires == 1 && g_timer_nonnull == 1 &&
                       [t isValid] == 0);
        if (t) [t fire];
        fire_ok = fire_ok && (g_fires == 1);

        NSTimer *t2 = [NSTimer timerWithTimeInterval:0.1
                                              target:target
                                            selector:@selector(timerFired:)
                                            userInfo:nil
                                             repeats:YES];
        int repeat_ok = (t2 != nil && [t2 isValid] == 1);
        if (t2) [t2 fire];
        repeat_ok = repeat_ok && (g_fires == 2) && [t2 isValid] == 1;
        if (t2) [t2 fire];
        repeat_ok = repeat_ok && (g_fires == 3);
        if (t2) [t2 invalidate];
        repeat_ok = repeat_ok && ([t2 isValid] == 0);
        if (t2) [t2 fire];
        repeat_ok = repeat_ok && (g_fires == 3);

        NSTimer *t3 = [NSTimer scheduledTimerWithTimeInterval:0.05
                                                       target:target
                                                     selector:@selector(timerFired:)
                                                     userInfo:nil
                                                      repeats:NO];
        int sched_ok = (t3 != nil && [t3 isValid] == 1);
        if (t3) [t3 fire];
        sched_ok = sched_ok && (g_fires == 4) && ([t3 isValid] == 0);

        NSTimer *t4 = [NSTimer timerWithTimeInterval:0.2
                                              target:target
                                            selector:@selector(timerFired:)
                                            userInfo:nil
                                             repeats:YES];
        int runloop_ok = (t4 != nil && [t4 isValid] == 1);
        if (t4) {
            [[NSRunLoop currentRunLoop] addTimer:t4
                                          forMode:@"NSDefaultRunLoopMode"];
            [t4 fire];
            runloop_ok = runloop_ok && (g_fires == 5) && ([t4 isValid] == 1);
            [t4 invalidate];
            runloop_ok = runloop_ok && ([t4 isValid] == 0);
        }

        NSTimer *bad = [NSTimer timerWithTimeInterval:-1.0
                                               target:target
                                             selector:@selector(timerFired:)
                                             userInfo:nil
                                              repeats:NO];
        int bad_ok = (bad == nil);

        if (props_ok && fire_ok && repeat_ok && sched_ok && runloop_ok && bad_ok)
            mb_pass("agent-h-timer");
        else {
            mb_puts("dbg timer props=");
            mb_puts((char[]){ '0' + (int)(props_ok != 0), 0 });
            mb_puts(" fire=");
            mb_puts((char[]){ '0' + (int)(fire_ok != 0), 0 });
            mb_puts(" repeat=");
            mb_puts((char[]){ '0' + (int)(repeat_ok != 0), 0 });
            mb_puts(" sched=");
            mb_puts((char[]){ '0' + (int)(sched_ok != 0), 0 });
            mb_puts(" runloop=");
            mb_puts((char[]){ '0' + (int)(runloop_ok != 0), 0 });
            mb_puts(" bad=");
            mb_puts((char[]){ '0' + (int)(bad_ok != 0), '\n', 0 });
            mb_fail("agent-h-timer", 1);
        }
    }
    return 0;
}
