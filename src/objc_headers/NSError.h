/*
 * NSError.h — minimal NSError subset (DD-E3 a, DD-E5).
 */
#ifndef MB_OBJC_NSERROR_H
#define MB_OBJC_NSERROR_H

#import "NSObject.h"

@interface NSError : NSObject
+ (instancetype)errorWithDomain:(NSString *)domain
                           code:(NSInteger)code
                       userInfo:(id)userInfo;
- (NSString *)domain;
- (NSInteger)code;
- (id)userInfo;
@end

#endif /* MB_OBJC_NSERROR_H */
