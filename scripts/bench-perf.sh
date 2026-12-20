#!/usr/bin/env bash
# Measure interpreter vs JIT performance on compiled ARM64 benchmarks.
#
# Usage: scripts/bench-perf.sh [binary ...]
#   Default: every tests/fixtures/clang/bench-*-O2 binary.
# Environment: MB_LOADER (loader path), PAIRS (measured pairs, default 5).
#
# Method: one warm-up per mode, then PAIRS alternating interleaved pairs
# (interpreter, JIT) so drift affects both; medians are reported. Both modes
# must produce identical stdout and exit status, otherwise the sample is marked
# invalid (a faster wrong answer is not a result). JIT statistics are collected
# separately from the timed runs so they cannot perturb the timings.
set -uo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BIN="${MB_LOADER:-$HERE/build/mb-loader}"
PAIRS="${PAIRS:-5}"

if [ "$#" -gt 0 ]; then
  PROGS=("$@")
else
  PROGS=("$HERE"/tests/fixtures/clang/bench-*-O2)
fi

if [ ! -x "$BIN" ]; then
  echo "skip: bench-perf (no loader at $BIN)"
  exit 0
fi

now_ns() { date +%s%N; }

median() { # median of stdin numbers
  sort -n | awk '{ a[NR] = $1 } END { if (NR == 0) { print 0; exit } print (NR % 2 ? a[(NR+1)/2] : (a[NR/2] + a[NR/2+1]) / 2) }'
}

printf '%-22s %12s %12s %9s  %s\n' "benchmark" "interp(ms)" "jit(ms)" "speedup" "verdict"
for prog in "${PROGS[@]}"; do
  [ -x "$prog" ] || continue
  name=$(basename "$prog")

  out_i=$("$BIN" "$prog" 2>/dev/null); rc_i=$?
  out_j=$(MB_JIT=1 "$BIN" "$prog" 2>/dev/null); rc_j=$?
  if [ "$rc_i" != "$rc_j" ] || [ "$out_i" != "$out_j" ]; then
    printf '%-22s %12s %12s %9s  %s\n' "$name" - - - "INVALID (rc $rc_i/$rc_j, differing output)"
    continue
  fi

  # Warm-up (page cache, JIT translation for the JIT path).
  "$BIN" "$prog" >/dev/null 2>&1
  MB_JIT=1 "$BIN" "$prog" >/dev/null 2>&1

  : > /tmp/mb_int.$$; : > /tmp/mb_jit.$$
  for _ in $(seq 1 "$PAIRS"); do
    t0=$(now_ns); "$BIN" "$prog" >/dev/null 2>&1; t1=$(now_ns)
    echo $((t1 - t0)) >> /tmp/mb_int.$$
    t2=$(now_ns); MB_JIT=1 "$BIN" "$prog" >/dev/null 2>&1; t3=$(now_ns)
    echo $((t3 - t2)) >> /tmp/mb_jit.$$
  done
  ims=$(median < /tmp/mb_int.$$); jms=$(median < /tmp/mb_jit.$$)
  rm -f /tmp/mb_int.$$ /tmp/mb_jit.$$

  verdict=slower
  awk -v i="$ims" -v j="$jms" 'BEGIN { exit !(j < i) }' && verdict=faster
  awk -v i="$ims" -v j="$jms" 'BEGIN { d = (i > 0) ? (j - i) / i * 100 : 0; printf "%-22s %12.2f %12.2f %8.2fx  %s (%+.1f%%)\n", "'"$name"'", i/1e6, j/1e6, (j > 0 ? i/j : 0), "'"$verdict"'", -d }'
done

# JIT activity, collected after the timings (not part of the measurement).
if [ -x "$HERE/tests/fixtures/clang/bench-intloop-O2" ]; then
  echo
  echo "JIT statistics (intloop):"
  MB_JIT=1 MB_JIT_STATS=1 "$BIN" "$HERE/tests/fixtures/clang/bench-intloop-O2" 2>&1 >/dev/null | sed -n 's/^/  /p'
fi
