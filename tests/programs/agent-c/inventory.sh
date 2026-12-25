#!/usr/bin/env bash
# T1 inventory — what clang -fobjc-arc emits on arm64-apple-macos11 for
# @property, blocks, @protocol, associated objects and variadic calls.
#
# Compiles small probe translation units with the same flags as
# run-agent-c.sh and prints a compact digest of the Objective-C metadata,
# undefined symbols, ObjC sections and the varargs/block code shapes so the
# DC-E1..DC-E5 design is based on measured output.  INVENTORY_FULL=1 prints
# the full llvm-objdump --objc-meta-data dumps as well.
set -uo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CLANG="${CLANG:-clang}"
FULL="${INVENTORY_FULL:-0}"
TARGET=(--target=arm64-apple-macos11)
CFLAGS=(-O0 -fobjc-arc -fobjc-exceptions -fno-constant-cfstrings
        -fobjc-runtime=macosx-11.0 -fblocks -fno-stack-protector
        -ffreestanding -fno-builtin -I "$HERE")
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

section() { echo; echo "== $* =="; }
have() { command -v "$1" >/dev/null 2>&1; }

# ---------------------------------------------------------------- probes
cat > "$TMP/props.m" <<'EOF'
__attribute__((objc_root_class))
@interface NSObject { Class isa; }
+ (id)alloc;
- (id)init;
@end
@interface Props : NSObject
@property (nonatomic, strong) id strongProp;
@property (nonatomic, copy) id copiedProp;
@property (nonatomic, weak) id weakProp;
@property (nonatomic, assign) int assignProp;
@property (atomic, strong) id atomicStrong;
@property (readonly) int roProp;
@property (getter=isOn, setter=setOn:) int on;
@property (getter=renamedGetter, setter=renamedSetter:) id renamed;
@property (nonatomic, strong) id dynamicProp;
@end
@implementation Props
@dynamic dynamicProp;
@end
int use_props(Props *p) {
    [p setStrongProp:0];
    [p setCopiedProp:0];
    [p setWeakProp:0];
    [p setAssignProp:3];
    [p setAtomicStrong:0];
    return [p assignProp] + [p roProp] + [p isOn] + (int)(long)[p renamedGetter];
}
EOF

cat > "$TMP/blocks.m" <<'EOF'
__attribute__((objc_root_class))
@interface NSObject { Class isa; }
@end
typedef int (^IntBlock)(int);
typedef struct { void *isa; int flags; int reserved; void *invoke; void *descriptor; } Block_layout;
int test_blocks(NSObject *obj, int x) {
    __block int counter = 0;
    IntBlock b = ^(int y) { counter += y; return counter + x; };
    int r = b(2);
    IntBlock g = ^(int y) { return y * 2; };
    Block_layout *copy = (__bridge Block_layout *)b;
    return r + g(3) + (copy->flags & 1) + (int)(long)obj;
}
EOF

cat > "$TMP/protocol.m" <<'EOF'
__attribute__((objc_root_class))
@interface NSObject { Class isa; }
- (int)conformsToProtocol:(void *)p;
@end
@protocol MyProto
@property (nonatomic, readonly) int count;
- (int)value;
@optional
+ (id)make;
- (void)other:(int)x;
@end
@protocol SubProto <MyProto>
- (void)extra;
@end
@interface Impl : NSObject <SubProto>
@end
@implementation Impl
@synthesize count;
- (int)value { return 1; }
- (void)extra {}
@end
int use_proto(Impl *i) {
    return [i conformsToProtocol:(__bridge void *)@protocol(MyProto)] +
           (int)(long)(__bridge void *)@protocol(SubProto);
}
EOF

cat > "$TMP/assoc.m" <<'EOF'
extern void objc_setAssociatedObject(void *object, const void *key, void *value, int policy);
extern void *objc_getAssociatedObject(void *object, const void *key);
extern void objc_removeAssociatedObjects(void *object);
int test_assoc(void *o) {
    objc_setAssociatedObject(o, "k", o, 1);
    int r = objc_getAssociatedObject(o, "k") == o;
    objc_removeAssociatedObjects(o);
    return r;
}
EOF

cat > "$TMP/varargs.m" <<'EOF'
__attribute__((objc_root_class))
@interface NSObject { Class isa; }
@end
@interface NSString : NSObject
+ (instancetype)stringWithFormat:(NSString *)fmt, ...;
@end
@interface NSConstantString : NSString
@end
extern void NSLog(NSString *fmt, ...);
int test_varargs(NSString *s) {
    NSLog(@"int %d obj %@ str %s dbl %.2f", 7, s, "x", 1.5);
    NSString *f = [NSString stringWithFormat:@"%d %@ %.1f", 3, s, 2.5];
    return (int)(long)f;
}
EOF

cat > "$TMP/kvc.m" <<'EOF'
typedef signed char BOOL;
__attribute__((objc_root_class))
@interface NSObject { Class isa; }
+ (id)alloc;
- (id)init;
- (id)valueForKey:(id)key;
- (void)setValue:(id)value forKey:(id)key;
- (id)valueForKeyPath:(id)path;
- (void)setValue:(id)value forKeyPath:(id)path;
- (id)valueForUndefinedKey:(id)key;
- (void)setValue:(id)value forUndefinedKey:(id)key;
- (void)setNilValueForKey:(id)key;
+ (BOOL)accessInstanceVariablesDirectly;
@end
@interface NSString : NSObject
@end
@interface NSConstantString : NSString
@end
@protocol NSKeyValueCoding
- (id)valueForKey:(id)key;
- (void)setValue:(id)value forKey:(id)key;
- (id)valueForKeyPath:(id)path;
- (void)setValue:(id)value forKeyPath:(id)path;
@end
@interface Person : NSObject <NSKeyValueCoding> {
    int _age;
    id _name;
    id _other;
}
@property (nonatomic, assign) int age;
@property (nonatomic, strong) id name;
@end
@implementation Person
@end
int use_kvc(Person *p) {
    id a = [p valueForKey:@"age"];
    [p setValue:a forKey:@"age"];
    id b = [p valueForKeyPath:@"name.length"];
    [p setValue:b forKeyPath:@"name.length"];
    [p valueForUndefinedKey:@"nope"];
    [p setNilValueForKey:@"age"];
    return [Person accessInstanceVariablesDirectly] +
           (int)(long)(__bridge void *)a + (int)(long)(__bridge void *)b;
}
EOF

