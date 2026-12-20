#!/usr/bin/env python3
"""gen-fixtures.py — generate minimal, dependency-free ARM64 (Apple Silicon)
Mach-O test executables.

Each fixture is a real 64-bit Mach-O executable (MH_EXECUTE, CPU_TYPE_ARM64,
CPU_SUBTYPE_ARM64_ALL) built entirely by this script (no Apple tools, no macOS
SDK). They are the positive and negative tests for MacBridge's ARM64 Mach-O
loader, AArch64 instruction engine and Darwin/libSystem compatibility layer.

Run: python3 scripts/gen-fixtures.py [output-dir]   (default tests/fixtures)
"""
import os
import struct
import sys

MH_MAGIC_64 = 0xfeedfacf
CPU_TYPE_X86_64 = 0x01000007
CPU_TYPE_ARM64 = 0x0100000c
CPU_SUBTYPE_ARM64_ALL = 0
MH_EXECUTE = 2

LC_SEGMENT_64 = 0x19
LC_SYMTAB = 0x02
LC_UNIXTHREAD = 0x05
LC_LOAD_DYLIB = 0x0c
LC_DYLD_INFO_ONLY = 0x80000022
LC_MAIN = 0x80000028
LC_DYLD_CHAINED_FIXUPS = 0x80000034

ARM_THREAD_STATE64 = 6
ARM_THREAD_STATE64_COUNT = 68

VM_TEXT = 0x100000000
PAGE = 0x1000
DATA_VM = 0x100004000
LINKEDIT_VM = 0x100005000
LINKEDIT_FILE = 0x3000


def align(v, a=0x1000):
    return (v + a - 1) & ~(a - 1)


def lebs(v):
    out = bytearray()
    while True:
        b = v & 0x7f
        v >>= 7
        if v:
            out.append(b | 0x80)
        else:
            out.append(b)
            break
    return bytes(out)


def mach_header(cputype, ncmds, sizeofcmds, filetype=MH_EXECUTE, sub=CPU_SUBTYPE_ARM64_ALL):
    return struct.pack("<IIIIIIII", MH_MAGIC_64, cputype, sub, filetype,
                       ncmds, sizeofcmds, 0, 0)


def lc_segment(name, vmaddr, vmsize, fileoff, filesize, maxprot, initprot, nsects=0):
    nm = name.encode().ljust(16, b"\0")[:16]
    return struct.pack("<II16sQQQQIIII", LC_SEGMENT_64, 72, nm, vmaddr, vmsize,
                       fileoff, filesize, maxprot, initprot, nsects, 0)


def lc_main(entryoff):
    return struct.pack("<IIQQ", LC_MAIN, 24, entryoff, 0)


def lc_unixthread_arm64(pc, sp=0, x=()):
    regs = [0] * 34
    for i, v in enumerate(x):
        regs[i] = v
    regs[29], regs[30], regs[31], regs[32], regs[33] = 0, 0, sp, pc, 0x4
    state = struct.pack("<34Q", *regs)  # 272 bytes = 68 uint32
    cmdsize = 16 + len(state)
    return struct.pack("<IIII", LC_UNIXTHREAD, cmdsize, ARM_THREAD_STATE64,
                       ARM_THREAD_STATE64_COUNT) + state


def lc_symtab(symoff, nsyms, stroff, strsize):
    return struct.pack("<IIIIII", LC_SYMTAB, 24, symoff, nsyms, stroff, strsize)


def lc_dyld_info(bind_off, bind_size, rebase_off=0, rebase_size=0):
    return struct.pack("<IIIIIIIIIIII", LC_DYLD_INFO_ONLY, 48,
                       rebase_off, rebase_size, bind_off, bind_size,
                       0, 0, 0, 0, 0, 0)


def lc_dylib(name):
    raw = name.encode() + b"\0"
    cmdsize = (24 + len(raw) + 7) & ~7
    padded = raw.ljust(cmdsize - 24, b"\0")
    return struct.pack("<IIIIII", LC_LOAD_DYLIB, cmdsize, 24, 0, 0, 0) + padded


