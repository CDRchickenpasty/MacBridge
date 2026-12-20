#!/usr/bin/env bash
# Disassemble raw AArch64 instruction words with an authoritative LLVM decoder.
# Usage: scripts/disasm-words.sh [0xWORD ...]
# Falls back to llvm-mc, then aarch64-linux-gnu-objdump. Prints the word and
# the mnemonic + operands so CI logs evidence for unsupported encodings.
set -uo pipefail

words=("$@")
if [[ ${#words[@]} -eq 0 ]]; then
  words=(0x6eb01021 0x7a41a968 0x4fc09231 0x6e004001 0x4eb1b800 0x6ea18ca1 0x5e61d800)
fi

decoder=""
if command -v llvm-mc >/dev/null 2>&1; then
  decoder=llvm-mc
elif command -v llvm-mc-18 >/dev/null 2>&1; then
  decoder=llvm-mc-18
elif command -v llvm-mc-17 >/dev/null 2>&1; then
  decoder=llvm-mc-17
fi

if [[ -n $decoder ]]; then
  for w in "${words[@]}"; do
    hex=${w#0x}
    # AArch64 words are little-endian in memory: emit bytes low to high.
    b0=$((16#${hex:6:2})); b1=$((16#${hex:4:2})); b2=$((16#${hex:2:2})); b3=$((16#${hex:0:2}))
    printf '%-12s ' "$w"
    printf '0x%02x 0x%02x 0x%02x 0x%02x\n' "$b0" "$b1" "$b2" "$b3" |
      "$decoder" --disassemble -triple=aarch64 -mattr=+neon 2>/dev/null |
      sed -n 's/^[[:space:]]*//p' | grep -v '^\.text' | tr '\n' ' '
    echo
  done
  exit 0
fi

if command -v aarch64-linux-gnu-objdump >/dev/null 2>&1 && command -v aarch64-linux-gnu-as >/dev/null 2>&1; then
  tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
  : > "$tmp/w.s"
  for w in "${words[@]}"; do echo ".inst ${w#0x}" >> "$tmp/w.s"; done
  aarch64-linux-gnu-as -o "$tmp/w.o" "$tmp/w.s"
  aarch64-linux-gnu-objdump -d "$tmp/w.o" | sed -n '/<\.text>:/,$p'
  exit 0
fi

echo "disasm-words: no LLVM or AArch64 binutils disassembler found" >&2
exit 1
