/*
 * NSData.h — minimal NSData subset (DD-E3 a, DD-E5).
 */
#ifndef MB_OBJC_NSDATA_H
#define MB_OBJC_NSDATA_H

#import "NSObject.h"

@interface NSData : NSObject
+ (instancetype)dataWithBytes:(const void *)bytes length:(NSUInteger)length;
- (NSUInteger)length;
- (const void *)bytes;
@end

#endif /* MB_OBJC_NSDATA_H */
