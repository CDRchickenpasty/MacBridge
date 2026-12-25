/*
 * NSTimer.h — minimal NSTimer subset for MacBridge guest ObjC code.
 *
 * Implements the selectors registered by agent H's Wave 3 NSTimer (on top
 * of agent D's CFRunLoopTimer API). Wave 4 T3 header; no Apple SDK header
 * text is used.
 */
#ifndef MB_OBJC_NSTIMER_H
#define MB_OBJC_NSTIMER_H

#import "NSObject.h"

@interface NSTimer : NSObject
+ (NSTimer *)timerWithTimeInterval:(double)interval
                            target:(id)target
                          selector:(SEL)selector
                          userInfo:(id)userInfo
                           repeats:(BOOL)repeats;
+ (NSTimer *)scheduledTimerWithTimeInterval:(double)interval
                                     target:(id)target
                                   selector:(SEL)selector
                                   userInfo:(id)userInfo
                                    repeats:(BOOL)repeats;
- (void)fire;
- (void)invalidate;
- (BOOL)isValid;
- (double)timeInterval;
- (id)userInfo;
@end

#endif /* MB_OBJC_NSTIMER_H */
