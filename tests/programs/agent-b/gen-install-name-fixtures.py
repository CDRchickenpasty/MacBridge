#!/usr/bin/env python3
"""gen-install-name-fixtures.py — Wave 3 Apple-linked synthetic fixtures.

Generates:
  * apple-objc-main        MH_EXECUTE with LC_LOAD_DYLIB /usr/lib/libobjc.A.dylib
                           and a chained bind to _objc_msgSend (ordinal 1);
  * apple-missing-main     MH_EXECUTE with LC_LOAD_DYLIB QuickTime.framework;
  * apple-sections.dylib   dylib with __objc_stubs (16-byte stubs),
                           __objc_classrefs, __objc_superrefs, selrefs and
                           a valid LC_BUILD_VERSION with two tool records;
  * apple-bad-platform.dylib  LC_BUILD_VERSION platform 13 (explicit error);
  * apple-bad-buildsize.dylib LC_BUILD_VERSION ntools/cmdsize mismatch.

No Apple compiler is involved. These are synthetic fixtures built with
clang/ld64.lld (apple-objc.c) or hand-crafted Mach-O; they must not be
reported as real Apple-clang/Apple-ld output.

Usage: python3 gen-install-name-fixtures.py <outdir>
"""
import importlib.util
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
_spec = importlib.util.spec_from_file_location(
    "gen_chained_fixtures", os.path.join(HERE, "gen-chained-fixtures.py"))
GCF = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(GCF)

LC_SEGMENT_64 = 0x19
LC_ID_DYLIB = 0x0d
LC_LOAD_DYLIB = 0x0c
LC_BUILD_VERSION = 0x32
LC_MAIN = 0x80000028
MH_DYLIB = 6
MH_EXECUTE = 2
PAGE = 0x1000


def seg_cmd(name, vmaddr, vmsize, fileoff, filesize, initprot, sections=()):
    out = bytearray(struct.pack("<II16sQQQQIIII", LC_SEGMENT_64,
                                72 + len(sections) * 80,
                                name.encode().ljust(16, b"\0"), vmaddr,
                                vmsize, fileoff, filesize, 7, initprot,
                                len(sections), 0))
    for (sectname, segname, addr, size, offset, align, flags, res1, res2,
         res3) in sections:
        out += struct.pack("<16s16sQQIIIIIIII",
                           sectname.encode().ljust(16, b"\0"),
                           segname.encode().ljust(16, b"\0"), addr, size,
                           offset, align, 0, 0, flags, res1, res2, res3)
    assert len(out) == 72 + len(sections) * 80
    return bytes(out)


def dylib_cmd(cmd, path, timestamp=0, cur=0x10000, compat=0x10000):
    raw = path.encode() + b"\0"
    cmdsize = (24 + len(raw) + 7) & ~7
    return struct.pack("<IIIIII", cmd, cmdsize, 24, timestamp, cur, compat) + \
        raw.ljust(cmdsize - 24, b"\0")


def build_version(platform, minos, sdk, tools=(), cmdsize_override=None):
    n = len(tools)
    size = cmdsize_override if cmdsize_override is not None else 24 + n * 8
    out = bytearray(struct.pack("<IIIIII", LC_BUILD_VERSION, size, platform,
                                minos, sdk, n))
    for tool, version in tools:
        out += struct.pack("<II", tool, version)
    if cmdsize_override is not None:
        out = out[:size].ljust(size, b"\0")
    return bytes(out)


def emit_dylib(path, base, lcs, payload, file_size=0x1000):
    hdr = struct.pack("<IIIIIIII", 0xfeedfacf, 0x0100000c, 0, MH_DYLIB,
                      len(lcs), sum(len(x) for x in lcs), 0, 0)
    buf = bytearray(hdr + b"".join(lcs))
    assert len(buf) <= PAGE, len(buf)
    buf.extend(b"\0" * (PAGE - len(buf)))
    buf.extend(payload)
    if len(buf) < file_size:
        buf.extend(b"\0" * (file_size - len(buf)))
    with open(path, "wb") as f:
        f.write(buf)
    return path


