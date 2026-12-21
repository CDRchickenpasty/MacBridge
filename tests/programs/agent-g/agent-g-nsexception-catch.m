/*
 * agent-g-nsexception-catch.m — NSException is thrown with @throw, caught
 * by class and remains a usable NSException object (name/reason), and
 * -[NSException raise] throws through objc_exception_throw as well.
 */
#import "../agent-c/objc_test.h"
#include "../arm64_test.h"

int main(void) {
    int got = 0;
    NSException *e = [NSException exceptionWithName:@"CatchName"
                                             reason:@"CatchReason"
                                           userInfo:nil];
    NSString *name = nil;
    @try {
        @throw e;
    } @catch (NSException *caught) {
        name = [caught name];
        got = (caught == e) &&
              [[caught reason] isEqualToString:@"CatchReason"];
    }
    int named = (name != nil) && [name isEqualToString:@"CatchName"];

    int raised = 0;
    NSException *r = [NSException exceptionWithName:@"RaiseName"
                                             reason:@"RaiseReason"
                                           userInfo:nil];
    @try {
        [r raise];
        raised = -1;
    } @catch (NSException *caught) {
        raised = (caught == r) &&
                 [[caught name] isEqualToString:@"RaiseName"];
    }

    if (got && named && raised)
        mb_puts("OK agent-g-nsexception-catch\n");
    else
        mb_fail("nsexception-catch", 1);
    return 0;
}
