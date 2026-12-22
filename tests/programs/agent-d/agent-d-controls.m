#import "AppKit.h"
#include "../arm64_test.h"

/* Non-empty __objc_classlist installs the AppKit ObjC bridge. */
@interface DControlsMarker : NSObject
@end
@implementation DControlsMarker
@end

@interface DControlTarget : NSObject <NSTextFieldDelegate> {
@public
    int clicks;
    int changes;
}
- (void)buttonClicked:(id)sender;
- (void)controlTextDidChange:(id)notification;
@end
@implementation DControlTarget
- (instancetype)init {
    self = [super init];
    if (self) { clicks = 0; changes = 0; }
    return self;
}
- (void)buttonClicked:(id)sender {
    (void)sender;
    clicks++;
}
- (void)controlTextDidChange:(id)notification {
    (void)notification;
    changes++;
}
@end

static int ok = 1;
#define CK(cond, tag) do { if (!(cond)) { mb_puts("!" tag "\n"); ok = 0; } } while (0)

int main(void) {
    @autoreleasepool {
        DControlTarget *target = [[DControlTarget alloc] init];
        CK(target != nil, "target");
        NSButton *b = [NSButton buttonWithTitle:@"Click"
                                        target:target
                                        action:@selector(buttonClicked:)];
        CK(b != nil, "button");
        CK([[b title] isEqualToString:@"Click"], "button title");
        CK([b target] == target, "button target");
        CK([b action] == @selector(buttonClicked:), "button action");
        CK([b isEnabled] != 0, "button enabled");
        [b performClick:nil];
        CK(target->clicks == 1, "button click");
        [b setEnabled:NO];
        CK([b isEnabled] == 0, "button disable");
        [b performClick:nil];
        CK(target->clicks == 1, "button disabled click");

        NSTextField *f = [[NSTextField alloc]
            initWithFrame:NSMakeRect(0, 0, 160, 24)];
        CK(f != nil, "field");
        [f setEditable:YES];
        CK([f isEditable] != 0, "field editable");
        [f setDelegate:target];
        CK([f delegate] == target, "field delegate");
        [f setStringValue:@"abc"];
        CK([[f stringValue] isEqualToString:@"abc"], "field value");
        CK(target->changes == 1, "field delegate callback");

        NSTextView *tv = [[NSTextView alloc]
            initWithFrame:NSMakeRect(0, 0, 160, 40)];
        CK(tv != nil, "textview");
        [tv setString:@"tv text"];
        CK([[tv string] isEqualToString:@"tv text"], "textview value");
        [tv setEditable:YES];
        CK([tv isEditable] != 0, "textview editable");

        NSAlert *a = [[NSAlert alloc] init];
        CK(a != nil, "alert");
        [a setMessageText:@"Alert title"];
        [a setInformativeText:@"Alert body"];
        CK([[a messageText] isEqualToString:@"Alert title"], "alert message");
        CK([[a informativeText] isEqualToString:@"Alert body"], "alert info");
        CK([a addButtonWithTitle:@"OK"] == 1, "alert button");
        CK([a runModal] == 1, "alert modal");

        NSWindow *w = [[NSWindow alloc]
            initWithContentRect:NSMakeRect(20, 20, 320, 200)
                      styleMask:NSWindowStyleMaskTitled
                        backing:NSBackingStoreBuffered defer:NO];
        CK(w != nil, "window");
        NSWindowController *wc = [[NSWindowController alloc]
            initWithWindow:w];
        CK(wc != nil, "controller");
        CK([wc window] == w, "controller window");
        [wc showWindow:nil];
        [wc close];
        CK([w isVisible] == 0, "controller close");

        NSPanel *p = [[NSPanel alloc]
            initWithContentRect:NSMakeRect(20, 20, 200, 120)
                      styleMask:NSWindowStyleMaskTitled
                        backing:NSBackingStoreBuffered defer:NO];
        CK(p != nil, "panel");
        [p setFloatingPanel:YES];
        CK([p isFloatingPanel] != 0, "panel floating");
        [p close];

        NSScrollView *sv = [[NSScrollView alloc]
            initWithFrame:NSMakeRect(0, 0, 120, 80)];
        CK(sv != nil, "scroll");
        [sv setHasVerticalScroller:YES];
        CK([sv hasVerticalScroller] != 0, "scroll flag");
        NSTextView *doc = [[NSTextView alloc]
            initWithFrame:NSMakeRect(0, 0, 120, 80)];
        [sv setDocumentView:doc];
        CK([sv documentView] == doc, "scroll doc");

        NSProgressIndicator *pi = [[NSProgressIndicator alloc]
            initWithFrame:NSMakeRect(0, 0, 120, 12)];
        CK(pi != nil, "progress");
        [pi setMinValue:0.0];
        [pi setMaxValue:100.0];
        [pi setDoubleValue:50.0];
        CK([pi minValue] == 0.0, "progress min");
        CK([pi maxValue] == 100.0, "progress max");
        CK([pi doubleValue] == 50.0, "progress value");
        [pi setIndeterminate:YES];
        CK([pi isIndeterminate] != 0, "progress indet");

        NSTabView *tab = [[NSTabView alloc]
            initWithFrame:NSMakeRect(0, 0, 160, 80)];
        CK(tab != nil, "tabview");
        NSTabViewItem *it1 = [[NSTabViewItem alloc] initWithIdentifier:nil];
        NSTabViewItem *it2 = [[NSTabViewItem alloc] initWithIdentifier:nil];
        [it1 setLabel:@"One"];
        [it2 setLabel:@"Two"];
        NSView *v1 = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 160, 80)];
        NSView *v2 = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 160, 80)];
        [it1 setView:v1];
        [it2 setView:v2];
        [tab addTabViewItem:it1];
        [tab addTabViewItem:it2];
        CK([tab numberOfTabViewItems] == 2, "tab count");
        CK([tab indexOfTabViewItem:it2] == 1, "tab index");
        CK([[it1 label] isEqualToString:@"One"], "tab label");
        [tab selectTabViewItemAtIndex:1];

        if (ok) mb_puts("OK agent-d-controls\n");
        else {
            mb_puts("FAIL agent-d-controls\n");
            mb_fail("agent-d-controls", 1);
        }
    }
    return 0;
}
