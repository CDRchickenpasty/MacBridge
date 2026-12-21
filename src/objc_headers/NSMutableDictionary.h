/*
 * NSMutableDictionary.h — minimal NSMutableDictionary subset (DD-E3 a).
 */
#ifndef MB_OBJC_NSMUTABLEDICTIONARY_H
#define MB_OBJC_NSMUTABLEDICTIONARY_H

#import "NSDictionary.h"

@interface NSMutableDictionary : NSDictionary
- (void)setObject:(id)obj forKey:(id)key;
- (void)removeObjectForKey:(id)key;
@end

#endif /* MB_OBJC_NSMUTABLEDICTIONARY_H */
