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
@class NSNotification, NSNotificationCenter, NSNotificationQueue;
@class NSMethodSignature, NSInvocation;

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

/* NSFastEnumeration: clang lowers for-in into countByEnumeratingWithState:
 * objects:count: and reads itemsPtr[i] / *mutationsPtr from guest memory. */
typedef struct {
    unsigned long state;
    id __unsafe_unretained *itemsPtr;
    unsigned long *mutationsPtr;
    unsigned long extra[5];
} NSFastEnumerationState;

@protocol NSFastEnumeration
- (NSUInteger)countByEnumeratingWithState:(NSFastEnumerationState *)state
                                  objects:(id __unsafe_unretained [])buffer
                                    count:(NSUInteger)len;
@end

@interface NSArray : NSObject <NSFastEnumeration>
+ (instancetype)array;
+ (instancetype)arrayWithObject:(id)obj;
+ (instancetype)arrayWithObjects:(id)first, ...;
+ (instancetype)arrayWithObjects:(const id [])objects count:(NSUInteger)cnt;
- (NSUInteger)count;
- (id)objectAtIndex:(NSUInteger)index;
- (BOOL)containsObject:(id)obj;
- (NSUInteger)countByEnumeratingWithState:(NSFastEnumerationState *)state
                                  objects:(id __unsafe_unretained [])buffer
                                    count:(NSUInteger)len;
@end

@interface NSConstantArray : NSArray
@end

@interface NSMutableArray : NSArray
- (void)addObject:(id)obj;
- (void)removeLastObject;
@end

@interface NSDictionary : NSObject <NSFastEnumeration>
+ (instancetype)dictionary;
+ (instancetype)dictionaryWithObjectsAndKeys:(id)firstObject, ...;
+ (instancetype)dictionaryWithObjects:(const id [])objects
                              forKeys:(const id [])keys
                                count:(NSUInteger)cnt;
- (NSUInteger)count;
- (id)objectForKey:(id)key;
- (NSUInteger)countByEnumeratingWithState:(NSFastEnumerationState *)state
                                  objects:(id __unsafe_unretained [])buffer
                                    count:(NSUInteger)len;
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
+ (instancetype)numberWithUnsignedLongLong:(unsigned long long)value;
+ (instancetype)numberWithBool:(BOOL)value;
+ (instancetype)numberWithFloat:(float)value;
+ (instancetype)numberWithDouble:(double)value;
- (int)intValue;
- (long)longValue;
- (long long)longLongValue;
- (NSUInteger)unsignedIntegerValue;
- (unsigned long long)unsignedLongLongValue;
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
extern long mb_objc_refcount(void *obj);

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
extern void *class_getProperty(Class cls, const char *name);
extern void *class_getClassProperty(Class cls, const char *name);
extern void **class_copyPropertyList(Class cls, unsigned int *outCount);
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
extern int class_conformsToProtocol(Class cls, void *proto);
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
                                     unsigned long protolist_count);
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

/* ---------------------------------------------------- Wave 3 declarations */

/* Key-Value Coding (NSKeyValueCoding protocol + NSObject methods). */
@protocol NSKeyValueCoding
- (id)valueForKey:(NSString *)key;
- (void)setValue:(id)value forKey:(NSString *)key;
- (id)valueForKeyPath:(NSString *)keyPath;
- (void)setValue:(id)value forKeyPath:(NSString *)keyPath;
- (id)valueForUndefinedKey:(NSString *)key;
- (void)setValue:(id)value forUndefinedKey:(NSString *)key;
- (void)setNilValueForKey:(NSString *)key;
- (NSDictionary *)dictionaryWithValuesForKeys:(NSArray *)keys;
- (void)setValuesForKeysWithDictionary:(NSDictionary *)keyedValues;
@optional
+ (BOOL)accessInstanceVariablesDirectly;
@end

/* Key-Value Observing. */
typedef unsigned long NSKeyValueObservingOptions;
enum {
    NSKeyValueObservingOptionNew     = 0x01,
    NSKeyValueObservingOptionOld     = 0x02,
    NSKeyValueObservingOptionInitial = 0x04,
    NSKeyValueObservingOptionPrior   = 0x08
};
typedef unsigned long NSKeyValueChange;
enum {
    NSKeyValueChangeSetting     = 1,
    NSKeyValueChangeInsertion   = 2,
    NSKeyValueChangeRemoval     = 3,
    NSKeyValueChangeReplacement = 4
};
extern NSString * const NSKeyValueChangeKindKey;
extern NSString * const NSKeyValueChangeNewKey;
extern NSString * const NSKeyValueChangeOldKey;
extern NSString * const NSKeyValueChangeIndexesKey;
extern NSString * const NSKeyValueChangeNotificationIsPriorKey;

