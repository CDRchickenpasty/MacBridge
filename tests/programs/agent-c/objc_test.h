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

@interface NSMutableString : NSString
+ (instancetype)string;
+ (instancetype)stringWithString:(NSString *)str;
+ (instancetype)stringWithCapacity:(NSUInteger)capacity;
- (void)appendString:(NSString *)str;
- (void)appendFormat:(NSString *)format, ...;
- (void)setString:(NSString *)str;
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

/* Blocks (libclosure ABI): _Block_copy/_Block_release/_Block_object_* and
 * the concrete block classes are resolved through the runtime symbol
 * lookup, so no -lSystem is needed. */
extern void *_Block_copy(const void *block);
extern void _Block_release(const void *block);
extern void *_Block_object_assign(void *dest, const void *obj, int flags);
extern void _Block_object_dispose(const void *obj, int flags);
extern void *Block_copy(const void *block);
extern void Block_release(const void *block);
extern void *objc_retainBlock(void *block);
extern void *objc_getClass(const char *name);
extern void *objc_retain(void *obj);
extern void objc_release(void *obj);
extern void objc_storeWeak(void **location, void *obj);
extern void *objc_loadWeakRetained(void **location);
extern void objc_destroyWeak(void **location);

/* @property runtime entry points and introspection. */
extern void *objc_getProperty(void *self, void *sel, long offset, int atomic);
extern void *objc_getProperty_nonatomic(void *self, void *sel, long offset);
extern void objc_setProperty(void *self, void *sel, void *newValue,
                             long offset, int atomic, int shouldCopy);
extern void objc_setProperty_atomic(void *self, void *sel, void *newValue,
                                    long offset);
extern void objc_setProperty_atomic_copy(void *self, void *sel,
                                         void *newValue, long offset);
extern void objc_setProperty_nonatomic(void *self, void *sel, void *newValue,
                                       long offset);
extern void objc_setProperty_nonatomic_copy(void *self, void *sel,
                                            void *newValue, long offset);
extern void *class_getProperty(void *cls, const char *name);
extern void *class_getClassProperty(void *cls, const char *name);
extern void **class_copyPropertyList(void *cls, unsigned int *outCount);
extern const char *property_getName(void *prop);
extern const char *property_getAttributes(void *prop);
extern void free(void *ptr);
extern void *memcpy(void *dst, const void *src, unsigned long n);

/* Associated objects. */
enum {
    MB_ASSOC_ASSIGN = 0,
    MB_ASSOC_RETAIN_NONATOMIC = 1,
    MB_ASSOC_COPY_NONATOMIC = 3,
    MB_ASSOC_RETAIN = 0x301,
    MB_ASSOC_COPY = 0x303
};
extern void objc_setAssociatedObject(void *object, const void *key,
                                     void *value, int policy);
extern void *objc_getAssociatedObject(void *object, const void *key);
extern void objc_removeAssociatedObjects(void *object);

/* Protocols as runtime types. */
extern void *objc_getProtocol(const char *name);
extern const char *protocol_getName(void *proto);
extern int protocol_conformsToProtocol(void *proto, void *other);
extern int protocol_isEqual(void *proto, void *other);
extern int class_conformsToProtocol(void *cls, void *proto);
extern int object_conformsToProtocol(void *obj, void *proto);
typedef struct { void *name; const char *types; } MBMethodDesc;
extern MBMethodDesc protocol_getMethodDescription(void *proto, void *sel,
                                                  int isRequired,
                                                  int isInstance);

/* Image registration + runtime counters. */
extern int mb_objc_register_image(void *handle_or_img);
extern int mb_objc_register_sections(unsigned long classlist,
                                     unsigned long classlist_count,
                                     unsigned long selrefs,
                                     unsigned long selrefs_count,
                                     unsigned long protolist,
                                     unsigned long protolist_count,
                                     unsigned long catlist,
                                     unsigned long catlist_count);
extern long mb_objc_class_count(void);
extern long mb_objc_protocol_count(void);

/* Guest pthreads (agent A's Darwin pthread shims). */
typedef void *pthread_t;
extern int pthread_create(pthread_t *thread, const void *attr,
                          void *(*start)(void *), void *arg);
extern int pthread_join(pthread_t thread, void **retval);
typedef struct { unsigned long long o[8]; } pthread_mutex_t;
typedef struct { unsigned long long o[6]; } pthread_cond_t;
extern int pthread_mutex_init(pthread_mutex_t *m, const void *attr);
extern int pthread_mutex_lock(pthread_mutex_t *m);
extern int pthread_mutex_unlock(pthread_mutex_t *m);
extern int pthread_cond_init(pthread_cond_t *c, const void *attr);
extern int pthread_cond_wait(pthread_cond_t *c, pthread_mutex_t *m);
extern int pthread_cond_broadcast(pthread_cond_t *c);

#endif
