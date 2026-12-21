/*
 * NSObject.h — minimal Objective-C Foundation root class for MacBridge.
 * Handwritten subset (DD-E3 a); no Apple SDK headers are used.
 */
#ifndef MB_OBJC_NSOBJECT_H
#define MB_OBJC_NSOBJECT_H

#ifndef MB_OBJC_FOUNDATION_TYPES
#define MB_OBJC_FOUNDATION_TYPES
typedef unsigned long NSUInteger;
typedef long NSInteger;
typedef signed char BOOL;
#ifndef YES
#define YES ((BOOL)1)
#endif
#ifndef NO
#define NO ((BOOL)0)
#endif
#ifndef nil
#define nil ((id)0)
#endif
#endif

@class NSString;

__attribute__((objc_root_class))
@interface NSObject {
    Class isa;
}
+ (instancetype)alloc;
+ (instancetype)new;
+ (Class)class;
+ (Class)superclass;
- (instancetype)init;
- (Class)class;
- (Class)superclass;
- (id)retain;
- (void)release;
- (id)autorelease;
- (NSUInteger)retainCount;
- (BOOL)isEqual:(id)object;
- (NSUInteger)hash;
- (NSString *)description;
- (BOOL)isKindOfClass:(Class)cls;
- (BOOL)isMemberOfClass:(Class)cls;
- (BOOL)respondsToSelector:(SEL)aSelector;
- (id)copy;
@end

#endif /* MB_OBJC_NSOBJECT_H */
