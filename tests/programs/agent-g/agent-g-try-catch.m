/*
 * agent-g-try-catch.m — @try/@catch basics: no-throw path, typed catch,
 * catch ordering and a non-matching catch clause.
 */
#import "../agent-c/objc_test.h"
#include "../arm64_test.h"

__attribute__((noinline)) static int no_throw(void) {
    int x = 0;
    @try {
        x = 7;
    } @catch (id e) {
        (void)e;
        x = 0;
    }
    return x;
}

__attribute__((noinline)) static int typed_first(NSException *e) {
    int x = 0;
    @try {
        @throw e;
    } @catch (NSException *caught) {
        x = (caught == e) ? 1 : 0;
    } @catch (id other) {
        (void)other;
        x = 2;
    }
    return x;
}

__attribute__((noinline)) static int id_first(NSException *e) {
    int x = 0;
    @try {
        @throw e;
    } @catch (id all) {
        x = (all == e) ? 3 : 0;
    } @catch (NSException *caught) {
        (void)caught;
        x = 4;
    }
    return x;
}

__attribute__((noinline)) static int skip_to_id(NSError *err) {
    int x = 0;
    @try {
        @throw err;
    } @catch (NSException *caught) {
        (void)caught;
        x = 5;
    } @catch (id obj) {
        x = (obj == err) ? 6 : 0;
    }
    return x;
}

int main(void) {
    NSException *e = [NSException exceptionWithName:@"Multi"
                                             reason:@"order"
                                           userInfo:nil];
    NSError *err = [NSError errorWithDomain:@"TestDomain" code:9 userInfo:nil];
    int a = no_throw();
    int b = typed_first(e);
    int c = id_first(e);
    int d = skip_to_id(err);
    if (a == 7 && b == 1 && c == 3 && d == 6) {
        mb_puts("OK agent-g-try-catch\n");
    } else {
        mb_puts("FAIL try-catch a=");
        mb_puts((char[]){ (char)('0' + a), 0 });
        mb_puts(" b=");
        mb_puts((char[]){ (char)('0' + b), 0 });
        mb_puts(" c=");
        mb_puts((char[]){ (char)('0' + c), 0 });
        mb_puts(" d=");
        mb_puts((char[]){ (char)('0' + d), '\n', 0 });
        mb_exit(1);
    }
    return 0;
}