cat > "$TMP/kvo.m" <<'EOF'
__attribute__((objc_root_class))
@interface NSObject { Class isa; }
+ (id)alloc;
- (id)init;
- (void)addObserver:(id)observer forKeyPath:(id)keyPath options:(unsigned long)options context:(void *)context;
- (void)removeObserver:(id)observer forKeyPath:(id)keyPath;
- (void)removeObserver:(id)observer forKeyPath:(id)keyPath context:(void *)context;
@end
@interface NSString : NSObject
@end
@interface NSConstantString : NSString
@end
@interface KVOObj : NSObject { int _value; }
@property (nonatomic, assign) int value;
@end
@implementation KVOObj
@end
@interface KVOObs : NSObject
- (void)observeValueForKeyPath:(id)keyPath ofObject:(id)object change:(id)change context:(void *)context;
@end
@implementation KVOObs
- (void)observeValueForKeyPath:(id)keyPath ofObject:(id)object change:(id)change context:(void *)context {
    (void)keyPath; (void)object; (void)change; (void)context;
}
@end
extern id NSKeyValueChangeKindKey;
extern id NSKeyValueChangeNewKey;
extern id NSKeyValueChangeOldKey;
extern id NSKeyValueChangeNotificationIsPriorKey;
int use_kvo(KVOObj *o, KVOObs *obs) {
    int ctx = 7;
    [o addObserver:obs forKeyPath:@"value" options:15 context:&ctx];
    o.value = 5;
    [o removeObserver:obs forKeyPath:@"value"];
    [o removeObserver:obs forKeyPath:@"value" context:&ctx];
    return NSKeyValueChangeKindKey != 0 && NSKeyValueChangeNewKey != 0 &&
           NSKeyValueChangeOldKey != 0 && NSKeyValueChangeNotificationIsPriorKey != 0;
}
EOF

cat > "$TMP/sync.m" <<'EOF'
__attribute__((objc_root_class))
@interface NSObject { Class isa; }
+ (id)alloc;
- (id)init;
@end
extern int objc_sync_enter(id obj);
extern int objc_sync_exit(id obj);
int use_sync(NSObject *lock) {
    int r = 0;
    @synchronized (lock) {
        r = 1;
        @synchronized (lock) {
            r = 2;
        }
    }
    return r;
}
EOF

cat > "$TMP/fastenum.m" <<'EOF'
typedef unsigned long NSUInteger;
__attribute__((objc_root_class))
@interface NSObject { Class isa; }
+ (id)alloc;
- (id)init;
@end
typedef struct {
    unsigned long state;
    id __unsafe_unretained *itemsPtr;
    unsigned long *mutationsPtr;
    unsigned long extra[5];
} NSFastEnumerationState;
@protocol NSFastEnumeration
- (NSUInteger)countByEnumeratingWithState:(NSFastEnumerationState *)state
                                  objects:(id *)buffer
                                    count:(NSUInteger)len;
@end
@interface NSArray : NSObject <NSFastEnumeration>
- (NSUInteger)countByEnumeratingWithState:(NSFastEnumerationState *)state
                                  objects:(id *)buffer
                                    count:(NSUInteger)len;
@end
@interface NSConstantArray : NSArray
@end
extern void objc_enumerationMutation(id obj);
int sum_array(NSArray *a) {
    int n = 0;
    for (id x in a) n += (int)(long)(__bridge void *)x;
    return n;
}
EOF

cat > "$TMP/swizzle.m" <<'EOF'
typedef void (*IMP)(void);
__attribute__((objc_root_class))
@interface NSObject { Class isa; }
+ (Class)class;
@end
@interface Sw : NSObject
- (int)one;
- (int)two;
@end
@implementation Sw
- (int)one { return 1; }
- (int)two { return 2; }
@end
extern void *class_getInstanceMethod(void *cls, void *sel);
extern void *class_getClassMethod(void *cls, void *sel);
extern void *class_getMethodImplementation(void *cls, void *sel);
extern IMP class_replaceMethod(void *cls, void *sel, IMP imp, const char *types);
extern void method_exchangeImplementations(void *m1, void *m2);
extern const char *method_getTypeEncoding(void *m);
extern void *method_getName(void *m);
extern void *method_getImplementation(void *m);
extern IMP method_setImplementation(void *m, IMP imp);
extern unsigned method_getNumberOfArguments(void *m);
extern void method_getReturnType(void *m, char *dst, unsigned long len);
extern void method_getArgumentType(void *m, unsigned index, char *dst, unsigned long len);
static int replacement_impl(id self, void *cmd);
int use_swizzle(void) {
    void *cls = (__bridge void *)[Sw class];
    void *m1 = class_getInstanceMethod(cls, (void *)"one");
    void *m2 = class_getClassMethod(cls, (void *)"two");
    method_exchangeImplementations(m1, m2);
    IMP old = class_replaceMethod(cls, (void *)"one", (IMP)replacement_impl, "i16@0:8");
    IMP prev = method_setImplementation(m1, (IMP)replacement_impl);
    char buf[8];
    method_getReturnType(m1, buf, sizeof(buf));
    method_getArgumentType(m1, 0, buf, sizeof(buf));
    (void)old; (void)prev;
    return (int)(long)class_getMethodImplementation(cls, (void *)"one") +
           (int)method_getNumberOfArguments(m1) +
           (method_getTypeEncoding(m1) != 0) + (method_getName(m2) != 0) +
           (method_getImplementation(m1) != 0);
}
static int replacement_impl(id self, void *cmd) { (void)self; (void)cmd; return 9; }
EOF

