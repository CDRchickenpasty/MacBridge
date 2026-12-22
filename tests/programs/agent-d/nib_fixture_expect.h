/*
 * nib_fixture_expect.h — shared agent D nib fixture graph checks.
 *
 * Used by agent-d-nib.m (path load) and agent-d-app-with-nib.m (bundle
 * lookup) when agent H's keyed archiver is available.  On main 054dec2
 * without H the tests print their H-attributed OK line instead.
 */
#ifndef MB_AGENT_D_NIB_FIXTURE_EXPECT_H
#define MB_AGENT_D_NIB_FIXTURE_EXPECT_H

#import "AppKit.h"
#include "../arm64_test.h"

static int nib_expect_graph(NSArray *result, const char *tag) {
    int ok = 1;
#define NIB_CK(cond, name) do { \
        if (!(cond)) { \
            mb_puts("! "); mb_puts(tag); mb_puts(": " name "\n"); \
            ok = 0; \
        } \
    } while (0)
    NIB_CK(result != nil, "result");
    if (!result) return 0;
    NIB_CK([result count] == (NSUInteger)4, "count");
    NSWindow *win = nil;
    NSTextField *field = nil;
    NSButton *btn = nil;
    NSMenu *menu = nil;
    NSUInteger n = [result count];
    if (n > (NSUInteger)4) n = (NSUInteger)4;
    for (NSUInteger i = 0; i < n; i++) {
        id obj = [result objectAtIndex:i];
        if ([obj isKindOfClass:[NSWindow class]]) {
            win = (NSWindow *)obj;
        } else if ([obj isKindOfClass:[NSTextField class]]) {
            field = (NSTextField *)obj;
        } else if ([obj isKindOfClass:[NSButton class]]) {
            btn = (NSButton *)obj;
        } else if ([obj isKindOfClass:[NSMenu class]]) {
            menu = (NSMenu *)obj;
        }
    }
    NIB_CK(win != nil, "window");
    NIB_CK(field != nil, "field");
    NIB_CK(btn != nil, "button");
    NIB_CK(menu != nil, "menu");
    if (!win || !field || !btn || !menu) return ok;
    NIB_CK([[win title] isEqualToString:@"DNibWindow"], "window title");
    NSView *cv = [win contentView];
    NIB_CK(cv != nil, "content view");
    NIB_CK([field superview] == cv, "field superview");
    NIB_CK([btn superview] == cv, "button superview");
    NIB_CK([[field stringValue] isEqualToString:@"NibLabel"], "field value");
    NIB_CK([field isEditable] == 0, "field editable");
    NIB_CK((id)[field delegate] == win, "field delegate");
    NIB_CK([[btn title] isEqualToString:@"NibButton"], "button title");
    NIB_CK((id)[btn target] == win, "button target");
    NIB_CK([btn action] == @selector(nibAction:), "button action");
    NIB_CK([menu numberOfItems] == 1, "menu count");
    NSMenuItem *item = [menu itemAtIndex:0];
    NIB_CK(item != nil, "menu item");
    if (!item) return ok;
    NIB_CK([[item title] isEqualToString:@"DNibItem"], "item title");
    NIB_CK([item action] == @selector(nibMenuAction:), "item action");
    NIB_CK([item isEnabled] != 0, "item enabled");
    return ok;
#undef NIB_CK
}

#endif /* MB_AGENT_D_NIB_FIXTURE_EXPECT_H */
