#!/usr/bin/env python3
"""gen_replacements.py — build standalone Apple-install-name replacement dylibs.

Each output is a thin ARM64 MH_DYLIB whose install name is the Apple path,
with an export trie that re-exports the whitelisted symbols to
/usr/lib/libSystem.B.dylib (ordinal 1). The MacBridge loader maps the Apple
install name to this file (DB3.1 A), then resolves each re-export through the
host libSystem shim table / ObjC class bridge (DB3.4 A).

Whitelists are generated from the owning agents' public sources/tables:
  libobjc.A       src/objc_runtime_dylib_bootstrap.c S("...") entries
  Foundation      src/foundation/foundation_init.c class creation,
                  src/foundation/ns_file_manager.c IO_SYM entries,
                  src/mb_foundation_io.h NS*_class declarations
  AppKit          src/appkit/ns_object_stub.c AK_F/AK_D entries and classes,
                  src/appkit/ns_appkit_classes.c create_appkit_class names
  CoreFoundation  src/cf/cf_string.c g_cf_shims CF_F/CF_D entries
  CoreGraphics    src/cg/cg_context.c g_cg_shims CG_F entries
  CoreText        src/ct/ct_font.c g_ct_shims CT_F entries
  Dispatch        src/libdispatch/dispatch.c g_dq_syms DF entries,
                  src/foundation/ns_operation_queue.c NSOperation classes
  Security        no Security symbols implemented in this wave (empty trie)

Usage: python3 src/replacements/gen_replacements.py [--root REPO] <outdir>
"""
import os
import re
import sys


def read_text(root, rel):
    try:
        with open(os.path.join(root, rel), "r", encoding="utf-8") as f:
            return f.read()
    except OSError:
        return ""


def table_block(text, marker):
    start = text.find(marker)
    if start < 0:
        return ""
    end = text.find("};", start)
    if end < 0:
        end = len(text)
    return text[start:end]


def macro_idents(text, marker, macros):
    block = table_block(text, marker)
    out = []
    for m in macros:
        out += re.findall(r"\b%s\(([A-Za-z_][A-Za-z0-9_]*)\)" % m, block)
    return out


def macro_quoted(text, marker, macro):
    block = table_block(text, marker)
    return re.findall(r'\b%s\(\s*"([^"]+)"' % macro, block)


def uleb(n):
    out = bytearray()
    while True:
        b = n & 0x7F
        n >>= 7
        if n:
            out.append(b | 0x80)
        else:
            out.append(b)
            break
    return bytes(out)


def uleb5(n):
    """Fixed five-byte ULEB128 (offsets stay deterministic; the parser accepts
    non-minimal encodings)."""
    out = bytearray()
    for i in range(4):
        out.append(((n >> (7 * i)) & 0x7F) | 0x80)
    out.append((n >> 28) & 0x7F)
    return bytes(out)


def build_export_trie(names):
    root = {"children": {}, "terminal": False}
    for name in sorted(set(names)):
        if not name:
            continue
        node = root
        for ch in name.encode("utf-8"):
            node = node["children"].setdefault(
                ch, {"children": {}, "terminal": False})
        node["terminal"] = True

    # Re-export terminal: flags EXPORT_SYMBOL_FLAGS_REEXPORT (0x08),
    # ordinal 1 (/usr/lib/libSystem.B.dylib), empty import name (NUL).
    term_payload = uleb(0x08) + uleb(1) + b"\0"

    def payload(node):
        return term_payload if node["terminal"] else b""

    def subtree_size(node):
        p = payload(node)
        size = len(uleb(len(p))) + len(p) + 1
        for ch in sorted(node["children"]):
            size += 1 + 1 + 5 + subtree_size(node["children"][ch])
        return size

    out = bytearray()

    def emit_node(node):
        p = payload(node)
        children = sorted(node["children"])
        header = len(uleb(len(p))) + len(p) + 1 + len(children) * 7
        cur = len(out) + header
        offsets = []
        for ch in children:
            offsets.append(cur)
            cur += subtree_size(node["children"][ch])
        out.extend(uleb(len(p)))
        out.extend(p)
        out.append(len(children))
        for ch, off in zip(children, offsets):
            out.append(ch)
            out.append(0)
            out.extend(uleb5(off))
        for ch in children:
            emit_node(node["children"][ch])

    emit_node(root)
    return bytes(out)


def align(x, a):
    return (x + a - 1) & ~(a - 1)


