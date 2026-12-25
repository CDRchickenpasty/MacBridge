#!/usr/bin/env python3
"""gen-chained-fixtures.py — hand-crafted ARM64 Mach-O fixtures for agent B.

Generates fixtures for the DB-E2 chained-fixups gaps (PTR_64 format 2,
PTR_64_OFFSET format 6, multi-start page chains, zlib-compressed symbol
pools, and explicit malformed-format errors) and for DB-E1 ObjC image
registration ordering (dependency-first, main last, idempotent, failure
propagation). No ObjC or LLVM compiler is involved.

Usage: python3 gen-chained-fixtures.py <output-dir>
"""
import os
import struct
import sys
import zlib

PAGE = 0x1000
MH_MAGIC_64 = 0xfeedfacf
CPU_TYPE_ARM64 = 0x0100000c
MH_EXECUTE = 2
MH_DYLIB = 6
LC_SEGMENT_64 = 0x19
LC_LOAD_DYLIB = 0x0c
LC_ID_DYLIB = 0x0d
LC_MAIN = 0x80000028
LC_DYLD_CHAINED_FIXUPS = 0x80000034

TEXT_SIZE = 0x2000
DATA_SIZE = 0x1000
LINKEDIT_FILE = TEXT_SIZE + DATA_SIZE


def align(x, a):
    return (x + a - 1) & ~(a - 1)


def seg_cmd(name, vmaddr, vmsize, fileoff, filesize, initprot, sections=()):
    n = len(sections)
    cmdsize = 72 + n * 80
    out = bytearray(struct.pack("<II16sQQQQIIII", LC_SEGMENT_64, cmdsize,
                                name.encode().ljust(16, b"\0"), vmaddr,
                                vmsize, fileoff, filesize, 7, initprot, n,
                                0))
    for sectname, segname, addr, size, offset, flags in sections:
        out += struct.pack("<16s16sQQIIIIIIII",
                           sectname.encode().ljust(16, b"\0"),
                           segname.encode().ljust(16, b"\0"),
                           addr, size, offset, 0, 0, 0, flags, 0, 0, 0)
    assert len(out) == cmdsize, (len(out), cmdsize)
    return bytes(out)


def dylib_cmd(cmd, path):
    raw = path.encode() + b"\0"
    cmdsize = align(24 + len(raw), 8)
    return struct.pack("<IIIIII", cmd, cmdsize, 24, 0, 0, 0) + \
        raw.ljust(cmdsize - 24, b"\0")


def main_cmd(entryoff):
    return struct.pack("<IIQQ", LC_MAIN, 24, entryoff, 0)


def chained_cmd(off, size):
    return struct.pack("<IIII", LC_DYLD_CHAINED_FIXUPS, 16, off, size)


