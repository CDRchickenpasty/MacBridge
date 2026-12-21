/*
 * NSNumber.h — minimal NSNumber subset (DD-E3 a, DD-E5).
 */
#ifndef MB_OBJC_NSNUMBER_H
#define MB_OBJC_NSNUMBER_H

#import "NSObject.h"

@interface NSNumber : NSObject
+ (instancetype)numberWithInt:(int)value;
+ (instancetype)numberWithLong:(long)value;
+ (instancetype)numberWithLongLong:(long long)value;
+ (instancetype)numberWithUnsignedInteger:(NSUInteger)value;
+ (instancetype)numberWithBool:(BOOL)value;
+ (instancetype)numberWithFloat:(float)value;
+ (instancetype)numberWithDouble:(double)value;
- (int)intValue;
- (long)longValue;
- (long long)longLongValue;
- (NSUInteger)unsignedIntegerValue;
- (BOOL)boolValue;
- (float)floatValue;
- (double)doubleValue;
- (void)getValue:(void *)value;
- (const char *)objCType;
- (NSString *)stringValue;
@end

@interface NSConstantIntegerNumber : NSNumber
@end
@interface NSConstantFloatNumber : NSNumber
@end
@interface NSConstantDoubleNumber : NSNumber
@end

#endif /* MB_OBJC_NSNUMBER_H */