def seg_cmd(name, vmaddr, vmsize, fileoff, filesize, initprot):
    return struct_pack_seg(name, vmaddr, vmsize, fileoff, filesize, initprot)


import struct

LC_SEGMENT_64 = 0x19
LC_ID_DYLIB = 0x0D
LC_LOAD_DYLIB = 0x0C
LC_DYLD_EXPORTS_TRIE = 0x80000033
LC_BUILD_VERSION = 0x32
PAGE = 0x1000


def struct_pack_seg(name, vmaddr, vmsize, fileoff, filesize, initprot):
    return struct.pack("<II16sQQQQIIII", LC_SEGMENT_64, 72,
                        name.encode().ljust(16, b"\0"), vmaddr, vmsize,
                        fileoff, filesize, 7, initprot, 0, 0)


def dylib_cmd(cmd, path):
    raw = path.encode("utf-8") + b"\0"
    cmdsize = align(24 + len(raw), 8)
    return struct.pack("<IIIIII", cmd, cmdsize, 24, 0, 0x10000, 0x10000) + \
        raw.ljust(cmdsize - 24, b"\0")


def build_version():
    return struct.pack("<IIIIII", LC_BUILD_VERSION, 24, 1, 0x000B0000,
                       0x000B0000, 0)


def emit_dylib(path, install_name, trie):
    linkedit_off = PAGE
    linkedit_size = len(trie)
    linkedit_vmsize = align(linkedit_size, PAGE)
    lcs = [
        struct_pack_seg("__TEXT", 0, PAGE, 0, 0, 5),
        struct_pack_seg("__LINKEDIT", PAGE, linkedit_vmsize, linkedit_off,
                        linkedit_size, 1),
        dylib_cmd(LC_ID_DYLIB, install_name),
        dylib_cmd(LC_LOAD_DYLIB, "/usr/lib/libSystem.B.dylib"),
        struct.pack("<IIII", LC_DYLD_EXPORTS_TRIE, 16, linkedit_off,
                    linkedit_size),
        build_version(),
    ]
    hdr = struct.pack("<IIIIIIII", 0xFEEDFACF, 0x0100000C, 0, 6, len(lcs),
                      sum(len(x) for x in lcs), 0, 0)
    buf = bytearray(hdr + b"".join(lcs))
    assert len(buf) <= PAGE, len(buf)
    buf.extend(b"\0" * (PAGE - len(buf)))
    buf.extend(trie)
    buf.extend(b"\0" * (linkedit_vmsize - len(trie)))
    with open(path, "wb") as f:
        f.write(buf)
    return len(trie)


def normalize(names):
    out = set()
    for n in names:
        if not n:
            continue
        n = n.strip()
        if not n:
            continue
        out.add(n if n.startswith("_") else "_" + n)
    return out


def class_symbols(names):
    out = set()
    for n in names:
        out.add("_OBJC_CLASS_$_" + n)
        out.add("_OBJC_METACLASS_$_" + n)
    return out


