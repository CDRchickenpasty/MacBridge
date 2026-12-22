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

for name in props blocks protocol assoc varargs kvc kvo sync fastenum swizzle bridging invocation proxy; do
  echo
  if ! "$CLANG" "${TARGET[@]}" "${CFLAGS[@]}" -c "$TMP/$name.m" -o "$TMP/$name.o" 2>"$TMP/$name.log"; then
    echo "== $name: COMPILE FAILED =="
    sed -n '1,12p' "$TMP/$name.log"
    continue
  fi
done

# ---------------------------------------------------------------- digest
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

echo
echo "inventory: done"
