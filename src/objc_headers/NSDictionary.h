/*
 * NSDictionary.h — minimal NSDictionary subset (DD-E3 a, DD-E5).
 */
#ifndef MB_OBJC_NSDICTIONARY_H
#define MB_OBJC_NSDICTIONARY_H

#import "NSObject.h"

@interface NSDictionary : NSObject
+ (instancetype)dictionary;
+ (instancetype)dictionaryWithObjectsAndKeys:(id)firstObject, ...;
+ (instancetype)dictionaryWithObjects:(const id [])objects
                              forKeys:(const id [])keys
                                count:(NSUInteger)cnt;
- (NSUInteger)count;
- (id)objectForKey:(id)key;
@end

@interface NSConstantDictionary : NSDictionary
@end

#endif /* MB_OBJC_NSDICTIONARY_H */
