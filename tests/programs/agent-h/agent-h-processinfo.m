#import "foundation_io_test.h"
#include "../arm64_test.h"

int main(void) {
    @autoreleasepool {
        NSProcessInfo *p1 = [NSProcessInfo processInfo];
        NSProcessInfo *p2 = [NSProcessInfo processInfo];
        int single_ok = (p1 != nil && p1 == p2);

        NSString *name = [p1 processName];
        int name_ok = (name != nil &&
                       [name isEqualToString:@"agent-h-processinfo"]);

        int pid = [p1 processIdentifier];
        int pid_ok = (pid > 0);

        NSArray *args = [p1 arguments];
        int args_ok = (args != nil && [args count] >= 1 &&
                       [args objectAtIndex:0] != nil &&
                       [[args objectAtIndex:0] isKindOfClass:[NSString class]]);

        NSDictionary *env = [p1 environment];
        NSString *ev = nil;
        if (env) ev = (NSString *)[env objectForKey:@"MB_AGENT_H_ENV"];
        int env_ok = (env != nil && ev != nil &&
                      [ev isEqualToString:@"1"]);

        if (single_ok && name_ok && pid_ok && args_ok && env_ok)
            mb_pass("agent-h-processinfo");
        else {
            mb_puts("dbg processinfo single=");
            mb_puts((char[]){ '0' + (int)(single_ok != 0), 0 });
            mb_puts(" name=");
            mb_puts((char[]){ '0' + (int)(name_ok != 0), 0 });
            mb_puts(" pid=");
            mb_puts((char[]){ '0' + (int)(pid_ok != 0), 0 });
            mb_puts(" args=");
            mb_puts((char[]){ '0' + (int)(args_ok != 0), 0 });
            mb_puts(" env=");
            mb_puts((char[]){ '0' + (int)(env_ok != 0), '\n', 0 });
            mb_fail("agent-h-processinfo", 1);
        }
    }
    return 0;
}
