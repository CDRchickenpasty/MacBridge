#import "AppKit.h"
#include "../arm64_test.h"
#include "../../../src/mb_cg.h"

@interface DDrawMarker : NSObject
@end
@implementation DDrawMarker
@end

@interface DDrawView : NSView {
@public
    int drew;
    int cw;
    int ch;
}
@end
@implementation DDrawView
- (instancetype)initWithFrame:(NSRect)frame {
    self = [super initWithFrame:frame];
    if (self) { drew = 0; cw = 0; ch = 0; }
    return self;
}
- (void)drawRect:(NSRect)dirtyRect {
    (void)dirtyRect;
    CGContextRef ctx = (CGContextRef)mb_appkit_current_cg_context();
    if (ctx) {
        CGRect r = CGRectMake(0, 0, 32, 32);
        CGContextSetRGBFillColor(ctx, &(CGColorComponents){ 1, 0, 0, 1 });
        CGContextFillRect(ctx, &r);
        cw = (int)CGContextGetWidth(ctx);
        ch = (int)CGContextGetHeight(ctx);
        drew = 1;
    }
}
@end

static int ok = 1;
#define CK(cond, tag) do { if (!(cond)) { mb_puts("!" tag "\n"); ok = 0; } } while (0)

int main(void) {
    @autoreleasepool {
        NSApplication *app = [NSApplication sharedApplication];
        CK(app != nil, "app");
        NSWindow *w = [[NSWindow alloc]
            initWithContentRect:NSMakeRect(40, 40, 200, 140)
                      styleMask:NSWindowStyleMaskTitled
                        backing:NSBackingStoreBuffered defer:NO];
        CK(w != nil, "window");
        DDrawView *v = [[DDrawView alloc]
            initWithFrame:NSMakeRect(0, 0, 200, 140)];
        CK(v != nil, "view");
        CK([v superview] == nil, "view super nil");
        [w setContentView:v];
        CK([w contentView] == v, "content view");
        [w makeKeyAndOrderFront:nil];
        [v setNeedsDisplay:YES];
        CK(v->drew == 1, "drawRect CG");
        CK(v->cw == 200 && v->ch == 140, "CG context size");
        [w close];
        if (ok) mb_puts("OK agent-d-drawrect\n");
        else { mb_puts("FAIL agent-d-drawrect\n"); mb_fail("agent-d-drawrect", 1); }
    }
    return 0;
}
