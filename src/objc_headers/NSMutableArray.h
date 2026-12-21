/*
 * NSMutableArray.h — minimal NSMutableArray subset (DD-E3 a, DD-E5).
 */
#ifndef MB_OBJC_NSMUTABLEARRAY_H
#define MB_OBJC_NSMUTABLEARRAY_H

#import "NSArray.h"

@interface NSMutableArray : NSArray
- (void)addObject:(id)obj;
- (void)removeLastObject;
@end

#endif /* MB_OBJC_NSMUTABLEARRAY_H */