@protocol NSKeyValueObserving
- (void)observeValueForKeyPath:(NSString *)keyPath
                      ofObject:(id)object
                        change:(NSDictionary *)change
                       context:(void *)context;
@end

@interface NSObject (AgentCKVC)
- (id)valueForKey:(NSString *)key;
- (void)setValue:(id)value forKey:(NSString *)key;
- (id)valueForKeyPath:(NSString *)keyPath;
- (void)setValue:(id)value forKeyPath:(NSString *)keyPath;
- (id)valueForUndefinedKey:(NSString *)key;
- (void)setValue:(id)value forUndefinedKey:(NSString *)key;
- (void)setNilValueForKey:(NSString *)key;
- (NSDictionary *)dictionaryWithValuesForKeys:(NSArray *)keys;
- (void)setValuesForKeysWithDictionary:(NSDictionary *)keyedValues;
+ (BOOL)accessInstanceVariablesDirectly;
@end

@interface NSObject (AgentCKVO)
- (void)addObserver:(id)observer
         forKeyPath:(NSString *)keyPath
            options:(NSKeyValueObservingOptions)options
            context:(void *)context;
- (void)removeObserver:(id)observer forKeyPath:(NSString *)keyPath;
- (void)removeObserver:(id)observer
             forKeyPath:(NSString *)keyPath
                context:(void *)context;
@end

@interface NSObject (AgentCInvocation)
- (id)self;
- (NSString *)debugDescription;
- (BOOL)conformsToProtocol:(id)protocol;
- (id)performSelector:(SEL)aSelector;
- (id)performSelector:(SEL)aSelector withObject:(id)object;
- (id)performSelector:(SEL)aSelector
            withObject:(id)object1
            withObject:(id)object2;
- (NSMethodSignature *)methodSignatureForSelector:(SEL)sel;
+ (NSMethodSignature *)instanceMethodSignatureForSelector:(SEL)sel;
+ (BOOL)isKindOfClass:(Class)cls;
@end

/* NSNotification / NSNotificationCenter / NSNotificationQueue. */
@interface NSNotification : NSObject
+ (instancetype)notificationWithName:(NSString *)name object:(id)object;
+ (instancetype)notificationWithName:(NSString *)name
                              object:(id)object
                            userInfo:(NSDictionary *)userInfo;
- (instancetype)initWithName:(NSString *)name
                      object:(id)object
                    userInfo:(NSDictionary *)userInfo;
- (NSString *)name;
- (id)object;
- (NSDictionary *)userInfo;
@end

@interface NSNotificationCenter : NSObject
+ (NSNotificationCenter *)defaultCenter;
- (void)addObserver:(id)observer
           selector:(SEL)aSelector
               name:(NSString *)aName
             object:(id)anObject;
- (id)addObserverForName:(NSString *)name
                   object:(id)obj
                    queue:(id)queue
               usingBlock:(void (^)(NSNotification *note))block;
- (void)removeObserver:(id)observer;
- (void)removeObserver:(id)observer
                   name:(NSString *)aName
                 object:(id)anObject;
- (void)postNotificationName:(NSString *)aName object:(id)anObject;
- (void)postNotificationName:(NSString *)aName
                       object:(id)anObject
                     userInfo:(NSDictionary *)aUserInfo;
- (void)postNotification:(NSNotification *)notification;
@end

@interface NSNotificationQueue : NSObject
+ (NSNotificationQueue *)defaultQueue;
- (void)enqueueNotification:(NSNotification *)notification;
- (void)enqueueNotification:(NSNotification *)notification
                postingStyle:(unsigned long)postingStyle
                coalesceMask:(unsigned long)coalesceMask
                    forModes:(NSArray *)modes;
- (void)dequeueNotificationsMatching:(NSNotification *)notification
                          coalesceMask:(NSUInteger)coalesceMask;
@end

/* NSMethodSignature / NSInvocation (subset b: integer/pointer args). */
@interface NSMethodSignature : NSObject
+ (NSMethodSignature *)signatureWithObjCTypes:(const char *)types;
- (NSUInteger)numberOfArguments;
- (const char *)methodReturnType;
- (NSUInteger)methodReturnLength;
- (const char *)getArgumentTypeAtIndex:(NSUInteger)idx;
@end