def emit(path, base, filetype, *, deps=(), id_name=None, main=False,
         chained_payload=None, objc_classlist=False, data_words=None,
         data_words32=None):
    text_vm = base
    data_vm = base + 0x2000
    text_sections = []
    data_sections = []
    if objc_classlist:
        data_sections.append(("__objc_classlist", "__DATA", data_vm, 8,
                              0x2000, 0))
    lcs = [seg_cmd("__TEXT", text_vm, TEXT_SIZE, 0, TEXT_SIZE, 5,
                   text_sections),
           seg_cmd("__DATA", data_vm, DATA_SIZE, 0x2000, DATA_SIZE, 3,
                   data_sections)]
    file_end = LINKEDIT_FILE
    if chained_payload is not None:
        lcs.append(seg_cmd("__LINKEDIT", base + LINKEDIT_FILE,
                           align(len(chained_payload), PAGE), LINKEDIT_FILE,
                           len(chained_payload), 1))
        file_end = LINKEDIT_FILE + len(chained_payload)
    for dep in deps:
        lcs.append(dylib_cmd(LC_LOAD_DYLIB, dep))
    if id_name:
        lcs.append(dylib_cmd(LC_ID_DYLIB, id_name))
    if main:
        lcs.append(main_cmd(0x1000))
    if chained_payload is not None:
        lcs.append(chained_cmd(LINKEDIT_FILE, len(chained_payload)))
    hdr = struct.pack("<IIIIIIII", MH_MAGIC_64, CPU_TYPE_ARM64, 0, filetype,
                      len(lcs), sum(len(x) for x in lcs), 0, 0)
    buf = bytearray(hdr + b"".join(lcs))
    assert len(buf) <= PAGE, len(buf)
    buf.extend(b"\0" * (TEXT_SIZE - len(buf)))
    # Entry instruction in __TEXT at file 0x1000: ret (LC_MAIN entryoff).
    struct.pack_into("<I", buf, 0x1000, 0xD65F03C0)
    assert len(buf) == TEXT_SIZE
    buf.extend(b"\0" * DATA_SIZE)
    if objc_classlist:
        struct.pack_into("<Q", buf, 0x2000, 0x1111)
    for off, word in (data_words or {}).items():
        assert 0 <= off <= DATA_SIZE - 8 and (off % 8) == 0, off
        struct.pack_into("<Q", buf, 0x2000 + off, word)
    for off, word in (data_words32 or {}).items():
        assert 0 <= off <= DATA_SIZE - 4 and (off % 4) == 0, off
        struct.pack_into("<I", buf, 0x2000 + off, word)
    if chained_payload is not None:
        buf.extend(chained_payload)
    assert len(buf) == file_end, (len(buf), file_end)
    with open(path, "wb") as f:
        f.write(buf)
    return path


def rebase_word(target, high8=0, next_off=0):
    """dyld_chained_ptr_64_rebase: target:36, high8:8, reserved:7, next:12."""
    assert 0 <= target < (1 << 36)
    assert 0 <= high8 < 256
    assert 0 <= next_off <= 0xFFF
    return target | (high8 << 36) | (next_off << 51)


def bind_word(ordinal, inline_addend=0, next_off=0):
    """dyld_chained_ptr_64_bind: ordinal:24, addend:8, reserved:19, next:12."""
    assert 0 <= ordinal < (1 << 24)
    assert 0 <= inline_addend < 256
    assert 0 <= next_off <= 0xFFF
    return ordinal | (inline_addend << 24) | (next_off << 51) | (1 << 63)


def rebase32_word(target, next_off=0):
    """dyld_chained_ptr_32_rebase: target:26 (vmaddr), next:5, bind:1 == 0."""
    assert 0 <= target < (1 << 26)
    assert 0 <= next_off <= 0x1F
    return target | (next_off << 26)


def bind32_word(ordinal, addend=0, next_off=0):
    """dyld_chained_ptr_32_bind: ordinal:20, addend:6, next:5, bind:1 == 1."""
    assert 0 <= ordinal < (1 << 20)
    assert 0 <= addend < 64
    assert 0 <= next_off <= 0x1F
    return ordinal | (addend << 20) | (next_off << 26) | (1 << 31)


def cache_rebase32_word(target, next_off=0):
    """dyld_chained_ptr_32_cache_rebase: target:30, next:2."""
    assert 0 <= target < (1 << 30)
    assert 0 <= next_off <= 0x3
    return target | (next_off << 30)


def firmware_rebase32_word(target, next_off=0):
    """dyld_chained_ptr_32_firmware_rebase: target:26, next:6."""
    assert 0 <= target < (1 << 26)
    assert 0 <= next_off <= 0x3F
    return target | (next_off << 26)


def build_imports(imports, imports_format, names):
    """Return (imports_table, name_offsets) for names/imports entries."""
    entries = bytearray()
    offsets = []
    for name, lib_ordinal, weak, addend in imports:
        off = len(names)
        names += name.encode() + b"\0"
        offsets.append((name, off))
        if imports_format == 1:
            entries += struct.pack("<I", (lib_ordinal & 0xFF) |
                                   ((weak & 1) << 8) | (off << 9))
        elif imports_format == 2:
            entries += struct.pack("<Ii", (lib_ordinal & 0xFF) |
                                   ((weak & 1) << 8) | (off << 9), addend)
        elif imports_format == 3:
            entries += struct.pack("<QQ", (lib_ordinal & 0xFFFF) |
                                   ((weak & 1) << 16) | (off << 32),
                                   addend & 0xFFFFFFFFFFFFFFFF)
        else:
            raise ValueError(imports_format)
    return bytes(entries), names, offsets


