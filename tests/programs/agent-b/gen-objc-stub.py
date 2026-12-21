#!/usr/bin/env python3
"""gen-objc-stub.py — hand-crafted ARM64 Mach-O images with ObjC sections.

Produces a stub dylib and a stub executable whose __objc_classlist,
__objc_selrefs, __objc_protolist, __objc_catlist and __objc_methname
sections carry known fake pointers/bytes. No ObjC compiler is involved;
agent C will replace this with a real ObjC test binary later. Used by
host-test.c for section counts, data pointers and generic section readout.
"""
import os
import struct
import sys

MH_MAGIC_64 = 0xfeedfacf
CPU_TYPE_ARM64 = 0x0100000c
MH_EXECUTE = 2
MH_DYLIB = 6
LC_SEGMENT_64 = 0x19
LC_MAIN = 0x80000028
PAGE = 0x1000
FILE_SIZE = 0x3000
METHNAME = b"hello\0world\0"


def seg_cmd(name, vmaddr, vmsize, fileoff, filesize, initprot, sections):
    nsects = len(sections)
    cmdsize = 72 + nsects * 80
    out = bytearray(struct.pack("<II16sQQQQIIII", LC_SEGMENT_64, cmdsize,
                                name.encode().ljust(16, b"\0"), vmaddr, vmsize,
                                fileoff, filesize, 7, initprot, nsects, 0))
    for sectname, segname, addr, size, offset, flags in sections:
        out += struct.pack("<16s16sQQIIIIIIII",
                           sectname.encode().ljust(16, b"\0"),
                           segname.encode().ljust(16, b"\0"),
                           addr, size, offset, 0, 0, 0, flags, 0, 0, 0)
    assert len(out) == cmdsize
    return bytes(out)


def build(path, base, filetype):
    text_vm = base
    data_vm = base + 0x2000
    text_sections = [
        ("__objc_methname", "__TEXT", text_vm + 0x1100, len(METHNAME), 0x1100, 2),
    ]
    data_sections = [
        ("__objc_classlist", "__DATA", data_vm + 0x00, 16, 0x2000, 0),
        ("__objc_selrefs", "__DATA", data_vm + 0x10, 24, 0x2010, 0),
        ("__objc_protolist", "__DATA", data_vm + 0x30, 8, 0x2030, 0),
        ("__objc_catlist", "__DATA", data_vm + 0x40, 16, 0x2040, 0),
    ]
    lcs = [seg_cmd("__TEXT", text_vm, 0x2000, 0, 0x2000, 5, text_sections),
           seg_cmd("__DATA", data_vm, 0x1000, 0x2000, 0x1000, 3, data_sections)]
    if filetype == MH_EXECUTE:
        lcs.append(struct.pack("<IIQQ", LC_MAIN, 24, 0x1000, 0))
    hdr = struct.pack("<IIIIIIII", MH_MAGIC_64, CPU_TYPE_ARM64, 0, filetype,
                      len(lcs), sum(len(x) for x in lcs), 0, 0)
    buf = bytearray(hdr + b"".join(lcs))
    assert len(buf) < PAGE, len(buf)
    buf.extend(b"\0" * (FILE_SIZE - len(buf)))
    if filetype == MH_EXECUTE:
        struct.pack_into("<I", buf, 0x1000, 0xD65F03C0)   # ret
    buf[0x1100:0x1100 + len(METHNAME)] = METHNAME
    struct.pack_into("<QQ", buf, 0x2000, 0x1111, 0x2222)
    struct.pack_into("<QQQ", buf, 0x2010, 0x3333, 0x4444, 0x5555)
    struct.pack_into("<Q", buf, 0x2030, 0x6666)
    struct.pack_into("<QQ", buf, 0x2040, 0x7777, 0x8888)
    with open(path, "wb") as f:
        f.write(buf)
    return path


def main():
    outdir = sys.argv[1] if len(sys.argv) > 1 else "."
    os.makedirs(outdir, exist_ok=True)
    build(os.path.join(outdir, "stub-objc.dylib"), 0x300000000, MH_DYLIB)
    build(os.path.join(outdir, "stub-objc-main"), 0x320000000, MH_EXECUTE)
    print("generated stub-objc.dylib and stub-objc-main in", outdir)


if __name__ == "__main__":
    main()