@interface NSInvocation : NSObject
+ (NSInvocation *)invocationWithMethodSignature:(NSMethodSignature *)sig;
- (void)setTarget:(id)target;
- (id)target;
- (void)setSelector:(SEL)sel;
- (SEL)selector;
- (void)setArgument:(void *)arg atIndex:(NSInteger)idx;
- (void)getArgument:(void *)arg atIndex:(NSInteger)idx;
- (void)setReturnValue:(void *)ret;
- (void)getReturnValue:(void *)ret;
- (void)invoke;
- (void)invokeWithTarget:(id)target;
- (void)retainArguments;
- (BOOL)argumentsRetained;
- (NSMethodSignature *)methodSignature;
@end

/* NSProxy: a root class whose unknown selectors forward. */
__attribute__((objc_root_class))
@interface NSProxy {
    Class isa;
}
+ (instancetype)alloc;
- (instancetype)init;
- (BOOL)isEqual:(id)object;
- (NSUInteger)hash;
- (NSString *)description;
- (Class)class;
- (Class)superclass;
- (id)self;
- (BOOL)isKindOfClass:(Class)cls;
- (BOOL)isMemberOfClass:(Class)cls;
- (BOOL)respondsToSelector:(SEL)aSelector;
- (BOOL)conformsToProtocol:(id)protocol;
- (id)performSelector:(SEL)aSelector;
- (id)performSelector:(SEL)aSelector withObject:(id)object;
- (id)performSelector:(SEL)aSelector
            withObject:(id)object1
            withObject:(id)object2;
- (NSMethodSignature *)methodSignatureForSelector:(SEL)sel;
- (void)forwardInvocation:(NSInvocation *)invocation;
+ (Class)class;
+ (Class)superclass;
+ (BOOL)isSubclassOfClass:(Class)aClass;
+ (BOOL)instancesRespondToSelector:(SEL)aSelector;
+ (BOOL)isKindOfClass:(Class)cls;
@end

/* Swizzling / method replacement runtime API. */
typedef void (*IMP)(void);
extern void *class_getInstanceMethod(Class cls, SEL name);
extern void *class_getClassMethod(Class cls, SEL name);
extern IMP class_getMethodImplementation(Class cls, SEL name);
extern BOOL class_addMethod(Class cls, SEL name, IMP imp, const char *types);
extern IMP class_replaceMethod(Class cls, SEL name, IMP imp,
                               const char *types);
extern IMP method_setImplementation(void *method, IMP imp);
extern void method_exchangeImplementations(void *m1, void *m2);
extern const char *method_getTypeEncoding(void *method);
extern SEL method_getName(void *method);
extern IMP method_getImplementation(void *method);
extern unsigned method_getNumberOfArguments(void *method);
extern void method_getArgumentType(void *method, unsigned index, char *dst,
                                   unsigned long dst_len);
extern void method_getReturnType(void *method, char *dst,
                                 unsigned long dst_len);
extern void *object_setClass(id obj, Class cls);
extern void *object_getClass(id obj);
/* Runtime symbol lookup (constant-string isa symbol probes). */
extern void *mb_objc_lookup_symbol(const char *name);
extern int class_respondsToSelector(Class cls, SEL aSelector);
extern int sel_isEqual(SEL a, SEL b);
extern int strcmp(const char *a, const char *b);
extern int strncmp(const char *a, const char *b, unsigned long n);

/* @synchronized runtime entry points. */
extern int objc_sync_enter(id obj);
extern int objc_sync_exit(id obj);
extern void objc_enumerationMutation(id obj);

/* Toll-free bridging (class clusters + cached NS<->CF identity). */
typedef unsigned long CFTypeID;
extern CFTypeID mb_objc_bridge_get_type_id(const void *obj);
extern int mb_objc_bridge_is_cf(const void *obj);
extern const void *mb_objc_bridge_ns_to_cf(void *obj);
extern void *mb_objc_bridge_cf_to_ns(const void *cf);
extern void *mb_objc_bridge_cf_dictionary_to_ns(const void *cf,
                                                const void *const *keys,
                                                unsigned long nkeys);
extern const void *mb_objc_bridge_cf_boolean(int value);
extern const void *mb_objc_bridge_cf_date_create_bits(unsigned long bits);
extern int mb_objc_bridge_cf_date_bits(const void *cf,
                                       unsigned long *bits_out);