cat > "$TMP/bridging.m" <<'EOF'
typedef unsigned long CFTypeID;
typedef const void *CFTypeRef;
typedef const void *CFStringRef;
typedef const void *CFArrayRef;
typedef const void *CFDataRef;
typedef const void *CFNumberRef;
extern CFTypeID CFGetTypeID(CFTypeRef cf);
extern CFTypeID CFStringGetTypeID(void);
extern CFTypeID CFArrayGetTypeID(void);
extern CFTypeID CFNumberGetTypeID(void);
extern CFTypeID CFDataGetTypeID(void);
extern CFTypeRef CFRetain(CFTypeRef cf);
extern void CFRelease(CFTypeRef cf);
extern long CFStringGetLength(CFStringRef s);
__attribute__((objc_root_class))
@interface NSObject { Class isa; }
+ (id)alloc;
- (id)init;
- (unsigned long)count;
@end
@interface NSString : NSObject
+ (id)stringWithFormat:(id)fmt, ...;
@end
@interface NSConstantString : NSString
@end
@interface NSArray : NSObject
+ (id)arrayWithObject:(id)o;
@end
@interface NSDictionary : NSObject
+ (id)dictionaryWithObjectsAndKeys:(id)first, ...;
@end
@interface NSNumber : NSObject
+ (id)numberWithInt:(int)v;
@end
@interface NSData : NSObject
+ (id)dataWithBytes:(const void *)b length:(unsigned long)n;
@end
@interface NSA : NSObject
@end
int use_bridging(NSArray *arr, NSNumber *num, NSData *data, NSDictionary *dict) {
    NSString *s = [NSString stringWithFormat:@"x%d", 7];
    CFStringRef cf = (CFStringRef)(__bridge void *)s;
    CFArrayRef ca = (CFArrayRef)(__bridge void *)arr;
    CFNumberRef cn = (CFNumberRef)(__bridge void *)num;
    CFDataRef cd = (CFDataRef)(__bridge void *)data;
    CFTypeID t = CFGetTypeID(cf);
    if (t == CFStringGetTypeID()) CFRelease(CFRetain(cf));
    return (int)CFStringGetLength(cf) + (int)[arr count] +
           (ca != 0) + (cn != 0) + (cd != 0) + (dict != 0);
}
EOF

cat > "$TMP/invocation.m" <<'EOF'
typedef unsigned long NSUInteger;
__attribute__((objc_root_class))
@interface NSObject { Class isa; }
+ (id)alloc;
+ (id)instanceMethodSignatureForSelector:(void *)sel;
- (id)init;
- (id)methodSignatureForSelector:(void *)sel;
- (void)performSelector:(void *)sel;
- (void)performSelector:(void *)sel withObject:(id)obj;
- (void)performSelector:(void *)sel withObject:(id)obj withObject:(id)obj2;
@end
@interface NSMethodSignature : NSObject
+ (id)signatureWithObjCTypes:(const char *)types;
- (NSUInteger)numberOfArguments;
- (const char *)methodReturnType;
- (NSUInteger)methodReturnLength;
- (const char *)getArgumentTypeAtIndex:(NSUInteger)idx;
@end
@interface NSInvocation : NSObject
+ (id)invocationWithMethodSignature:(id)sig;
- (void)setTarget:(id)target;
- (id)target;
- (void)setSelector:(void *)sel;
- (void *)selector;
- (void)setArgument:(void *)arg atIndex:(long)idx;
- (void)getArgument:(void *)arg atIndex:(long)idx;
- (void)setReturnValue:(void *)ret;
- (void)getReturnValue:(void *)ret;
- (void)invoke;
- (void)invokeWithTarget:(id)target;
- (void)retainArguments;
- (char)argumentsRetained;
- (id)methodSignature;
@end
@interface Adder : NSObject
- (int)add:(int)a with:(int)b;
- (int)ping;
@end
@implementation Adder
- (int)add:(int)a with:(int)b { return a + b; }
- (int)ping { return 3; }
@end
int use_invocation(Adder *a) {
    void *sel = (void *)"add:with:";
    id sig = [Adder instanceMethodSignatureForSelector:sel];
    if (!sig) return 0;
    NSUInteger n = [sig numberOfArguments];
    const char *rt = [sig methodReturnType];
    NSUInteger rl = [sig methodReturnLength];
    const char *at = [sig getArgumentTypeAtIndex:2];
    id inv = [NSInvocation invocationWithMethodSignature:sig];
    [inv setTarget:a];
    [inv setSelector:sel];
    int x = 5, y = 7, r = 0;
    [inv setArgument:&x atIndex:2];
    [inv setArgument:&y atIndex:3];
    [inv invoke];
    [inv getReturnValue:&r];
    [inv retainArguments];
    [inv invokeWithTarget:a];
    [inv setReturnValue:&r];
    [inv getArgument:&x atIndex:2];
    [a performSelector:(void *)"ping"];
    [a performSelector:(void *)"add:with:"
             withObject:(__bridge id)(void *)&x
             withObject:(__bridge id)(void *)&y];
    return (int)n + (int)rl + (int)(long)rt + (int)(long)at +
           (int)(long)(__bridge void *)[inv target] +
           (int)(long)[inv selector] +
           (int)(long)(__bridge void *)[inv methodSignature] +
           [inv argumentsRetained];
}
EOF