def lc_chained_fixups(off, size):
    return struct.pack("<IIII", LC_DYLD_CHAINED_FIXUPS, 16, off, size)


def nlist(strx, ntype, nsect, value=0):
    return struct.pack("<IBBHQ", strx, ntype, nsect, 0, value)


def write(path, data):
    with open(path, "wb") as f:
        f.write(data)
    return len(data)


def body_for_simple(lcs, code, filesize=PAGE * 2):
    hdr = mach_header(CPU_TYPE_ARM64, len(lcs), sum(len(x) for x in lcs))
    buf = bytearray(hdr + b"".join(lcs))
    assert len(buf) <= PAGE, len(buf)
    buf.extend(b"\0" * (PAGE - len(buf)))
    buf.extend(code)
    if len(buf) < filesize:
        buf.extend(b"\0" * (filesize - len(buf)))
    return bytes(buf)


def gen_exit_main(outdir, name, ret):
    """LC_MAIN ARM64 executable: entry is called as a C function returning `ret`."""
    code = struct.pack("<II", 0x52800000 | (ret << 5), 0xD65F03C0)  # mov w0, ret; ret
    lcs = [
        lc_segment("__TEXT", VM_TEXT, PAGE * 2, 0, PAGE * 2, 7, 5),
        lc_main(PAGE),
    ]
    return write(os.path.join(outdir, name), body_for_simple(lcs, code))


