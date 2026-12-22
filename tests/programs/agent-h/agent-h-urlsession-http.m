#import "foundation_io_test.h"
#include "../arm64_test.h"

static int url_bytes_eq(NSData *d, const char *s, NSUInteger n) {
    if (!d || [d length] != n) return 0;
    const unsigned char *b = (const unsigned char *)[d bytes];
    if (!b) return 0;
    for (NSUInteger i = 0; i < n; i++)
        if (b[i] != (unsigned char)s[i]) return 0;
    return 1;
}

int main(void) {
    @autoreleasepool {
        const char *base_c = getenv("MB_AGENT_H_HTTP_URL");
        if (!base_c) mb_fail("agent-h-urlsession-http", 1);
        NSString *base = [NSString stringWithUTF8String:base_c];
        NSString *okstr = [NSString stringWithFormat:@"%@/agent-h-ok", base];
        NSURL *url = [NSURL URLWithString:okstr];
        int url_ok = (url != nil && [[url scheme] isEqualToString:@"http"] &&
                      [url host] != nil && [url port] != nil &&
                      [[url port] longLongValue] > 0 &&
                      [[url path] isEqualToString:@"/agent-h-ok"] &&
                      [url isFileURL] == 0 &&
                      [[url absoluteString] isEqualToString:okstr]);
        int bad_url_ok = ([NSURL URLWithString:@"not a url"] == nil &&
                          [NSURL URLWithString:@"http:///nohost"] == nil);

        NSURLSession *session = [NSURLSession sharedSession];
        NSURLSession *session2 = [NSURLSession sharedSession];
        int session_ok = (session != nil && session == session2);

        __block int called = 0;
        __block NSData *got = nil;
        __block NSURLResponse *gotresp = nil;
        __block NSError *goterr = nil;
        NSURLSessionTask *task = [session
            dataTaskWithURL:url
          completionHandler:^(NSData *data, NSURLResponse *response,
                              NSError *error) {
            called++;
            got = data;
            gotresp = response;
            goterr = error;
        }];
        int task_ok = (task != nil &&
                       [task state] == NSURLSessionTaskStateSuspended &&
                       called == 0);
        if (task) [task resume];
        int get_ok = (task_ok && called == 1 && goterr == nil &&
                      url_bytes_eq(got, "agent-h-ok", 10) &&
                      gotresp != nil &&
                      [gotresp isKindOfClass:[NSHTTPURLResponse class]] &&
                      [(NSHTTPURLResponse *)gotresp statusCode] == 200 &&
                      [[(NSHTTPURLResponse *)gotresp
                          valueForHTTPHeaderField:@"X-Agent-H"]
                          isEqualToString:@"yes"] &&
                      [[gotresp MIMEType] isEqualToString:@"text/plain"] &&
                      [task state] == NSURLSessionTaskStateCompleted &&
                      [task response] != nil && [task error] == nil);

        called = 0; got = nil; gotresp = nil; goterr = nil;
        NSString *missing = [NSString stringWithFormat:@"%@/missing", base];
        NSURLSessionTask *t404 = [session
            dataTaskWithURL:[NSURL URLWithString:missing]
          completionHandler:^(NSData *data, NSURLResponse *response,
                              NSError *error) {
            called++;
            got = data;
            gotresp = response;
            goterr = error;
        }];
        if (t404) [t404 resume];
        int notfound_ok = (called == 1 && goterr == nil && gotresp != nil &&
                           [gotresp isKindOfClass:[NSHTTPURLResponse class]] &&
                           [(NSHTTPURLResponse *)gotresp statusCode] == 404);

        called = 0; got = nil; gotresp = nil; goterr = nil;
        NSMutableURLRequest *post =
            (NSMutableURLRequest *)[NSMutableURLRequest requestWithURL:url];
        NSString *posturl = [NSString stringWithFormat:@"%@/agent-h-post",
                                                              base];
        [post setURL:[NSURL URLWithString:posturl]];
        [post setHTTPMethod:@"POST"];
        [post setHTTPBody:[NSData dataWithBytes:"ping" length:4]];
        [post setValue:@"text/plain" forHTTPHeaderField:@"X-Test"];
        NSURLSessionTask *tpost = [session
            dataTaskWithRequest:post
              completionHandler:^(NSData *data, NSURLResponse *response,
                                  NSError *error) {
            called++;
            got = data;
            gotresp = response;
            goterr = error;
        }];
        if (tpost) [tpost resume];
        int post_ok = (called == 1 && goterr == nil && gotresp != nil &&
                       [(NSHTTPURLResponse *)gotresp statusCode] == 200 &&
                       url_bytes_eq(got, "ping", 4) &&
                       [[(NSHTTPURLResponse *)gotresp
                           valueForHTTPHeaderField:@"X-Agent-H"]
                           isEqualToString:@"yes"]);

        called = 0; got = nil; gotresp = nil; goterr = nil;
        NSMutableURLRequest *head =
            (NSMutableURLRequest *)[NSMutableURLRequest requestWithURL:url];
        [head setHTTPMethod:@"HEAD"];
        NSURLSessionTask *thead = [session
            dataTaskWithRequest:head
              completionHandler:^(NSData *data, NSURLResponse *response,
                                  NSError *error) {
            called++;
            got = data;
            gotresp = response;
            goterr = error;
        }];
        if (thead) [thead resume];
        int head_ok = (called == 1 && goterr == nil && gotresp != nil &&
                       [(NSHTTPURLResponse *)gotresp statusCode] == 200 &&
                       got != nil && [got length] == 0 &&
                       [[(NSHTTPURLResponse *)gotresp
                           valueForHTTPHeaderField:@"X-Agent-H"]
                           isEqualToString:@"yes"]);

        called = 0; got = nil; gotresp = nil; goterr = nil;
        NSURL *https = [NSURL URLWithString:@"https://127.0.0.1:1/x"];
        NSURLSessionTask *thttps = [session
            dataTaskWithURL:https
          completionHandler:^(NSData *data, NSURLResponse *response,
                              NSError *error) {
            called++;
            got = data;
            gotresp = response;
            goterr = error;
        }];
        if (thttps) [thttps resume];
        int https_ok = (called == 1 && got == nil && gotresp == nil &&
                        goterr != nil &&
                        [[goterr domain] isEqualToString:@"NSURLErrorDomain"] &&
                        [goterr code] == NSURLErrorUnsupportedURL);

        called = 0; got = nil; gotresp = nil; goterr = nil;
        NSURLSessionTask *tcancel = [session
            dataTaskWithURL:url
          completionHandler:^(NSData *data, NSURLResponse *response,
                              NSError *error) {
            called++;
            got = data;
            gotresp = response;
            goterr = error;
        }];
        if (tcancel) {
            [tcancel cancel];
            [tcancel resume];
        }
        int cancel_ok = (called == 1 && goterr != nil &&
                         [goterr code] == NSURLErrorCancelled);

        if (url_ok && bad_url_ok && session_ok && get_ok && notfound_ok &&
            post_ok && head_ok && https_ok && cancel_ok)
            mb_pass("agent-h-urlsession-http");
        else {
            mb_puts("dbg url http url=");
            mb_puts((char[]){ '0' + (int)(url_ok != 0), 0 });
            mb_puts(" badurl=");
            mb_puts((char[]){ '0' + (int)(bad_url_ok != 0), 0 });
            mb_puts(" session=");
            mb_puts((char[]){ '0' + (int)(session_ok != 0), 0 });
            mb_puts(" get=");
            mb_puts((char[]){ '0' + (int)(get_ok != 0), 0 });
            mb_puts(" 404=");
            mb_puts((char[]){ '0' + (int)(notfound_ok != 0), 0 });
            mb_puts(" post=");
            mb_puts((char[]){ '0' + (int)(post_ok != 0), 0 });
            mb_puts(" head=");
            mb_puts((char[]){ '0' + (int)(head_ok != 0), 0 });
            mb_puts(" https=");
            mb_puts((char[]){ '0' + (int)(https_ok != 0), 0 });
            mb_puts(" cancel=");
            mb_puts((char[]){ '0' + (int)(cancel_ok != 0), '\n', 0 });
            mb_fail("agent-h-urlsession-http", 1);
        }
    }
    return 0;
}