cat > "$TMP/proxy.m" <<'EOF'
__attribute__((objc_root_class))
@interface NSObject { Class isa; }
+ (id)alloc;
- (id)init;
@end
__attribute__((objc_root_class))
@interface NSProxy { Class isa; }
+ (id)alloc;
- (id)init;
- (void *)methodSignatureForSelector:(void *)sel;
- (void)forwardInvocation:(id)inv;
- (void)performSelector:(void *)sel;
@end
@interface NSMethodSignature : NSObject
@end
@interface NSInvocation : NSObject
- (void)invokeWithTarget:(id)target;
- (void)performSelector:(void *)sel withObject:(id)obj;
@end
@interface MyProxy : NSProxy {
    id _target;
}
- (void)setTarget:(id)t;
@end
@implementation MyProxy
- (void)setTarget:(id)t { _target = t; }
- (void *)methodSignatureForSelector:(void *)sel {
    return [super methodSignatureForSelector:sel];
}
- (void)forwardInvocation:(NSInvocation *)inv {
    [inv invokeWithTarget:_target];
}
@end
int use_proxy(MyProxy *p) {
    [p performSelector:(void *)"ping"];
    return (int)(long)[p methodSignatureForSelector:(void *)"ping"];
}
EOF

cat > "$TMP/hfa.m" <<'EOF'
typedef double CGFloat;
typedef struct CGPoint { CGFloat x; CGFloat y; } CGPoint;
typedef struct CGSize { CGFloat width; CGFloat height; } CGSize;
typedef struct CGRect { CGPoint origin; CGSize size; } CGRect;
typedef struct _NSRange { unsigned long location; unsigned long length; } NSRange;
__attribute__((objc_root_class))
@interface NSObject { Class isa; }
+ (id)alloc;
- (id)init;
@end
@interface HFAView : NSObject {
    CGPoint _pt;
    CGSize _sz;
    CGRect _frame;
    NSRange _rng;
}
@property (nonatomic, assign) CGPoint pt;
@property (nonatomic, assign) CGSize sz;
@property (nonatomic, assign) CGRect frame;
@property (nonatomic, assign) NSRange rng;
@end
@implementation HFAView
@dynamic pt;
@dynamic sz;
@dynamic frame;
@dynamic rng;
@end
int use_hfa(HFAView *v, CGFloat x) {
    CGPoint p = [v pt];
    p.x = p.x + x;
    [v setPt:p];
    CGSize s = [v sz];
    s.width = s.width + 1.0;
    [v setSz:s];
    CGRect r = [v frame];
    r.size.width = r.size.width + x;
    [v setFrame:r];
    NSRange rg = [v rng];
    rg.length = rg.length + 1;
    [v setRng:rg];
    return (int)r.size.width + (int)rg.length;
}
EOF

cat > "$TMP/kvocoll.m" <<'EOF'
typedef unsigned long NSUInteger;
typedef signed char BOOL;
__attribute__((objc_root_class))
@interface NSObject { Class isa; }
+ (id)alloc;
- (id)init;
- (void)addObserver:(id)o forKeyPath:(id)kp options:(unsigned long)opt context:(void *)ctx;
- (void)removeObserver:(id)o forKeyPath:(id)kp;
- (void)postNotificationName:(id)name object:(id)obj;
@end
@interface NSMutableArray : NSObject
- (void)addObject:(id)o;
- (void)removeLastObject;
- (NSUInteger)count;
@end
@interface NSMutableDictionary : NSObject
- (void)setObject:(id)o forKey:(id)k;
- (void)removeObjectForKey:(id)k;
- (NSUInteger)count;
@end
@interface NSNotificationCenter : NSObject
+ (id)defaultCenter;
- (id)addObserverForName:(id)name object:(id)obj queue:(id)q usingBlock:(void (^)(id))blk;
@end
@interface NSString : NSObject
@end
@interface NSConstantString : NSString
@end
@interface KVOCObs : NSObject
@end
@implementation KVOCObs
- (void)observeValueForKeyPath:(id)kp ofObject:(id)o change:(id)ch context:(void *)c {
}
@end
int use_kvocoll(NSMutableArray *a, NSMutableDictionary *d, KVOCObs *o) {
    id kp = @"count";
    [a addObserver:o forKeyPath:kp options:1 context:(void *)0x1];
    [a addObject:o];
    [a removeLastObject];
    [d addObserver:o forKeyPath:kp options:7 context:(void *)0x2];
    [d setObject:o forKey:kp];
    [d removeObjectForKey:kp];
    NSNotificationCenter *c = [NSNotificationCenter defaultCenter];
    id tok = [c addObserverForName:@"notif" object:0 queue:0 usingBlock:^(id n) { (void)n; }];
    return (int)[a count] + (int)[d count] + (tok != 0);
}
EOF

