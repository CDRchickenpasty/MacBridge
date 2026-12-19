#!/usr/bin/env python3
"""macho_parse.py -- standalone Mach-O/universal parser for tests and the
compatibility database. Uses only Python stdlib; mirrors src/macho.h so tests
can run without compiling C.
"""
import struct
import sys

MH_MAGIC_64 = 0xfeedfacf
FAT_MAGIC = 0xcafebabe
FAT_MAGIC_64 = 0xcafebabf
CPU_TYPE_X86_64 = 0x01000007
CPU_TYPE_ARM64 = 0x0100000c
LC_NAMES = {
    0x19: "LC_SEGMENT_64", 0x02: "LC_SYMTAB", 0x05: "LC_UNIXTHREAD",
    0x0c: "LC_LOAD_DYLIB", 0x80000018: "LC_LOAD_WEAK_DYLIB",
    0x8000001f: "LC_REEXPORT_DYLIB", 0x22: "LC_DYLD_INFO",
    0x80000022: "LC_DYLD_INFO_ONLY", 0x80000028: "LC_MAIN",
    0x80000034: "LC_DYLD_CHAINED_FIXUPS", 0x80000033: "LC_DYLD_EXPORTS_TRIE",
    0x0d: "LC_ID_DYLIB", 0x24: "LC_VERSION_MIN_MACOSX", 0x32: "LC_BUILD_VERSION",
}


def parse(path):
    with open(path, "rb") as f:
        data = f.read()
    magic = struct.unpack("<I", data[:4])[0]
    slices = None
    if magic in (FAT_MAGIC, FAT_MAGIC_64):
        nfat = struct.unpack(">I", data[4:8])[0]
        ent = 20 if magic == FAT_MAGIC else 32
        off = 8
        slices = []
        for _ in range(nfat):
            if magic == FAT_MAGIC:
                cpu, sub, foff, size, align = struct.unpack(">IIIII", data[off:off + 20])
            else:
                cpu, sub, foff, size, align, _res = struct.unpack(">IIQQII", data[off:off + 32])
            slices.append({"cputype": cpu, "cpusubtype": sub, "offset": foff, "size": size})
            off += ent
        chosen = next((s for s in slices if s["cputype"] == CPU_TYPE_ARM64), None)
        if chosen is None:
            raise ValueError("no ARM64 slice in universal binary")
        base = chosen["offset"]
    else:
        base = 0
    hdr = data[base:base + 32]
    if len(hdr) < 32:
        raise ValueError("file too small")
    m, cpu, sub, ftype, ncmds, sizeofcmds, flags, _res = struct.unpack("<IIIIIIII", hdr)
    if m != MH_MAGIC_64:
        raise ValueError("not 64-bit Mach-O (magic %08x)" % m)
    cmds = []
    cur = base + 32
    for _ in range(ncmds):
        cmd, cmdsize = struct.unpack("<II", data[cur:cur + 8])
        cmds.append((cmd, cmdsize, cur))
        cur += cmdsize
    return {
        "path": path,
        "slices": slices,
        "cputype": cpu,
        "filetype": ftype,
        "ncmds": ncmds,
        "cmds": cmds,
        "data": data,
        "base": base,
    }


def summarize(path):
    r = parse(path)
    print("file:", path)
    if r["slices"]:
        print("universal slices:", ", ".join("%08x" % s["cputype"] for s in r["slices"]))
    print("cputype: 0x%08x filetype: %d ncmds: %d" % (r["cputype"], r["filetype"], r["ncmds"]))
    for cmd, cmdsize, off in r["cmds"]:
        print("  %-24s size=%d" % (LC_NAMES.get(cmd, hex(cmd)), cmdsize))
    return r


if __name__ == "__main__":
    if len(sys.argv) < 2:
        print("usage: macho_parse.py <macho> ...")
        sys.exit(2)
    for p in sys.argv[1:]:
        summarize(p)