def extract(root):
    libs = []

    # libobjc.A: C's symbol surface table (S("name", fn) entries).
    boot = read_text(root, "src/objc_runtime_dylib_bootstrap.c")
    objc = set(re.findall(r'\bS\("([^"]+)"', boot))
    objc |= {
        "_objc_msgSend", "_objc_msgSend_fpret", "_objc_msgSend_stret",
        "_sel_registerName", "_objc_retain", "_objc_release",
        "_objc_getClass", "_objc_autoreleasePoolPush",
        "_objc_autoreleasePoolPop",
    }
    libs.append(("libobjc.A.dylib", "/usr/lib/libobjc.A.dylib", objc))

    # Foundation classes and H classes.
    fnd = read_text(root, "src/foundation/foundation_init.c")
    fnames = re.findall(r'mb_objc_host_class_create\(\s*"([A-Za-z_][A-Za-z0-9_]*)"',
                        fnd)
    fndcls = read_text(root, "src/foundation/ns_foundation_classes.c")
    fnames += re.findall(r'"(NS[A-Za-z0-9_]+)"', fndcls)
    fio = read_text(root, "src/mb_foundation_io.h")
    fnames += re.findall(r"extern void \*(NS[A-Za-z0-9_]+)_class\(void\);", fio)
    fnames += ["NSOperation", "NSOperationQueue"]
    fsyms = class_symbols(set(fnames))
    fsyms |= {"_NSLog", "_mb_nslog_va_shim"}
    fsyms |= set(re.findall(r'\bIO_SYM\(\s*"([^"]+)"',
                            read_text(root, "src/foundation/ns_file_manager.c")))
    libs.append(("Foundation",
                 "/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation",
                 fsyms))

    # AppKit.
    app = read_text(root, "src/appkit/ns_object_stub.c")
    anames = macro_idents(app, "g_appkit_shims[]", ["AK_F", "AK_D"])
    appcls = read_text(root, "src/appkit/ns_appkit_classes.c")
    anames += re.findall(r'create_appkit_class\(\s*"([A-Za-z_][A-Za-z0-9_]*)"',
                         appcls)
    anames += re.findall(r'\{ \s*"([A-Za-z_][A-Za-z0-9_]*)"\s*,\s*"NS',
                         table_block(app, "g_appkit_classes[]"))
    anames += ["NSApp"]
    appkit = set(anames) | class_symbols(
        {"NSApplication", "NSWindow", "NSView", "NSResponder", "NSTextField",
         "NSEvent"})
    libs.append(("AppKit",
                 "/System/Library/Frameworks/AppKit.framework/Versions/C/AppKit",
                 appkit))

    # CoreFoundation / CoreGraphics / CoreText.
    cf = macro_idents(read_text(root, "src/cf/cf_string.c"),
                      "g_cf_shims[]", ["CF_F", "CF_D"])
    libs.append(("CoreFoundation",
                 "/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation",
                 set(cf)))
    cg = macro_idents(read_text(root, "src/cg/cg_context.c"),
                      "g_cg_shims[]", ["CG_F"])
    libs.append(("CoreGraphics",
                 "/System/Library/Frameworks/CoreGraphics.framework/Versions/A/CoreGraphics",
                 set(cg)))
    ct = macro_idents(read_text(root, "src/ct/ct_font.c"),
                      "g_ct_shims[]", ["CT_F"])
    libs.append(("CoreText",
                 "/System/Library/Frameworks/CoreText.framework/Versions/A/CoreText",
                 set(ct)))

    # Dispatch.
    dispatch = read_text(root, "src/libdispatch/dispatch.c")
    dq = set(macro_quoted(dispatch, "g_dq_syms[]", "DF"))
    dq |= {"_dispatch_queue_attr_concurrent", "_dispatch_source_type_timer"}
    dq |= class_symbols({"NSOperation", "NSOperationQueue"})
    libs.append(("libdispatch.dylib", "/usr/lib/system/libdispatch.dylib", dq))

    # Security: no Security symbols are implemented in this wave.
    libs.append(("Security",
                 "/System/Library/Frameworks/Security.framework/Versions/A/Security",
                 set()))
    return libs


def main():
    root = None
    outdir = None
    args = sys.argv[1:]
    i = 0
    while i < len(args):
        if args[i] == "--root" and i + 1 < len(args):
            root = args[i + 1]
            i += 2
        elif args[i].startswith("-"):
            raise SystemExit("unknown option: " + args[i])
        else:
            outdir = args[i]
            i += 1
    if root is None:
        root = os.path.dirname(os.path.dirname(
            os.path.dirname(os.path.abspath(__file__))))
    if outdir is None:
        outdir = "."
    os.makedirs(outdir, exist_ok=True)

    manifest = []
    for filename, install_name, syms in extract(root):
        syms = normalize(syms)
        trie = build_export_trie(syms)
        path = os.path.join(outdir, filename)
        emit_dylib(path, install_name, trie)
        manifest.append((filename, install_name, len(syms), len(trie)))
        # Linker convenience names; the Mach-O install name is unchanged.
        if not filename.startswith("lib"):
            linkname = "lib" + filename + ".dylib"
            lp = os.path.join(outdir, linkname)
            if not os.path.lexists(lp):
                os.symlink(filename, lp)
    with open(os.path.join(outdir, "exports.txt"), "w",
              encoding="utf-8") as f:
        for filename, install_name, nsyms, ntrie in manifest:
            f.write("%s  %s  symbols=%d trie_bytes=%d\n" %
                    (filename, install_name, nsyms, ntrie))
    for filename, install_name, nsyms, ntrie in manifest:
        print("replacement %-20s %4d symbols %6d-byte trie  install_name=%s" %
              (filename, nsyms, ntrie, install_name))


if __name__ == "__main__":
    main()