extern CFTypeID CFGetTypeID(const void *cf);
extern CFTypeID CFStringGetTypeID(void);
extern CFTypeID CFArrayGetTypeID(void);
extern CFTypeID CFNumberGetTypeID(void);
extern CFTypeID CFDataGetTypeID(void);
extern CFTypeID CFBooleanGetTypeID(void);
extern CFTypeID CFURLGetTypeID(void);
extern CFTypeID CFDateGetTypeID(void);
extern CFTypeID CFDictionaryGetTypeID(void);
extern long CFStringGetLength(const void *s);
extern const void *CFStringCreateWithCString(const void *alloc, const char *s,
                                              unsigned enc);
extern int CFStringGetCString(const void *s, char *buf, long cap, unsigned enc);
extern const void *CFNumberCreate(const void *alloc, long type,
                                   const void *valuePtr);
extern int CFNumberGetValue(const void *num, long type, void *out);
extern long CFNumberGetType(const void *num);
extern int CFBooleanGetValue(const void *b);
extern const void *CFURLCreateWithFileSystemPath(const void *alloc,
                                                 const void *path, long style,
                                                 unsigned char isDir);
extern const void *CFURLCopyPath(const void *url);
extern const void *CFDictionaryCreate(const void *alloc, const void **keys,
                                      const void **values, long n,
                                      const void *kcb, const void *vcb);
extern long CFDictionaryGetCount(const void *d);
extern int CFDictionaryGetValueIfPresent(const void *d, const void *key,
                                         const void **val);
extern void CFRelease(const void *cf);

/* ---------------------------------------------------- Wave 4 declarations */

@interface NSMutableData : NSData
+ (instancetype)dataWithCapacity:(NSUInteger)capacity;
+ (instancetype)dataWithLength:(NSUInteger)length;
- (void *)mutableBytes;
- (void)appendBytes:(const void *)bytes length:(NSUInteger)length;
- (void)appendData:(NSData *)other;
- (void)setLength:(NSUInteger)length;
@end

@interface NSSet : NSObject <NSFastEnumeration>
+ (instancetype)set;
+ (instancetype)setWithObject:(id)obj;
+ (instancetype)setWithObjects:(id)first, ...;
- (NSUInteger)count;
- (BOOL)containsObject:(id)obj;
- (id)anyObject;
- (NSArray *)allObjects;
- (NSUInteger)countByEnumeratingWithState:(NSFastEnumerationState *)state
                                  objects:(id __unsafe_unretained [])buffer
                                    count:(NSUInteger)len;
@end

@interface NSMutableSet : NSSet
- (void)addObject:(id)obj;
- (void)removeObject:(id)obj;
- (void)removeAllObjects;
@end

@interface NSOrderedSet : NSObject <NSFastEnumeration>
+ (instancetype)orderedSetWithObjects:(id)first, ...;
- (NSUInteger)count;
- (id)objectAtIndex:(NSUInteger)index;
- (NSUInteger)indexOfObject:(id)obj;
- (BOOL)containsObject:(id)obj;
- (id)firstObject;
- (id)lastObject;
- (NSArray *)array;
- (BOOL)isEqual:(id)object;
- (NSUInteger)countByEnumeratingWithState:(NSFastEnumerationState *)state
                                  objects:(id __unsafe_unretained [])buffer
                                    count:(NSUInteger)len;
@end

@interface NSIndexPath : NSObject
+ (instancetype)indexPathWithIndex:(NSUInteger)index;
+ (instancetype)indexPathWithIndexes:(const NSUInteger [])indexes
                              length:(NSUInteger)length;
- (NSIndexPath *)indexPathByAddingIndex:(NSUInteger)index;
- (NSIndexPath *)indexPathByRemovingLastIndex;
- (NSUInteger)indexAtPosition:(NSUInteger)position;
- (NSUInteger)length;
@end

@interface NSURL : NSObject
+ (instancetype)fileURLWithPath:(NSString *)path;
- (NSString *)path;
@end

@interface NSDate : NSObject
+ (instancetype)dateWithTimeIntervalSince1970:(double)secs;
- (double)timeIntervalSince1970;
@end

/* libdispatch main-queue pump for the notification queue tests (agent E). */
extern void *dispatch_get_main_queue(void);
extern int mb_dispatch_main_queue_pump(void);

#endif