cat > "$TMP/invfp.m" <<'EOF'
typedef double CGFloat;
typedef struct CGPoint { CGFloat x; CGFloat y; } CGPoint;
__attribute__((objc_root_class))
@interface NSObject { Class isa; }
+ (id)alloc;
+ (id)instanceMethodSignatureForSelector:(void *)sel;
- (id)init;
- (id)invocationWithMethodSignature:(id)sig;
- (void)setTarget:(id)t;
- (void)setSelector:(void *)sel;
- (void)setArgument:(void *)arg atIndex:(long)idx;
- (void)getArgument:(void *)arg atIndex:(long)idx;
- (void)setReturnValue:(void *)ret;
- (void)getReturnValue:(void *)ret;
- (void)invoke;
- (void)invokeWithTarget:(id)t;
@end
@interface FPAdder : NSObject
- (double)addD:(double)a to:(double)b;
- (CGPoint)shift:(CGPoint)p by:(double)d;
- (double)scale;
@end
@implementation FPAdder
- (double)addD:(double)a to:(double)b { return a + b; }
- (CGPoint)shift:(CGPoint)p by:(double)d { p.x = p.x + d; return p; }
- (double)scale { return 2.5; }
@end
int use_invfp(FPAdder *a) {
    void *sel = (void *)"addD:to:";
    id sig = [FPAdder instanceMethodSignatureForSelector:sel];
    id inv = [FPAdder invocationWithMethodSignature:sig];
    double x = 1.5, y = 2.5, r = 0.0;
    [inv setTarget:a];
    [inv setSelector:sel];
    [inv setArgument:&x atIndex:2];
    [inv setArgument:&y atIndex:3];
    [inv invoke];
    [inv getReturnValue:&r];
    CGPoint p = [a shift:(CGPoint){1.0, 2.0} by:3.0];
    return (int)(p.x + r + [a addD:x to:y] + [a scale]);
}
EOF

cat > "$TMP/invstruct.m" <<'EOF'
typedef unsigned long NSUInteger;
typedef struct _NSRange { unsigned long location; unsigned long length; } NSRange;
__attribute__((objc_root_class))
@interface NSObject { Class isa; }
+ (id)alloc;
+ (id)instanceMethodSignatureForSelector:(void *)sel;
- (id)init;
- (id)invocationWithMethodSignature:(id)sig;
- (void)setTarget:(id)t;
- (void)setSelector:(void *)sel;
- (void)setArgument:(void *)arg atIndex:(long)idx;
- (void)getArgument:(void *)arg atIndex:(long)idx;
- (void)setReturnValue:(void *)ret;
- (void)getReturnValue:(void *)ret;
- (void)invoke;
- (void)invokeWithTarget:(id)t;
@end
@interface RangeKeeper : NSObject
- (NSRange)rangeByShifting:(NSRange)r;
- (void)setRange:(NSRange)r;
- (NSRange)range;
@end
@implementation RangeKeeper
- (NSRange)rangeByShifting:(NSRange)r { r.location = r.location + 1; return r; }
- (void)setRange:(NSRange)r { (void)r; }
- (NSRange)range { NSRange r = {1, 2}; return r; }
@end
int use_invstruct(RangeKeeper *k) {
    void *sel = (void *)"rangeByShifting:";
    id sig = [RangeKeeper instanceMethodSignatureForSelector:sel];
    id inv = [RangeKeeper invocationWithMethodSignature:sig];
    NSRange in = {4, 5}, out = {0, 0};
    [inv setTarget:k];
    [inv setSelector:sel];
    [inv setArgument:&in atIndex:2];
    [inv invoke];
    [inv getReturnValue:&out];
    NSRange r = [k rangeByShifting:in];
    [k setRange:r];
    return (int)(out.location + r.length + [k range].location);
}
EOF

cat > "$TMP/coll.m" <<'EOF'
typedef unsigned long NSUInteger;
typedef signed char BOOL;
__attribute__((objc_root_class))
@interface NSObject { Class isa; }
+ (id)alloc;
- (id)init;
- (NSUInteger)count;
@end
@interface NSData : NSObject
- (const void *)bytes;
- (NSUInteger)length;
@end
@interface NSMutableData : NSData
+ (id)dataWithCapacity:(NSUInteger)c;
+ (id)dataWithLength:(NSUInteger)n;
- (void *)mutableBytes;
- (void)appendBytes:(const void *)b length:(NSUInteger)n;
- (void)appendData:(NSData *)d;
- (void)setLength:(NSUInteger)n;
@end
@interface NSSet : NSObject
+ (id)set;
+ (id)setWithObject:(id)o;
+ (id)setWithObjects:(id)first, ...;
- (NSUInteger)count;
- (id)anyObject;
- (id)allObjects;
- (BOOL)containsObject:(id)o;
@end
@interface NSMutableSet : NSSet
- (void)addObject:(id)o;
- (void)removeObject:(id)o;
@end
@interface NSOrderedSet : NSObject
+ (id)orderedSetWithObjects:(id)first, ...;
- (NSUInteger)count;
- (id)objectAtIndex:(NSUInteger)i;
- (NSUInteger)indexOfObject:(id)o;
- (id)firstObject;
- (id)lastObject;
- (id)array;
@end
@interface NSIndexPath : NSObject
+ (id)indexPathWithIndex:(NSUInteger)i;
+ (id)indexPathWithIndexes:(const NSUInteger *)ix length:(NSUInteger)n;
- (id)indexPathByAddingIndex:(NSUInteger)i;
- (id)indexPathByRemovingLastIndex;
- (NSUInteger)indexAtPosition:(NSUInteger)i;
- (NSUInteger)length;
@end
@interface NSNumber : NSObject
+ (id)numberWithUnsignedLongLong:(unsigned long long)v;
- (unsigned long long)unsignedLongLongValue;
@end
int use_coll(NSSet *s, NSOrderedSet *os, NSIndexPath *ip, NSMutableData *md) {
    NSMutableSet *ms = [NSMutableSet setWithObject:s];
    [ms addObject:os];
    [ms removeObject:s];
    id arr = [os array];
    id ip2 = [ip indexPathByAddingIndex:4];
    NSMutableData *d = [NSMutableData dataWithLength:8];
    [d appendBytes:(const void *)"ab" length:2];
    [d setLength:4];
    NSNumber *n = [NSNumber numberWithUnsignedLongLong:9ULL];
    return (int)[ms count] + (int)[os indexOfObject:s] + (int)[ip length] +
           (int)[ip2 indexAtPosition:0] + (int)[d length] +
           (int)[n unsignedLongLongValue] + (arr != 0) + (md != 0) +
           (int)[os objectAtIndex:0] + (int)[[ms allObjects] count];
}
EOF

