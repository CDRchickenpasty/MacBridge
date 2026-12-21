/*
 * NSThread.h — minimal NSThread subset (DD-E3 a, DD-E5).
 */
#ifndef MB_OBJC_NSTHREAD_H
#define MB_OBJC_NSTHREAD_H

#import "NSObject.h"

@interface NSThread : NSObject
+ (NSThread *)currentThread;
+ (NSThread *)mainThread;
+ (BOOL)isMainThread;
- (BOOL)isMainThread;
@end

#endif /* MB_OBJC_NSTHREAD_H */