def gen_engine_regressions(outdir):
    """Force specific ARM64 encodings independently of Clang's optimiser."""
    lcs = [lc_segment("__TEXT", VM_TEXT, PAGE * 2, 0, PAGE * 2, 7, 5),
           lc_main(PAGE)]

    def emit(name, words):
        code = struct.pack(f"<{len(words)}I", *words)
        write(os.path.join(outdir, name), body_for_simple(lcs, code))

    emit("word_roundtrip", [
        0xD10043FF, 0x5297DDE0, 0x72BBD5A0,  # sub sp, sp, #16; w0 = 0xdeadbeef
        0xB90003E0, 0xB94003E0,              # str w0, [sp]; ldr w0, [sp]
        0x910043FF, 0x53187C00, 0xD65F03C0,  # restore sp; lsr w0, w0, #24; ret
    ])
    for name, insn in (("add", 0x4EA18400), ("sub", 0x6EA18400),
                       ("cmtst", 0x4EA18C00), ("cmeq", 0x6EA18C00)):
        emit("vec_" + name, [
            0x528000E0, 0x52800061,  # mov w0, #7; mov w1, #3
            0x4E040C00, 0x4E040C21,  # dup v0.4s, w0; dup v1.4s, w1
            insn,                    # op v0.4s, v0.4s, v1.4s
            0x0E043C00, 0xD65F03C0,  # umov w0, v0.s[0]; ret
        ])
    # Poison the upper half, then compute (1.5 * 2 + 2) * 3 with D31
    # aliasing each source in turn. A stale upper lane adds 7 to the result.
    emit("jit_scalar_fp", [
        0x528000E0, 0x4E040C1F,  # mov w0, #7; dup v31.4s, w0
        0x1E6F1001, 0x1E601002,  # fmov d1, #1.5; fmov d2, #2
        0x1E62083F, 0x0E143FE0,  # fmul d31, d1, d2; umov w0, v31.s[2]
        0x1E7F285F, 0x1E611001,  # fadd d31, d2, d31; fmov d1, #3
        0x1E610BFF, 0x1E7803E1,  # fmul d31, d31, d1; fcvtzs w1, d31
        0x0B010000, 0xD65F03C0,  # add w0, w0, w1; ret
    ])
    emit("jit_sshll", [
        0x12800040, 0x4E040C1F,  # mov w0, #-3; dup v31.4s, w0
        0x4F21A7FF, 0x0E143FE0,  # sshll2 v31.2d, v31.4s, #1; umov w0, v31.s[2]
        0xD65F03C0,
    ])
    emit("jit_scvtf", [
        0x92800040, 0x4E080C1F,  # mov x0, #-3; dup v31.2d, x0
        0x4E61DBFF, 0x4E183FE0,  # scvtf v31.2d, v31.2d; umov x0, v31.d[1]
        0xD378FC00, 0xD65F03C0,  # lsr x0, x0, #56; ret
    ])
    emit("jit_fmul_element", [
        0xD2E80000, 0x4E080C1F,  # mov x0, double bits of 2; dup v31.2d, x0
        0xD2E80100, 0x4E181C1F,  # mov x0, double bits of 3; ins v31.d[1], x0
        0x4FDF9BFF, 0x4E183FE0,  # fmul v31.2d, v31.2d, v31.d[1]; umov x0, v31.d[1]
        0xD370FC00, 0x1E7803E1,  # lsr x0, x0, #48 (high lane is 9); fcvtzs w1, d31
        0x0B010000, 0xD65F03C0,
    ])
    emit("jit_stp", [
        0xD10083FF, 0x910003E9,  # sub sp, sp, #32; mov x9, sp
        0x528000E0, 0x52800061, 0x4E040C00, 0x4E040C21,
        0xAC810520, 0xD1008129,  # stp q0, q1, [x9], #32; sub x9, x9, #32
        0x3DC00522, 0x0E143C40,  # ldr q2, [x9, #16]; umov w0, v2.s[2]
        0x910083FF, 0xD65F03C0,
    ])
    emit("jit_ldp", [
        0xD10043FF, 0x1E601000, 0x1E611001,  # sub sp, sp, #16; fmov d0, #2; fmov d1, #3
        0xFD0003E0, 0xFD0007E1,  # str d0, [sp]; str d1, [sp, #8]
        0x6CC10FE2,              # ldp d2, d3, [sp], #16
        0x1E780040, 0x1E780061,  # fcvtzs w0, d2; fcvtzs w1, d3
        0x0B010000, 0xD65F03C0,
    ])
    emit("jit_fallback_loop", [
        0x52800000, 0x52800141,  # mov w0, #0; mov w1, #10
        0x11000400, 0x51000421,  # loop: add w0, w0, #1; sub w1, w1, #1
        0x4A020042,              # eor w2, w2, w2 (interpreter fallback)
        0x35FFFFA1, 0xD65F03C0,  # cbnz w1, loop; ret
    ])
    # Cross page boundaries and exhaust the 1 MiB arena on 4 KiB-page hosts.
    emit("jit_pages", [0x14000001] * 301 + [0x52800540, 0xD65F03C0])

    # The EOR and the distant ADD start 16 KiB apart and share an index.
    code = bytearray(5 * PAGE)
    struct.pack_into("<8I", code, 0,
                     0x52800000, 0x52800141, 0x14001002, 0xD4200000,
                     0x4A020042, 0x51000421, 0x35FFFF81, 0xD65F03C0)
    struct.pack_into("<2I", code, 4 * PAGE + 16, 0x11000400, 0x17FFEFFF)
    filesize = PAGE + len(code)
    collision_lcs = [lc_segment("__TEXT", VM_TEXT, filesize, 0, filesize, 7, 5),
                     lc_main(PAGE)]
    write(os.path.join(outdir, "jit_collision"), body_for_simple(collision_lcs, code, filesize))


def gen_syscall_unixthread(outdir, name, code_num):
    """LC_UNIXTHREAD ARM64 executable: mov x0, code; mov x16, 0x2000001; svc #0."""
    code = struct.pack("<IIIIII",
                       0xD2800000 | (code_num << 5),   # mov x0, #code_num
                       0xD2A00000 | (0x200 << 5) | 16, # movz x16, #0x200, lsl #16
                       0xF2800000 | (1 << 5) | 16,     # movk x16, #1
                       0xD4000001,                     # svc #0 (Darwin exit 0x2000001)
                       0xD4200000,                     # brk #0
                       0xD65F03C0)                     # ret
    lcs = [
        lc_segment("__TEXT", VM_TEXT, PAGE * 2, 0, PAGE * 2, 7, 5),
        lc_unixthread_arm64(VM_TEXT + PAGE),
    ]
    return write(os.path.join(outdir, name), body_for_simple(lcs, code))