cat > "$TMP/bridging2.m" <<'EOF'
typedef unsigned long CFTypeID;
typedef const void *CFTypeRef;
typedef const void *CFStringRef;
typedef const void *CFArrayRef;
typedef const void *CFDictionaryRef;
typedef const void *CFDataRef;
typedef const void *CFNumberRef;
typedef const void *CFBooleanRef;
typedef const void *CFURLRef;
typedef const void *CFDateRef;
typedef double CFAbsoluteTime;
typedef unsigned char Boolean;
typedef signed char BOOL;
typedef long CFIndex;
typedef long CFNumberType;
extern CFTypeID CFGetTypeID(CFTypeRef cf);
extern CFTypeID CFStringGetTypeID(void);
extern CFTypeID CFBooleanGetTypeID(void);
extern CFTypeID CFURLGetTypeID(void);
extern CFTypeID CFDateGetTypeID(void);
extern CFTypeID CFNumberGetTypeID(void);
extern CFTypeID CFDataGetTypeID(void);
extern CFTypeID CFDictionaryGetTypeID(void);
extern Boolean CFBooleanGetValue(CFBooleanRef b);
extern CFBooleanRef kCFBooleanTrue;
extern CFBooleanRef kCFBooleanFalse;
extern CFURLRef CFURLCreateWithFileSystemPath(CFTypeRef alloc, CFStringRef path, long style, Boolean isDir);
extern CFURLRef CFURLCreateFromFileSystemRepresentation(CFTypeRef alloc, const unsigned char *buf, CFIndex len, Boolean isDir);
extern Boolean CFURLGetFileSystemRepresentation(CFURLRef url, Boolean resolve, unsigned char *buf, CFIndex len);
extern CFStringRef CFURLCopyPath(CFURLRef url);
extern CFDateRef CFDateCreate(CFTypeRef alloc, CFAbsoluteTime at);
extern CFAbsoluteTime CFDateGetAbsoluteTime(CFDateRef d);
extern CFNumberRef CFNumberCreate(CFTypeRef alloc, CFIndex type, const void *value);
extern CFIndex CFNumberGetType(CFNumberRef n);
extern Boolean CFNumberGetValue(CFNumberRef n, CFIndex type, void *value);
extern CFDictionaryRef CFDictionaryCreate(CFTypeRef alloc, const void **keys, const void **vals, CFIndex n, const void *kcb, const void *vcb);
extern CFIndex CFDictionaryGetCount(CFDictionaryRef d);
extern const void *CFDictionaryGetValue(CFDictionaryRef d, const void *key);
extern Boolean CFDictionaryGetValueIfPresent(CFDictionaryRef d, const void *key, const void **val);
extern CFStringRef CFStringCreateWithCString(CFTypeRef alloc, const char *s, unsigned long enc);
extern CFTypeRef CFRetain(CFTypeRef cf);
extern void CFRelease(CFTypeRef cf);
__attribute__((objc_root_class))
@interface NSObject { Class isa; }
+ (id)alloc;
- (id)init;
@end
@interface NSString : NSObject
@end
@interface NSConstantString : NSString
@end
@interface NSURL : NSObject
- (id)initWithString:(id)s;
- (id)path;
@end
@interface NSDate : NSObject
+ (id)dateWithTimeIntervalSinceReferenceDate:(double)t;
- (double)timeIntervalSinceReferenceDate;
@end
@interface NSNumber : NSObject
+ (id)numberWithBool:(BOOL)b;
+ (id)numberWithLongLong:(long long)v;
- (BOOL)boolValue;
- (long long)longLongValue;
@end
@interface NSMutableDictionary : NSObject
- (void)setObject:(id)o forKey:(id)k;
@end
@interface NSDictionary : NSObject
- (unsigned long)count;
@end
int use_bridging2(NSURL *url, NSDate *date, NSNumber *num, NSDictionary *dict) {
    Boolean b = CFBooleanGetValue(kCFBooleanTrue);
    CFBooleanRef bf = kCFBooleanFalse;
    CFAbsoluteTime at = CFDateGetAbsoluteTime(CFDateCreate(0, 1.0));
    CFNumberRef cf = CFNumberCreate(0, 13, &at);
    CFNumberType t = CFNumberGetType(cf);
    CFURLRef u = CFURLCreateWithFileSystemPath(0, (CFStringRef)(__bridge void *)@"a", 0, 0);
    unsigned char buf[16];
    CFURLGetFileSystemRepresentation(u, 0, buf, 16);
    CFTypeID ids = CFGetTypeID(u);
    CFIndex n = CFDictionaryGetCount((CFDictionaryRef)(__bridge void *)dict);
    const void *v = CFDictionaryGetValue((CFDictionaryRef)(__bridge void *)dict, (const void *)"k");
    const void *v2 = 0;
    CFDictionaryGetValueIfPresent((CFDictionaryRef)(__bridge void *)dict, (const void *)"k", &v2);
    return (int)b + (int)(bf != 0) + (int)t + (int)ids + (int)n + (v != 0) +
           (int)[url path] + (at != 0) + (int)[date timeIntervalSinceReferenceDate] +
           (int)[num longLongValue] + (int)CFDateGetTypeID() +
           (int)CFBooleanGetTypeID() + (int)CFURLGetTypeID();
}
EOF

