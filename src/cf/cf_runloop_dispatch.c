/*
 * cf_runloop_dispatch.c — Wave 3 run-loop / libdispatch wiring (DD3.6).
 *
 * E's mb_dispatch_main_queue_pump() is already in main 054dec2
 * (src/mb_dispatch.h).  This D-owned CFRunLoop source helper drains it
 * alongside CFRunLoop timers/fd sources (the X11 fd is registered by
 * NSApplication_run).  No E file is edited and no worker thread is created.
 *
 * Compiled by ns_appkit_classes.c through the MB_WAVE3_UNITY include; a
 * standalone wildcard build sees an empty translation unit.
 */
#ifdef MB_WAVE3_UNITY
#define _GNU_SOURCE
#include "../mb_appkit.h"
#include "../mb_cf.h"
#include "../mb_dispatch.h"

#include <stdint.h>

#include "../appkit/ns_appkit_internal.h"

int mb_appkit_runloop_pump(int wait_ms) {
    int items = 0;
    /* Drain anything Xlib already buffered (e.g. ConfigureNotify consumed
     * during a synchronous X call) before waiting on the connection fd. */
    if (mb_x11_is_open()) mb_x11_pump();
    /* Drain the main dispatch queue before and after the CFRunLoop turn. */
    items += mb_dispatch_main_queue_pump();
    CFTimeInterval seconds;
    if (wait_ms < 0)
        seconds = 0.02; /* bounded poll: lets main-queue/fd/timer work run */
    else
        seconds = (CFTimeInterval)wait_ms / 1000.0;
    if (seconds > 10.0) seconds = 10.0;
    /* CFRunLoop timers (NSTimer when H Wave 3 merges), fd sources
     * (including the X11 connection fd) and the self-pipe are serviced here. */
    (void)CFRunLoopRunInMode(kCFRunLoopDefaultMode, seconds, 0);
    if (mb_x11_is_open()) mb_x11_pump();
    items += mb_dispatch_main_queue_pump();
    return items;
}
#endif /* MB_WAVE3_UNITY */
