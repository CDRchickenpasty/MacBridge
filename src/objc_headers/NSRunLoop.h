/*
 * NSRunLoop.h — minimal NSRunLoop subset (DD-E3 a, DD-E5).
 */
#ifndef MB_OBJC_NSRUNLOOP_H
#define MB_OBJC_NSRUNLOOP_H

#import "NSObject.h"

@interface NSRunLoop : NSObject
+ (NSRunLoop *)currentRunLoop;
+ (NSRunLoop *)mainRunLoop;
- (void)run;
- (BOOL)runMode:(NSString *)mode beforeDate:(id)date;
- (void)runUntilDate:(id)date;
@end

#endif /* MB_OBJC_NSRUNLOOP_H */
