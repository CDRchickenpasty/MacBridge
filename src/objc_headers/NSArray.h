/*
 * NSArray.h — minimal NSArray subset for MacBridge (DD-E3 a, DD-E5).
 */
#ifndef MB_OBJC_NSARRAY_H
#define MB_OBJC_NSARRAY_H

#import "NSObject.h"

@interface NSArray : NSObject
+ (instancetype)array;
+ (instancetype)arrayWithObject:(id)obj;
+ (instancetype)arrayWithObjects:(id)first, ...;
+ (instancetype)arrayWithObjects:(const id [])objects count:(NSUInteger)cnt;
- (NSUInteger)count;
- (id)objectAtIndex:(NSUInteger)index;
- (BOOL)containsObject:(id)obj;
@end

@interface NSConstantArray : NSArray
@end

#endif /* MB_OBJC_NSARRAY_H */