def gen_hello(outdir, name, chained=False, symbols=("_write", "_exit")):
    """ARM64 executable printing "Hello, world!\n" via imported _write/_exit.

    AArch64 code (LC_MAIN):
        mov  x0, #1
        adrp x1, msg_page      ; msg at vmaddr = VM_TEXT + 0x1080
        add  x1, x1, #0x80
        mov  x2, #14
        ldr  x16, [pc, #got_write]   ; ldr literal from GOT slot
        blr  x16
        mov  x0, #0
        ldr  x16, [pc, #got_exit]
        blr  x16
        ret
    The GOT slots live in __DATA (vmaddr DATA_VM) and get bound by dyld.c to
    the host _write/_exit shims.
    """
    entry = VM_TEXT + PAGE
    code = bytearray()
    # 0: mov x0, #1
    code += struct.pack("<I", 0xD2800020)
    # 4: adrp x1, msg_page (VM_TEXT + 0x1000 page, msg at +0x80)
    # adrp encoding: immlo[30:29], immhi[23:5], rd[4:0]
    pc_page = (entry + 4) & ~0xFFF
    target_page = (VM_TEXT + 0x1000) & ~0xFFF
    page_delta = (target_page - pc_page) >> 12
    adrp = 0x90000000 | ((page_delta & 3) << 29) | (((page_delta >> 2) & 0x7FFFF) << 5) | 1
    code += struct.pack("<I", adrp)
    # 8: add x1, x1, #0x80
    code += struct.pack("<I", 0x91020021)
    # 12: mov x2, #14
    code += struct.pack("<I", 0xD28001C2)
    # 16: ldr x16, [pc, #(got_write - (entry+16))]  (literal load)
    got_write_vm = DATA_VM + 0
    ldr_off = (got_write_vm - (entry + 16)) >> 2
    code += struct.pack("<I", 0x58000000 | ((ldr_off & 0x7FFFF) << 5) | 16)
    # 20: blr x16
    code += struct.pack("<I", 0xD63F0200)
    # 24: mov x0, #0
    code += struct.pack("<I", 0xD2800000)
    # 28: ldr x16, [pc, #(got_exit - (entry+28))]
    ldr_off2 = (DATA_VM + 8 - (entry + 28)) >> 2
    code += struct.pack("<I", 0x58000000 | ((ldr_off2 & 0x7FFFF) << 5) | 16)
    # 32: blr x16
    code += struct.pack("<I", 0xD63F0200)
    # 36: ret (x30)
    code += struct.pack("<I", 0xD65F03C0)

    msg = b"Hello, world!\n"
    code += b"\0" * (0x80 - len(code)) + msg

    symnames = list(symbols) + ["_main"]
    strtab = bytearray(b"\0")
    strxs = {}
    for s in symnames:
        strxs[s] = len(strtab)
        strtab += s.encode() + b"\0"

    # __DATA holds the GOT slots (bound by dyld): 8-byte pointer for _write at 0,
    # _exit at 8. The generated code always reads offsets 0 and 8; the fixture
    # with a missing symbol binds its second slot to "_not_a_real_symbol".
    got_calls = ["_write", symbols[1] if len(symbols) > 1 else "_exit"]

    if chained:
        names_blob = b"".join(s.encode() + b"\0" for s in got_calls)
        cf = bytearray()
        cf += struct.pack("<IIIIIII", 0, 28, 68, 76, 2, 1, 0)
        cf += struct.pack("<IIII", 3, 0, 16, 0)
        cf += struct.pack("<IHHQIHH", 24, 4096, 1, 0x4000, 0, 1, 0)
        assert len(cf) == 68, len(cf)
        nameoff = 0
        for s in got_calls:
            cf += struct.pack("<I", 1 | (0 << 8) | (nameoff << 9))
            nameoff += len(s) + 1
        assert len(cf) == 76
        cf += names_blob
        expected = 76 + len(names_blob)
        chain = struct.pack("<Q", (1 << 63) | (2 << 51) | 0) + \
                struct.pack("<Q", (1 << 63) | (0 << 51) | 1)
        n = len(got_calls) + 1
        bind_off = LINKEDIT_FILE
        bind_size = len(cf)
        symoff = bind_off + bind_size
        stroff = symoff + n * 16
        strsize = len(strtab)
        linkedit = bytes(cf) + b"".join(nlist(strxs[s], 0x01, 0, 0) for s in got_calls) + \
            nlist(strxs["_main"], 0x0F, 1, entry) + bytes(strtab)
        assert len(cf) == expected, (len(cf), expected)
        lcs = [
            lc_segment("__TEXT", VM_TEXT, 0x2000, 0, 0x2000, 7, 5),
            lc_segment("__DATA", DATA_VM, 0x1000, 0x2000, 0x1000, 3, 3),
            lc_segment("__LINKEDIT", LINKEDIT_VM, align(len(linkedit)), LINKEDIT_FILE, len(linkedit), 1, 1),
            lc_dylib("/usr/lib/libSystem.B.dylib"),
            lc_symtab(symoff, n, stroff, strsize),
            lc_chained_fixups(bind_off, bind_size),
            lc_main(PAGE),
        ]
        hdr = mach_header(CPU_TYPE_ARM64, len(lcs), sum(len(x) for x in lcs))
        buf = bytearray(hdr + b"".join(lcs))
        assert len(buf) <= PAGE, len(buf)
        buf.extend(b"\0" * (PAGE - len(buf)))
        buf.extend(code)
        assert len(buf) <= 0x2000
        buf.extend(b"\0" * (0x2000 - len(buf)))
        buf.extend(chain)
        buf.extend(b"\0" * (LINKEDIT_FILE - len(buf)))
        assert len(buf) == LINKEDIT_FILE, hex(len(buf))
        buf.extend(linkedit)
        return bytes(buf)

    bind = bytearray()
    bind += bytes([0x11])                  # SET_DYLIB_ORDINAL_IMM 1
    bind += bytes([0x51])                  # SET_TYPE_IMM 1 (pointer)
    for i, nm in enumerate(got_calls):
        bind += bytes([0x40]) + nm.encode() + b"\0"
        bind += bytes([0x70 | 1]) + lebs(i * 8)
        bind += bytes([0x90])              # DO_BIND
    bind += bytes([0x00])                  # DONE
    bind_off = LINKEDIT_FILE
    bind_size = len(bind)
    n = len(got_calls) + 1
    symoff = bind_off + bind_size
    stroff = symoff + n * 16
    strsize = len(strtab)
    linkedit = bytes(bind) + b"".join(nlist(strxs[s], 0x01, 0, 0) for s in got_calls) + \
        nlist(strxs["_main"], 0x0F, 1, entry) + bytes(strtab)
    lcs = [
        lc_segment("__TEXT", VM_TEXT, 0x2000, 0, 0x2000, 7, 5),
        lc_segment("__DATA", DATA_VM, 0x1000, 0x2000, 0x1000, 3, 3),
        lc_segment("__LINKEDIT", LINKEDIT_VM, align(len(linkedit)), LINKEDIT_FILE, len(linkedit), 1, 1),
        lc_dylib("/usr/lib/libSystem.B.dylib"),
        lc_symtab(symoff, n, stroff, strsize),
        lc_dyld_info(bind_off, bind_size),
        lc_main(PAGE),
    ]
    hdr = mach_header(CPU_TYPE_ARM64, len(lcs), sum(len(x) for x in lcs))
    buf = bytearray(hdr + b"".join(lcs))
    assert len(buf) <= PAGE, len(buf)
    buf.extend(b"\0" * (PAGE - len(buf)))
    buf.extend(code)
    assert len(buf) <= 0x2000
    buf.extend(b"\0" * (0x2000 - len(buf)))
    buf.extend(b"\0" * 0x1000)
    assert len(buf) == LINKEDIT_FILE, hex(len(buf))
    buf.extend(linkedit)
    return bytes(buf)