def chained_payload(ptr_format, page_start, extra_starts, segment_size,
                    imports=(), imports_format=1, symbols_format=0,
                    compress_level=6, compress_strategy=None, names_prefix=b"",
                    corrupt_symbols=None, expect_deflate_type=None,
                    max_valid_pointer=0):
    """Build an LC_DYLD_CHAINED_FIXUPS payload.

    page_start: list of uint16 entries for the page_start[] array.
    extra_starts: list of uint16 entries after page_start[] (chain_starts).
    imports: (name, lib_ordinal, weak, addend) tuples.
    """
    names = bytearray(names_prefix)
    imports_table, names, offsets = build_imports(imports, imports_format,
                                                   names)
    del offsets
    assert len(imports_table) == \
        (4 if imports_format == 1 else 8 if imports_format == 2 else 16) * \
        len(imports)
    if symbols_format == 0:
        symbols_blob = bytes(names)
    elif symbols_format == 1:
        kw = {"level": compress_level, "wbits": 15}
        if compress_strategy is not None:
            kw["strategy"] = compress_strategy
        co = zlib.compressobj(**kw)
        symbols_blob = co.compress(bytes(names)) + co.flush()
        if expect_deflate_type is not None:
            btype = (symbols_blob[2] >> 1) & 3
            assert btype == expect_deflate_type, \
                (btype, expect_deflate_type, len(symbols_blob))
    else:
        symbols_blob = bytes(names)
    if corrupt_symbols is not None:
        symbols_blob = corrupt_symbols
    if not symbols_blob:
        symbols_blob = b"\0"
    assert len(symbols_blob) > 0
    seg_count = 3  # __TEXT, __DATA, __LINKEDIT
    starts_in_image_len = 4 + seg_count * 4
    page_count = len(page_start)
    ss_size = 22 + 2 * (page_count + len(extra_starts))
    ss = struct.pack("<IHHQIH", ss_size, PAGE, ptr_format, 0x2000,
                     max_valid_pointer & 0xFFFFFFFF, page_count)
    ss += struct.pack("<%dH" % page_count, *page_start)
    ss += struct.pack("<%dH" % len(extra_starts), *extra_starts)
    assert len(ss) == ss_size, (len(ss), ss_size)
    starts_offset = 28
    imports_offset = starts_offset + starts_in_image_len + len(ss)
    symbols_offset = imports_offset + len(imports_table)
    starts_in_image = struct.pack("<I", seg_count) + \
        struct.pack("<III", 0, starts_in_image_len, 0)
    assert len(starts_in_image) == starts_in_image_len
    header = struct.pack("<IIIIIII", 0, starts_offset, imports_offset,
                         symbols_offset, len(imports), imports_format,
                         symbols_format)
    payload = header + starts_in_image + ss + imports_table + symbols_blob
    assert len(payload) == symbols_offset + len(symbols_blob)
    return payload


def make_chain_fixture(outdir, name, base, ptr_format, page_start,
                       extra_starts, words, imports=(), imports_format=1,
                       symbols_format=0, compress_level=6,
                       compress_strategy=None, names_prefix=b"",
                       corrupt_symbols=None, deps_extra=(),
                       expect_deflate_type=None, words32=None,
                       max_valid_pointer=0):
    """Create a chained-fixups MH_EXECUTE and return (path, slot_offsets)."""
    payload = chained_payload(ptr_format, page_start, extra_starts, DATA_SIZE,
                              imports, imports_format, symbols_format,
                              compress_level, compress_strategy, names_prefix,
                              corrupt_symbols, expect_deflate_type,
                              max_valid_pointer)
    deps = list(deps_extra)
    if imports:
        deps.insert(0, "/usr/lib/libSystem.B.dylib")
    path = os.path.join(outdir, name)
    emit(path, base, MH_EXECUTE, deps=deps, main=True,
         chained_payload=payload, data_words=words, data_words32=words32)
    return path


