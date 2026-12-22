#import "AppKit.h"
#include "../arm64_test.h"

@interface DMenuMarker : NSObject
@end
@implementation DMenuMarker
@end

static int ok = 1;
#define CK(cond, tag) do { if (!(cond)) { mb_puts("!" tag "\n"); ok = 0; } } while (0)

int main(void) {
    @autoreleasepool {
        NSMenu *menu = [[NSMenu alloc] initWithTitle:@"Main"];
        CK(menu != nil, "menu");
        CK([[menu title] isEqualToString:@"Main"], "title");
        [menu setTitle:@"Menu"];
        CK([[menu title] isEqualToString:@"Menu"], "sett");
        NSMenuItem *one = [menu addItemWithTitle:@"One"
                                         action:@selector(click:)
                                  keyEquivalent:@"1"];
        NSMenuItem *two = [menu addItemWithTitle:@"Two"
                                         action:(SEL)0
                                  keyEquivalent:@""];
        CK(one != nil && two != nil, "items");
        CK([menu numberOfItems] == 2, "count");
        CK([menu itemAtIndex:0] == one, "at0");
        CK([menu itemAtIndex:1] == two, "at1");
        CK([[one title] isEqualToString:@"One"], "one title");
        [one setTitle:@"Uno"];
        CK([[one title] isEqualToString:@"Uno"], "one set");
        CK([one action] == @selector(click:), "one action");
        [one setAction:@selector(other:)];
        CK([one action] == @selector(other:), "one set action");
        [one setEnabled:NO];
        CK([one isEnabled] == 0, "one disabled");
        NSMenu *sub = [[NSMenu alloc] initWithTitle:@"Sub"];
        [one setSubmenu:sub];
        CK([one submenu] == sub, "submenu");
        [menu removeAllItems];
        CK([menu numberOfItems] == 0, "removed");
        if (ok) mb_puts("OK agent-d-menu\n");
        else { mb_puts("FAIL agent-d-menu\n"); mb_fail("agent-d-menu", 1); }
    }
    return 0;
}