cat > "$TMP/notifq.m" <<'EOF'
typedef unsigned long NSUInteger;
__attribute__((objc_root_class))
@interface NSObject { Class isa; }
+ (id)alloc;
- (id)init;
@end
@interface NSNotification : NSObject
@end
@interface NSNotificationQueue : NSObject
+ (id)defaultQueue;
- (void)enqueueNotification:(NSNotification *)n postingStyle:(unsigned long)s coalesceMask:(unsigned long)m forModes:(id)modes;
- (void)enqueueNotification:(NSNotification *)n;
- (void)dequeueNotificationsMatching:(NSNotification *)n coalesceMask:(unsigned long)m;
@end
@interface NSNotificationCenter : NSObject
+ (id)defaultCenter;
- (void)addObserver:(id)o selector:(void *)sel name:(id)n object:(id)obj;
- (void)postNotificationName:(id)n object:(id)o;
- (void)postNotificationName:(id)n object:(id)o userInfo:(id)u;
- (id)addObserverForName:(id)n object:(id)o queue:(id)q usingBlock:(void (^)(id))blk;
@end
@interface NSString : NSObject
@end
@interface NSConstantString : NSString
@end
extern unsigned long mb_dispatch_main_queue_pump(void);
int use_notifq(NSNotification *n) {
    NSNotificationQueue *q = [NSNotificationQueue defaultQueue];
    [q enqueueNotification:n postingStyle:2 coalesceMask:1 forModes:0];
    [q enqueueNotification:n];
    [q dequeueNotificationsMatching:n coalesceMask:2];
    NSNotificationCenter *c = [NSNotificationCenter defaultCenter];
    [c postNotificationName:(id)@"a" object:0];
    [c postNotificationName:(id)@"a" object:0 userInfo:0];
    id t = [c addObserverForName:(id)@"a" object:0 queue:(id)@"q" usingBlock:^(id x) { (void)x; }];
    return (int)mb_dispatch_main_queue_pump() + (t != 0);
}
EOF

for name in props blocks protocol assoc varargs kvc kvo sync fastenum swizzle bridging invocation proxy hfa kvocoll invfp invstruct coll bridging2 notifq; do
  echo
  if ! "$CLANG" "${TARGET[@]}" "${CFLAGS[@]}" -c "$TMP/$name.m" -o "$TMP/$name.o" 2>"$TMP/$name.log"; then
    echo "== $name: COMPILE FAILED =="
    sed -n '1,12p' "$TMP/$name.log"
    continue
  fi
done

# ---------------------------------------------------------------- digest
# Apple-default constant CF strings: clang emits an isa data reference to
# ___CFConstantStringClassReference for @"..." literals (probe compiled
# without -fno-constant-cfstrings, the only flag difference).
CFSFLAGS=()
for cf_f in "${CFLAGS[@]}"; do
  if [ "$cf_f" != "-fno-constant-cfstrings" ]; then CFSFLAGS+=("$cf_f"); fi
done
cat > "$TMP/cfsref.m" <<'EOF'
typedef unsigned long NSUInteger;
__attribute__((objc_root_class))
@interface NSObject { Class isa; }
@end
@interface NSString : NSObject
- (NSUInteger)length;
@end
@interface NSConstantString : NSString
@end
int use_cfsref(void) {
    NSString *s = @"hello";
    return (int)[s length];
}
EOF
if ! "$CLANG" "${TARGET[@]}" "${CFSFLAGS[@]}" -c "$TMP/cfsref.m" -o "$TMP/cfsref.o" 2>"$TMP/cfsref.log"; then
  echo "== cfsref: COMPILE FAILED =="
  sed -n '1,12p' "$TMP/cfsref.log"
fi

section "props: undefined symbols (llvm-nm -u props.o)"
have llvm-nm && llvm-nm -u "$TMP/props.o" 2>/dev/null | head -30

section "props: property metadata (llvm-objdump --objc-meta-data)"
if have llvm-objdump && [ -f "$TMP/props.o" ]; then
  llvm-objdump --macho --objc-meta-data "$TMP/props.o" 2>/dev/null |
    grep -E 'PROP_LIST|PROP_PROTO|Base Properties|Name|Attributes|property|0x.*0x' |
    head -14
  if [ "$FULL" = 1 ]; then
    llvm-objdump --macho --objc-meta-data "$TMP/props.o" 2>/dev/null | head -120
  fi
fi

section "blocks: undefined symbols and block symbols (llvm-nm)"
have llvm-nm && llvm-nm -u "$TMP/blocks.o" 2>/dev/null | head -20
have llvm-nm && llvm-nm -n "$TMP/blocks.o" 2>/dev/null |
  grep -E 'block|Block|NSConcrete|BYREF' | head -14

section "blocks: descriptor data and relocations"
if have llvm-objdump && [ -f "$TMP/blocks.o" ]; then
  llvm-objdump -s -j __DATA,__data "$TMP/blocks.o" 2>/dev/null | head -14
  llvm-objdump --macho --reloc "$TMP/blocks.o" 2>/dev/null | head -22
fi

section "assoc: undefined symbols (llvm-nm -u assoc.o)"
have llvm-nm && llvm-nm -u "$TMP/assoc.o" 2>/dev/null | head -10

