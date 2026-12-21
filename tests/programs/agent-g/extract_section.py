#!/usr/bin/env python3
"""List or hex-dump a section of a 64-bit Mach-O file (thin).

Usage:
  python3 extract_section.py FILE [SEG SECT]
With no section arguments it lists every section with its file offset, size and
address. With SEG SECT it prints the section bytes as hex (16 bytes per line).
"""
import struct
import sys


def read_sections(data):
    magic = struct.unpack_from("<I", data, 0)[0]
    if magic != 0xFEEDFACF:
        raise SystemExit(f"not a thin 64-bit Mach-O file (magic 0x{magic:08x})")
    ncmds = struct.unpack_from("<I", data, 16)[0]
    off = 32
    sections = []
    for _ in range(ncmds):
        cmd, cmdsize = struct.unpack_from("<II", data, off)
        if cmd == 0x19:  # LC_SEGMENT_64
            nsects = struct.unpack_from("<I", data, off + 64)[0]
            soff = off + 72
            for _ in range(nsects):
                sectname, segname = struct.unpack_from("<16s16s", data, soff)
                addr, size, foff = struct.unpack_from("<QQI", data, soff + 32)
                sections.append(
                    (
                        segname.rstrip(b"\0").decode(),
                        sectname.rstrip(b"\0").decode(),
                        addr,
                        size,
                        foff,
                    )
                )
                soff += 80
        off += cmdsize
    return sections


def main():
    if len(sys.argv) not in (2, 4):
        raise SystemExit(__doc__)
    with open(sys.argv[1], "rb") as f:
        data = f.read()
    sections = read_sections(data)
    if len(sys.argv) == 2:
        for seg, sect, addr, size, foff in sections:
            print(f"{seg},{sect} addr=0x{addr:x} size=0x{size:x} fileoff=0x{foff:x}")
        return
    want_seg, want_sect = sys.argv[2], sys.argv[3]
    for seg, sect, addr, size, foff in sections:
        if seg == want_seg and sect == want_sect:
            blob = data[foff : foff + size]
            for i in range(0, len(blob), 16):
                chunk = blob[i : i + 16]
                hexs = " ".join(f"{b:02x}" for b in chunk)
                print(f"{i:04x}: {hexs}")
            return
    raise SystemExit(f"section {want_seg},{want_sect} not found")


if __name__ == "__main__":
    main()