def make_sections_dylib(outdir):
    base = 0x0
    text_vm = base
    data_vm = base + 0x2000
    text_sections = [
        ("__objc_methname", "__TEXT", text_vm + 0x1100, 12, 0x1100, 0, 2,
         0, 0, 0),
        ("__objc_stubs", "__TEXT", text_vm + 0x1200, 32, 0x1200, 0,
         0x80000408, 0, 16, 0),
    ]
    data_sections = [
        ("__objc_classlist", "__DATA", data_vm + 0x00, 16, 0x2000, 0, 0x00,
         0, 0, 0),
        ("__objc_classrefs", "__DATA", data_vm + 0x10, 16, 0x2010, 0, 0x07,
         0, 0, 0),
        ("__objc_superrefs", "__DATA", data_vm + 0x20, 8, 0x2020, 0, 0x07,
         0, 0, 0),
        ("__objc_selrefs", "__DATA", data_vm + 0x30, 24, 0x2030, 0, 0x07,
         0, 0, 0),
    ]
    lcs = [
        seg_cmd("__TEXT", text_vm, 0x2000, 0, 0x2000, 5, text_sections),
        seg_cmd("__DATA", data_vm, 0x1000, 0x2000, 0x1000, 3, data_sections),
        dylib_cmd(LC_ID_DYLIB, "apple-sections.dylib"),
        build_version(1, 0x000b0000, 0x000b0000,
                      [(3, 0x03b00000), (1, 0x0f000000)]),
    ]
    payload = bytearray(2 * PAGE)
    payload[0x1100 - PAGE:0x1100 - PAGE + 12] = b"hello\0world\0"
    # Three plausible clang-15 __objc_stubs entries (four 4-byte words each).
    for i in range(0, 32, 16):
        struct.pack_into("<IIII", payload, 0x1200 - PAGE + i,
                         0x90000001, 0xF9400021, 0x90000010, 0xF9400210)
    struct.pack_into("<QQ", payload, 0x2000 - PAGE + 0x00, 0x1111, 0x2222)
    struct.pack_into("<QQ", payload, 0x2000 - PAGE + 0x10, 0xa1a1, 0xa2a2)
    struct.pack_into("<Q", payload, 0x2000 - PAGE + 0x20, 0xb1b1)
    struct.pack_into("<QQQ", payload, 0x2000 - PAGE + 0x30, 0x3333, 0x4444,
                     0x5555)
    return emit_dylib(os.path.join(outdir, "apple-sections.dylib"), base, lcs,
                      bytes(payload), 0x3000)


def make_bad_dylib(outdir, name, build_cmd):
    lcs = [
        seg_cmd("__TEXT", 0, 0x1000, 0, 0, 5, ()),
        dylib_cmd(LC_ID_DYLIB, name),
        build_cmd,
    ]
    return emit_dylib(os.path.join(outdir, name), 0, lcs, b"", 0x1000)


def main():
    outdir = sys.argv[1] if len(sys.argv) > 1 else "."
    os.makedirs(outdir, exist_ok=True)

    # main importing _objc_msgSend through libobjc.A (ordinal 1)
    payload = GCF.chained_payload(
        2, [0x10], [], GCF.DATA_SIZE,
        imports=[("_objc_msgSend", 1, 0, 0)], imports_format=1)
    GCF.emit(os.path.join(outdir, "apple-objc-main"), 0x430000000,
             GCF.MH_EXECUTE, deps=("/usr/lib/libobjc.A.dylib",), main=True,
             chained_payload=payload,
             data_words={0x10: GCF.bind_word(0, 0, 0)})

    # main whose Apple framework dependency is not shipped
    GCF.emit(os.path.join(outdir, "apple-missing-main"), 0x431000000,
             GCF.MH_EXECUTE,
             deps=("/System/Library/Frameworks/QuickTime.framework/Versions/A/QuickTime",),
             main=True)

    make_sections_dylib(outdir)
    make_bad_dylib(outdir, "apple-bad-platform.dylib",
                   build_version(13, 0x000b0000, 0x000b0000, ()))
    # ntools says 1 but cmdsize is only 24 (no room for the tool record).
    make_bad_dylib(outdir, "apple-bad-buildsize.dylib",
                   build_version(1, 0x000b0000, 0x000b0000, [(3, 0x03b00000)],
                                 cmdsize_override=24))
    print("generated install-name fixtures in", outdir)


if __name__ == "__main__":
    main()
