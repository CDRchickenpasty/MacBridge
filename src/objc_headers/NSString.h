/*
 * NSString.h — minimal NSString subset for MacBridge (DD-E3 a, DD-E5).
 */
#ifndef MB_OBJC_NSSTRING_H
#define MB_OBJC_NSSTRING_H

#import "NSObject.h"

@interface NSString : NSObject
+ (instancetype)string;
+ (instancetype)stringWithUTF8String:(const char *)cstr;
+ (instancetype)stringWithString:(NSString *)str;
+ (instancetype)stringWithFormat:(NSString *)format, ...;
- (NSUInteger)length;
- (const char *)UTF8String;
- (BOOL)isEqualToString:(NSString *)other;
- (NSString *)stringByAppendingString:(NSString *)str;
@end

@interface NSConstantString : NSString
@end

#endif /* MB_OBJC_NSSTRING_H */