def gen_malformed(outdir):
    write(os.path.join(outdir, "bad_magic"), b"NOTAMACHO!" + b"\0" * 64)
    write(os.path.join(outdir, "truncated_header"), b"\xcf\xfa\xed\xfe\x07\x00\x00\x01")
    hdr = mach_header(CPU_TYPE_ARM64, 1, 8)
    write(os.path.join(outdir, "bad_lc_size"), hdr + struct.pack("<II", LC_SEGMENT_64, 0) + b"\0" * 64)
    # x86-64-only thin executable must be REJECTED (target is Apple Silicon)
    lcs = [lc_segment("__TEXT", VM_TEXT, PAGE * 2, 0, PAGE * 2, 7, 5), lc_main(PAGE)]
    hdr = mach_header(CPU_TYPE_X86_64, len(lcs), sum(len(x) for x in lcs))
    buf = bytearray(hdr + b"".join(lcs))
    buf.extend(b"\0" * (PAGE - len(buf)))
    buf.extend(b"\xb8\x2a\x00\x00\x00\xc3")
    buf.extend(b"\0" * (PAGE * 2 - len(buf)))
    write(os.path.join(outdir, "x86_only"), bytes(buf))
    # entry out of range (arm64)
    lcs = [lc_segment("__TEXT", VM_TEXT, PAGE * 2, 0, PAGE * 2, 7, 5), lc_main(0x900000)]
    write(os.path.join(outdir, "entry_outside"), body_for_simple(lcs, b"\x1f\x20\x03\xd5" * 2))
    # no entry command at all
    lcs = [lc_segment("__TEXT", VM_TEXT, PAGE * 2, 0, PAGE * 2, 7, 5)]
    write(os.path.join(outdir, "no_entry"), body_for_simple(lcs, b"\x1f\x20\x03\xd5" * 2))