section "protocol: undefined symbols and protocol symbols (llvm-nm)"
have llvm-nm && llvm-nm -u "$TMP/protocol.o" 2>/dev/null | head -14
have llvm-nm && llvm-nm -n "$TMP/protocol.o" 2>/dev/null |
  grep -E 'PROTOCOL|MY_PROTO|PROP' | head -14

section "protocol: protocol_t dump (llvm-objdump --objc-meta-data)"
if have llvm-objdump && [ -f "$TMP/protocol.o" ]; then
  llvm-objdump --macho --objc-meta-data "$TMP/protocol.o" 2>/dev/null | head -48
fi

section "varargs: undefined symbols (llvm-nm -u varargs.o)"
have llvm-nm && llvm-nm -u "$TMP/varargs.o" 2>/dev/null | head -10

section "varargs: test_varargs disassembly"
if have llvm-objdump && [ -f "$TMP/varargs.o" ]; then
  llvm-objdump -d --no-show-raw-insn "$TMP/varargs.o" 2>/dev/null |
    awk '/<_test_varargs>:/{p=1} p{print} p&&/^$/{exit}' | head -40
fi

section "wave 3 probes: undefined symbols (llvm-nm -u)"
for name in kvc kvo sync fastenum swizzle bridging invocation proxy; do
  if [ -f "$TMP/$name.o" ]; then
    echo "-- $name --"
    have llvm-nm && llvm-nm -u "$TMP/$name.o" 2>/dev/null | head -40
  fi
done

section "sync: use_sync disassembly (objc_sync_enter/exit calls)"
if have llvm-objdump && [ -f "$TMP/sync.o" ]; then
  llvm-objdump -d --no-show-raw-insn "$TMP/sync.o" 2>/dev/null |
    awk '/use_sync>:/{p=1} p{print} p&&/^$/{exit}' | head -60
fi

section "fastenum: sum_array disassembly (countByEnumerating + mutation)"
if have llvm-objdump && [ -f "$TMP/fastenum.o" ]; then
  llvm-objdump -d --no-show-raw-insn "$TMP/fastenum.o" 2>/dev/null |
    awk '/sum_array>:/{p=1} p{print} p&&/^$/{exit}' | head -80
  llvm-objdump -s -j __DATA,__objc_selrefs "$TMP/fastenum.o" 2>/dev/null | head -12
fi

section "kvo/fastenum/invocation/proxy: ObjC metadata class names"
for name in kvo fastenum invocation proxy kvc; do
  if have llvm-objdump && [ -f "$TMP/$name.o" ]; then
    echo "-- $name --"
    llvm-objdump --macho --objc-meta-data "$TMP/$name.o" 2>/dev/null |
      grep -E 'Name|name|0x.*0x' | head -24
  fi
done

section "bridging: undefined CF symbols"
have llvm-nm && [ -f "$TMP/bridging.o" ] &&
  llvm-nm -u "$TMP/bridging.o" 2>/dev/null | grep -E 'CF|_OBJC' | head -20

section "wave 4 probes: undefined symbols (llvm-nm -u)"
for name in hfa kvocoll invfp invstruct coll bridging2 notifq; do
  if [ -f "$TMP/$name.o" ]; then
    echo "-- $name --"
    have llvm-nm && llvm-nm -u "$TMP/$name.o" 2>/dev/null | head -40
  fi
done

section "wave 4: HFA property attributes and getter/setter metadata"
if have llvm-objdump && [ -f "$TMP/hfa.o" ]; then
  llvm-objdump --macho --objc-meta-data "$TMP/hfa.o" 2>/dev/null |
    grep -E 'PROP_NAME_ATTR|attributes' | head -40
fi

section "wave 4: use_hfa disassembly (HFA argument/return registers)"
if have llvm-objdump && [ -f "$TMP/hfa.o" ]; then
  llvm-objdump -d --no-show-raw-insn "$TMP/hfa.o" 2>/dev/null |
    awk '/use_hfa>:/{p=1} p{print} p&&/^$/{exit}' | head -70
fi

section "wave 4: use_invfp / use_invstruct disassembly (FP/struct args)"
for name in invfp invstruct; do
  if have llvm-objdump && [ -f "$TMP/$name.o" ]; then
    echo "-- $name --"
    llvm-objdump -d --no-show-raw-insn "$TMP/$name.o" 2>/dev/null |
      awk '/use_inv/{p=1} p{print} p&&/^$/{exit}' | head -60
  fi
done

section "wave 4: kvocoll / coll / bridging2 / notifq metadata class names"
for name in kvocoll coll bridging2 notifq; do
  if have llvm-objdump && [ -f "$TMP/$name.o" ]; then
    echo "-- $name --"
    llvm-objdump --macho --objc-meta-data "$TMP/$name.o" 2>/dev/null |
      grep -E 'Name|name' | head -20
  fi
done

section "wave 4: Apple constant CF string probe (cfsref.o, -fconstant-cfstrings)"
if [ -f "$TMP/cfsref.o" ]; then
  have llvm-nm && llvm-nm -u "$TMP/cfsref.o" 2>/dev/null | head -12
  if have llvm-objdump; then
    llvm-objdump -s -j __DATA,__cfstring "$TMP/cfsref.o" 2>/dev/null | head -12
    llvm-objdump --macho --reloc "$TMP/cfsref.o" 2>/dev/null | grep -i -E 'CFConstant|constant' | head -6
  fi
else
  sed -n '1,12p' "$TMP/cfsref.log" 2>/dev/null
fi

echo
echo "inventory: done"
