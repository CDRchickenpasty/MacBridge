#!/usr/bin/env bash
# T1 inventory — what clang -fobjc-arc emits on arm64-apple-macos11 for
# @property, blocks, @protocol, associated objects and variadic calls.
#
# Compiles small probe translation units with the same flags as
# run-agent-c.sh and prints the Objective-C metadata, undefined symbols,
# ObjC sections and the varargs call sequence so the runtime design
# (protocol_t layout, block ABI, property metadata, __NSLog call shape) is
# based on measured output rather than assumptions.
set -uo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CLANG="${CLANG:-clang}"
TARGET=(--target=arm64-apple-macos11)
CFLAGS=(-O0 -fobjc-arc -fobjc-exceptions -fno-constant-cfstrings
        -fobjc-runtime=macosx-11.0 -fblocks -fno-stack-protector
        -ffreestanding -fno-builtin -I "$HERE")
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

section() { echo; echo "===== $* ====="; }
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
@property (nonatomic, copy) id copyProp;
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
    [p setCopyProp:0];
    [p setWeakProp:0];
    [p setAssignProp:3];
    [p setAtomicStrong:0];
    return [p assignProp] + [p roProp] + [p isOn] + [p renamedGetter];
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
    Block_layout *copy = (Block_layout *)b;
    return r + g(3) + (copy->flags & 1) + (int)(long)obj;
}
EOF

cat > "$TMP/protocol.m" <<'EOF'
__attribute__((objc_root_class))
@interface NSObject { Class isa; }
- (int)conformsToProtocol:(void *)p;
@end
@protocol MyProto <NSObject>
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
- (int)value { return 1; }
- (void)extra {}
@end
int use_proto(Impl *i) {
    return [i conformsToProtocol:@protocol(MyProto)] + (int)(long)@protocol(SubProto);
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
extern void NSLog(NSString *fmt, ...);
int test_varargs(NSString *s) {
    NSLog(@"int %d obj %@ str %s dbl %.2f", 7, s, "x", 1.5);
    NSString *f = [NSString stringWithFormat:@"%d %@ %.1f", 3, s, 2.5];
    return (int)(long)f;
}
EOF

for name in props blocks protocol assoc varargs; do
  section "compile $name.m"
  if ! "$CLANG" "${TARGET[@]}" "${CFLAGS[@]}" -c "$TMP/$name.m" -o "$TMP/$name.o" 2>&1; then
    echo "inventory: compile failed for $name.m"
    continue
  fi
  echo "ok: $TMP/$name.o"

  section "$name: undefined symbols (llvm-nm -u)"
  if have llvm-nm; then llvm-nm -u "$TMP/$name.o"; else echo "(llvm-nm missing)"; fi

  section "$name: objc sections (llvm-objdump -h)"
  if have llvm-objdump; then
    llvm-objdump -h "$TMP/$name.o" | grep -E '__objc|__data|__cfstring|__text' || true
  else
    echo "(llvm-objdump missing)"
  fi

  section "$name: Objective-C metadata (llvm-objdump --macho --objc-meta-data)"
  if have llvm-objdump; then
    llvm-objdump --macho --objc-meta-data "$TMP/$name.o" 2>&1 | head -80
  fi

  section "$name: defined ObjC symbols (llvm-nm -n)"
  if have llvm-nm; then
    llvm-nm -n "$TMP/$name.o" | grep -E 'OBJC|block|Block|PROTOCOL|PROP' | head -40 || true
  fi
done

section "varargs: test_varargs disassembly"
if have llvm-objdump && [ -f "$TMP/varargs.o" ]; then
  llvm-objdump -d --no-show-raw-insn \
    --disassemble-symbols=test_varargs "$TMP/varargs.o" 2>&1 | head -60
fi

section "blocks: test_blocks disassembly"
if have llvm-objdump && [ -f "$TMP/blocks.o" ]; then
  llvm-objdump -d --no-show-raw-insn \
    --disassemble-symbols=test_blocks "$TMP/blocks.o" 2>&1 | head -80
fi

section "blocks: relocations"
if have llvm-objdump && [ -f "$TMP/blocks.o" ]; then
  llvm-objdump --macho --reloc "$TMP/blocks.o" 2>&1 | head -60
fi

echo
echo "inventory: done"
