#import "objc_test.h"
#include "../arm64_test.h"

/* HFA geometry struct @property synthesis (DC4.1 a): @dynamic CGPoint /
 * CGSize (two doubles) and CGRect (four doubles) properties are
 * synthesized.  The getter is a guest trampoline that returns the HFA in
 * d0..d1 / d0..d3 from a guest-arena slot; the setter is a host IMP that
 * reads the caller's d0..dN from the guest FP snapshot.  NSRange (16-byte
 * integer struct) keeps the DC3.6 struct trampoline (x0/x1, x2/x3).  A
 * non-geometry HFA struct (e.g. {Pair=dd}) stays unsynthesized (the
 * documented residual gap). */

typedef double CGFloat;
typedef struct CGPoint { CGFloat x; CGFloat y; } CGPoint;
typedef struct CGSize { CGFloat width; CGFloat height; } CGSize;
typedef struct CGRect { CGPoint origin; CGSize size; } CGRect;
typedef struct _NSRange { unsigned long location; unsigned long length; } NSRange;
typedef struct Pair { double a; double b; } Pair;

@interface HFABox : NSObject {
    CGPoint _pt;
    CGSize _sz;
    CGRect _frame;
    NSRange _rng;
    Pair _pair;
}
@property (nonatomic, assign) CGPoint pt;
@property (nonatomic, assign) CGSize sz;
@property (nonatomic, assign) CGRect frame;
@property (nonatomic, assign) NSRange rng;
@property (nonatomic, assign) Pair pair;
@end
@implementation HFABox
@dynamic pt;
@dynamic sz;
@dynamic frame;
@dynamic rng;
@dynamic pair;
@end

int main(void) {
    int ok = 1, fail = 0;
#define FAIL(n) do { ok = 0; if (!fail) fail = (n); } while (0)
    @autoreleasepool {
        /* synthesized getters for the geometry HFAs exist */
        if (!class_getInstanceMethod([HFABox class], @selector(pt))) FAIL(1);
        if (!class_getInstanceMethod([HFABox class], @selector(sz))) FAIL(2);
        if (!class_getInstanceMethod([HFABox class], @selector(frame)))
            FAIL(3);
        if (!class_getInstanceMethod([HFABox class], @selector(rng))) FAIL(4);
        if (class_getInstanceMethod([HFABox class], @selector(pair)) != 0)
            FAIL(5);   /* non-geometry HFA stays unsynthesized */

        HFABox *b = [[HFABox alloc] init];
        CGPoint p = b.pt;
        if (p.x != 0.0 || p.y != 0.0) FAIL(6);

        CGPoint np = { 1.5, -2.25 };
        b.pt = np;
        p = b.pt;
        if (p.x != 1.5 || p.y != -2.25) FAIL(7);
        if (np.x != 1.5 || np.y != -2.25) FAIL(8);

        CGSize s = { 3.5, 4.5 };
        b.sz = s;
        s = b.sz;
        if (s.width != 3.5 || s.height != 4.5) FAIL(9);
        CGSize s2 = { -7.25, 8.125 };
        b.sz = s2;
        s = b.sz;
        if (s.width != -7.25 || s.height != 8.125) FAIL(10);

        CGRect r = { { 1.0, 2.0 }, { 3.0, 4.0 } };
        b.frame = r;
        CGRect got = b.frame;
        if (got.origin.x != 1.0 || got.origin.y != 2.0 ||
            got.size.width != 3.0 || got.size.height != 4.0) FAIL(11);
        CGRect r2 = { { -1.5, 2.5 }, { 7.25, 8.75 } };
        b.frame = r2;
        got = b.frame;
        if (got.origin.x != -1.5 || got.origin.y != 2.5 ||
            got.size.width != 7.25 || got.size.height != 8.75) FAIL(12);
        if (r.origin.x != 1.0 || r.size.height != 4.0) FAIL(13);

        NSRange rg = { 10, 20 };
        b.rng = rg;
        NSRange rg2 = b.rng;
        if (rg2.location != 10 || rg2.length != 20) FAIL(14);

        /* second object keeps its own values (no cross-object state) */
        HFABox *c = [[HFABox alloc] init];
        CGPoint cp = { 9.0, 8.0 };
        c.pt = cp;
        CGRect cr = { { 0.5, 0.25 }, { 1.25, 2.5 } };
        c.frame = cr;
        if (b.pt.x != 1.5 || b.pt.y != -2.25) FAIL(15);
        if (c.pt.x != 9.0 || c.pt.y != 8.0) FAIL(16);
        got = c.frame;
        if (got.origin.x != 0.5 || got.origin.y != 0.25 ||
            got.size.width != 1.25 || got.size.height != 2.5) FAIL(17);
        got = b.frame;
        if (got.origin.x != -1.5 || got.size.width != 7.25) FAIL(18);
    }
    [NSObject class];
    if (ok)
        mb_puts("OK objc-hfa-property\n");
    else
        mb_fail("objc-hfa-property", fail ? fail : 99);
    return 0;
}
