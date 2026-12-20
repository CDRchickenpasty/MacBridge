#!/usr/bin/env bash
# Measure interpreter vs JIT performance on a compiled ARM64 benchmark.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BIN="${MB_LOADER:-$HERE/build/mb-loader}"
PROG="${1:-$HERE/tests/fixtures/clang/bench-intloop-O2}"

if [ ! -x "$BIN" ] || [ ! -x "$PROG" ]; then
  echo "skip: bench-perf (missing loader or benchmark)"
  exit 0
fi

t0=$(date +%s%N)
"$BIN" "$PROG" >/dev/null
t1=$(date +%s%N)
t2=$(date +%s%N)
MB_JIT=1 "$BIN" "$PROG" >/dev/null
t3=$(date +%s%N)
interp_ns=$((t1 - t0))
jit_ns=$((t3 - t2))
awk -v i="$interp_ns" -v j="$jit_ns" -v p="$(basename "$PROG")" \
  'BEGIN { printf "bench %s: interpreter=%.2fms jit=%.2fms speedup=%.2fx\n", p, i/1e6, j/1e6, (j > 0 ? i/j : 0) }'
