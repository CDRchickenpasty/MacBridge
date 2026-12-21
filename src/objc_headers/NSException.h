/*
 * NSException.h — minimal NSException subset (DD-E3 a, DD-E5).
 */
#ifndef MB_OBJC_NSEXCEPTION_H
#define MB_OBJC_NSEXCEPTION_H

#import "NSObject.h"

@interface NSException : NSObject
+ (instancetype)exceptionWithName:(NSString *)name
                           reason:(NSString *)reason
                         userInfo:(id)userInfo;
- (instancetype)initWithName:(NSString *)name
                      reason:(NSString *)reason
                    userInfo:(id)userInfo;
- (NSString *)name;
- (NSString *)reason;
- (id)userInfo;
- (void)raise;
@end

#endif /* MB_OBJC_NSEXCEPTION_H */