def main():
    outdir = sys.argv[1] if len(sys.argv) > 1 else "."
    os.makedirs(outdir, exist_ok=True)
    expected = []

    def expect(name, vmaddr, value, width=8):
        mask = (1 << (width * 8)) - 1
        expected.append((name, vmaddr, value & mask, width))

    # ---- pointers: format 2 (DYLD_CHAINED_PTR_64) + high8 + stride 4
    base = 0x400000000
    words = {0x10: rebase_word(base + 0x2000, 0, 4),
             0x20: rebase_word(base + 0x2010, 0x42, 0)}
    make_chain_fixture(outdir, "chain-ptr64", base, 2, [0x10], [], words)
    expect("chain-ptr64", base + 0x2010, base + 0x2000)
    expect("chain-ptr64", base + 0x2020,
           (0x42 << 56) | (base + 0x2010))

    # ---- pointers: format 6 (DYLD_CHAINED_PTR_64_OFFSET) uses image base
    base = 0x401000000
    words = {0x10: rebase_word(0x2000, 0, 4),
             0x20: rebase_word(0x2010, 0x5A, 0)}
    make_chain_fixture(outdir, "chain-ptr64-offset", base, 6, [0x10], [],
                       words)
    expect("chain-ptr64-offset", base + 0x2010, base + 0x2000)
    expect("chain-ptr64-offset", base + 0x2020,
           (0x5A << 56) | (base + 0x2010))

    # ---- multi-start page chains (format 2): page_start[0] MULTI -> index 1
    base = 0x402000000
    words = {0x10: rebase_word(base + 0x2000, 0, 4),
             0x20: rebase_word(base + 0x2100, 0, 0),
             0x40: rebase_word(base + 0x2080, 0, 0)}
    make_chain_fixture(outdir, "chain-multi", base, 2,
                       [0x8000 | 1], [0x0010, 0x8000 | 0x0040], words)
    expect("chain-multi", base + 0x2010, base + 0x2000)
    expect("chain-multi", base + 0x2020, base + 0x2100)
    expect("chain-multi", base + 0x2040, base + 0x2080)

    # ---- multi-start page chains (format 6) with vm offsets in the words
    base = 0x403000000
    words = {0x10: rebase_word(0x2000, 0, 4),
             0x20: rebase_word(0x2100, 0, 0),
             0x40: rebase_word(0x2080, 0, 0)}
    make_chain_fixture(outdir, "chain-multi-offset", base, 6,
                       [0x8000 | 1], [0x0010, 0x8000 | 0x0040], words)
    expect("chain-multi-offset", base + 0x2010, base + 0x2000)
    expect("chain-multi-offset", base + 0x2020, base + 0x2100)
    expect("chain-multi-offset", base + 0x2040, base + 0x2080)

    # ---- 32-bit formats (DB3.3 A): PTR_32 (3), PTR_32_CACHE (4),
    # PTR_32_FIRMWARE (5) and multi-start PTR_32 chains. Bases stay below
    # 64MB so the 26-bit targets and the 32-bit runtime pointers fit.
    base = 0x1000000
    words32 = {0x10: rebase32_word(base + 0x2000, 4),
               0x20: rebase32_word(base + 0x2010, 0)}
    make_chain_fixture(outdir, "chain-ptr32", base, 3, [0x10], [],
                       {}, words32=words32, max_valid_pointer=0x3FFFFFF)
    expect("chain-ptr32", base + 0x2010, base + 0x2000, 4)
    expect("chain-ptr32", base + 0x2020, base + 0x2010, 4)

    # PTR_32 bind: ordinal 0 (libSystem shim _write), imports format 1,
    # import addend 0x1000 and inline addend 0x20.
    base = 0x1010000
    words32 = {0x10: bind32_word(0, 0x20, 0)}
    make_chain_fixture(outdir, "chain-ptr32-bind", base, 3, [0x10], [],
                       {}, imports=[("_write", 1, 0, 0x1000)],
                       imports_format=2, words32=words32,
                       max_valid_pointer=0x3FFFFFF)
    expect("chain-ptr32-bind", base + 0x2010, 0x11110000 + 0x1000 + 0x20, 4)

    # PTR_32 out-of-range rebase: target 0x3001000 > max_valid_pointer
    # 0x2000000, bias (64MB + max_valid_pointer)/2 = 0x3000000, value 0x1000.
    base = 0x1020000
    words32 = {0x10: rebase32_word(0x3001000, 0)}
    make_chain_fixture(outdir, "chain-ptr32-nonptr", base, 3, [0x10], [],
                       {}, words32=words32, max_valid_pointer=0x2000000)
    expect("chain-ptr32-nonptr", base + 0x2010, 0x1000, 4)

    # PTR_32_CACHE (4): rebase-only, target is an offset from the image base
    # (the image acts as its own cache; no shared-cache parser this wave).
    # Its next field is only 2 bits, so the second slot is 8 bytes later
    # (next=2, 4-byte stride) rather than 16.
    base = 0x1030000
    words32 = {0x10: cache_rebase32_word(0x2000, 2),
               0x18: cache_rebase32_word(0x2010, 0)}
    make_chain_fixture(outdir, "chain-ptr32-cache", base, 4, [0x10], [],
                       {}, words32=words32)
    expect("chain-ptr32-cache", base + 0x2010, base + 0x2000, 4)
    expect("chain-ptr32-cache", base + 0x2018, base + 0x2010, 4)

    # PTR_32_FIRMWARE (5): rebase-only, 26-bit absolute vmaddr target.
    base = 0x1040000
    words32 = {0x10: firmware_rebase32_word(base + 0x2000, 4),
               0x20: firmware_rebase32_word(base + 0x2010, 0)}
    make_chain_fixture(outdir, "chain-ptr32-firmware", base, 5, [0x10], [],
                       {}, words32=words32)
    expect("chain-ptr32-firmware", base + 0x2010, base + 0x2000, 4)
    expect("chain-ptr32-firmware", base + 0x2020, base + 0x2010, 4)

    # PTR_32 multi-start page chain: same overflow-index mechanism.
    base = 0x1050000
    words32 = {0x10: rebase32_word(base + 0x2000, 4),
               0x20: rebase32_word(base + 0x2100, 0),
               0x40: rebase32_word(base + 0x2080, 0)}
    make_chain_fixture(outdir, "chain-multi32", base, 3,
                       [0x8000 | 1], [0x0010, 0x8000 | 0x0040], {},
                       words32=words32, max_valid_pointer=0x3FFFFFF)
    expect("chain-multi32", base + 0x2010, base + 0x2000, 4)
    expect("chain-multi32", base + 0x2020, base + 0x2100, 4)
    expect("chain-multi32", base + 0x2040, base + 0x2080, 4)

    # ---- zlib symbol pools: stored, fixed-Huffman, dynamic-Huffman blocks
    # Each bind has imports-format-2 addend 0x1000 and inline addend 0x20;
    # host-test's shim resolver returns 0x11110000 for _write.
    zlib_cases = [
        ("chain-zlib-stored", 0x404000000, 0, zlib.Z_DEFAULT_STRATEGY, b"", 0),
        ("chain-zlib-fixed", 0x404100000, 6, zlib.Z_FIXED, b"", 1),
        ("chain-zlib-dynamic", 0x404200000, 9, zlib.Z_DEFAULT_STRATEGY,
         b"".join(("_agent_b_symbol_%03d\0" % i).encode()
                  for i in range(64)), 2),
    ]
    for name, base, level, strategy, prefix, btype in zlib_cases:
        words = {0x10: bind_word(0, 0x20, 0)}
        make_chain_fixture(outdir, name, base, 2, [0x10], [], words,
                           imports=[("_write", 1, 0, 0x1000)],
                           imports_format=2, symbols_format=1,
                           compress_level=level, compress_strategy=strategy,
                           names_prefix=prefix, expect_deflate_type=btype)
        expect(name, base + 0x2010, 0x11110000 + 0x1000 + 0x20)

    # ---- corrupt zlib stream -> explicit quoted error
    base = 0x404300000
    words = {0x10: bind_word(0, 0, 0)}
    bad_zlib = bytes([0x78, 0x9c, 0xff, 0xff, 0xff, 0xff])
    make_chain_fixture(outdir, "chain-zlib-bad", base, 2, [0x10], [], words,
                       imports=[("_write", 1, 0, 0)], imports_format=2,
                       symbols_format=1, corrupt_symbols=bad_zlib)

    # ---- unsupported non-arm64e pointer format (8) -> explicit structured error
    base = 0x405000000
    words = {0x10: rebase_word(base + 0x2000, 0, 0)}
    make_chain_fixture(outdir, "chain-bad-format", base, 8, [0x10], [], words)

    # ---- Wave 4 DB4.3 A: arm64e formats 7/9/12 -> structured quoted error
    for fmt, name in ((7, "chain-arm64e-7"),
                      (9, "chain-arm64e-9"),
                      (12, "chain-arm64e-12")):
        base = 0x405000000 + fmt * 0x100000
        words = {0x10: rebase_word(base + 0x2000, 0, 0)}
        make_chain_fixture(outdir, name, base, fmt, [0x10], [], words)

    # ---- truncated / malformed chained-fixups payloads (no crash)
    emit(os.path.join(outdir, "chain-truncated-head"), 0x405300000, MH_EXECUTE,
         deps=("/usr/lib/libSystem.B.dylib",), main=True,
         chained_payload=b"\0" * 10)
    trunc_starts = chained_payload(
        2, [0x10], [], DATA_SIZE, imports=[("_write", 1, 0, 0)],
        imports_format=1)[:30]
    emit(os.path.join(outdir, "chain-truncated-starts"), 0x405400000,
         MH_EXECUTE, deps=("/usr/lib/libSystem.B.dylib",), main=True,
         chained_payload=trunc_starts)

    # ---- malformed multi-start overflow index -> explicit quoted error
    base = 0x405100000
    words = {0x10: rebase_word(base + 0x2000, 0, 0)}
    make_chain_fixture(outdir, "chain-multi-bad", base, 2,
                       [0x8000 | 1], [], words)

    # ---- ObjC registration order: main -> A -> B (registered B, A, main)
    b_path = os.path.join(outdir, "agent-b-objc-order-b.dylib")
    a_path = os.path.join(outdir, "agent-b-objc-order-a.dylib")
    main_path = os.path.join(outdir, "agent-b-objc-order-main")
    emit(b_path, 0x406000000, MH_DYLIB, id_name=b_path,
         objc_classlist=True)
    emit(a_path, 0x407000000, MH_DYLIB, id_name=a_path, deps=(b_path,),
         objc_classlist=True)
    emit(main_path, 0x408000000, MH_EXECUTE, deps=(a_path,), main=True,
         objc_classlist=True)

    # ---- ObjC registration failure propagation
    fail_path = os.path.join(outdir, "agent-b-objc-fail.dylib")
    fail_main = os.path.join(outdir, "agent-b-objc-fail-main")
    emit(fail_path, 0x409000000, MH_DYLIB, id_name=fail_path,
         objc_classlist=True)
    emit(fail_main, 0x40A000000, MH_EXECUTE, deps=(fail_path,), main=True,
         objc_classlist=True)

    manifest = os.path.join(outdir, "chained-expected.txt")
    with open(manifest, "w", encoding="utf-8") as f:
        for name, vmaddr, value, width in expected:
            f.write("%s 0x%x 0x%x %d\n" % (name, vmaddr, value, width))
    print("generated chained/ObjC-loader fixtures in", outdir)


if __name__ == "__main__":
    main()