def gen_fat(outdir, arm_body):
    """Universal binary with x86-64 slice first and arm64 slice second.
    MacBridge targets Apple Silicon: it must select the ARM64 slice."""
    x86_hdr = mach_header(CPU_TYPE_X86_64, 1, 72)
    x86_body = bytearray(x86_hdr + lc_segment("__TEXT", VM_TEXT, PAGE * 2, 0, PAGE * 2, 7, 5))
    x86_body.extend(b"\0" * (PAGE * 2 - len(x86_body)))
    x86 = bytes(x86_body)
    arm = bytes(arm_body)
    fat_off = 0x1000
    x86_off = fat_off
    arm_off = align(x86_off + len(x86), 0x1000)
    header = struct.pack(">II", 0xcafebabe, 2)
    arch1 = struct.pack(">IIIII", CPU_TYPE_X86_64, 3, x86_off, len(x86), 12)
    arch2 = struct.pack(">IIIII", CPU_TYPE_ARM64, CPU_SUBTYPE_ARM64_ALL, arm_off, len(arm), 12)
    out = bytearray(header + arch1 + arch2)
    out.extend(b"\0" * (fat_off - len(out)))
    out.extend(x86)
    out.extend(b"\0" * (arm_off - len(out)))
    out.extend(arm)
    write(os.path.join(outdir, "fat_x86_and_arm"), bytes(out))


def main():
    outdir = sys.argv[1] if len(sys.argv) > 1 else os.path.join(
        os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "tests", "fixtures")
    os.makedirs(outdir, exist_ok=True)
    gen_engine_regressions(outdir)
    gen_exit_main(outdir, "exit0_main", 0)
    gen_exit_main(outdir, "exit42_main", 42)
    gen_exit_main(outdir, "exit123_main", 123)
    gen_syscall_unixthread(outdir, "exit7_unixthread", 7)
    gen_syscall_unixthread(outdir, "exit99_unixthread", 99)
    write(os.path.join(outdir, "hello_bind"), gen_hello(outdir, "hello_bind"))
    write(os.path.join(outdir, "hello_chain"), gen_hello(outdir, "hello_chain", chained=True))
    write(os.path.join(outdir, "missing_symbol"),
          gen_hello(outdir, "missing_symbol", symbols=("_write", "_not_a_real_symbol")))
    gen_malformed(outdir)
    gen_fat(outdir, gen_hello(outdir, "hello_bind"))
    names = sorted(n for n in os.listdir(outdir) if os.path.isfile(os.path.join(outdir, n)))
    print("generated %d fixtures in %s: %s" % (len(names), outdir, ", ".join(names)))


if __name__ == "__main__":
    main()
