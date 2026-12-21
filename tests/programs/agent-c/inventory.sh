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

for name in props blocks protocol assoc varargs; do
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

echo
echo "inventory: done"
