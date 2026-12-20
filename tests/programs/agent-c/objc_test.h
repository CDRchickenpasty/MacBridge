/*
 * objc_test.h — minimal Objective-C/Foundation declarations for the
 * agent-c ObjC test programs (no Apple SDK).
 */
#ifndef AGENT_C_OBJC_TEST_H
#define AGENT_C_OBJC_TEST_H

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

@class NSString, NSArray, NSMutableArray, NSDictionary, NSMutableDictionary;
@class NSNumber, NSData, NSException, NSError, NSRunLoop, NSThread;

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

@interface NSMutableArray : NSArray
- (void)addObject:(id)obj;
- (void)removeLastObject;
@end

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

@interface NSMutableDictionary : NSDictionary
- (void)setObject:(id)obj forKey:(id)key;
- (void)removeObjectForKey:(id)key;
@end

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

@interface NSData : NSObject
+ (instancetype)dataWithBytes:(const void *)bytes length:(NSUInteger)length;
- (NSUInteger)length;
- (const void *)bytes;
@end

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

@interface NSError : NSObject
+ (instancetype)errorWithDomain:(NSString *)domain
                           code:(NSInteger)code
                       userInfo:(id)userInfo;
- (NSString *)domain;
- (NSInteger)code;
- (id)userInfo;
@end

@interface NSThread : NSObject
+ (NSThread *)currentThread;
+ (NSThread *)mainThread;
+ (BOOL)isMainThread;
- (BOOL)isMainThread;
@end

@interface NSRunLoop : NSObject
+ (NSRunLoop *)currentRunLoop;
+ (NSRunLoop *)mainRunLoop;
- (void)run;
- (void)runMode:(NSString *)mode beforeDate:(id)date;
@end

extern void NSLog(NSString *format, ...);

/* Internal runtime probes exported by mb_objc.h for the ARC balance test. */
extern long mb_objc_live_object_count(void);
extern long mb_objc_balance_error_count(void);
extern long mb_objc_total_alloc_count(void);
extern long mb_objc_total_free_count(void);

#endif
