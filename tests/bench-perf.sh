#!/usr/bin/env bash
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export MB_LOADER="$tmp/loader" PAIRS=3 LOG="$tmp/log"
export MB_NO_JIT=1 MB_TRACE=1 MB_JIT_STATS=9 MB_JIT=9
guest="$tmp/bench-image-O2"
touch "$guest"
cat > "$MB_LOADER" <<'SH'
#!/usr/bin/env bash
set -eu
[[ ! -v MB_NO_JIT && ! -v MB_TRACE ]]
echo "$MB_JIT:${MB_JIT_STATS-}" >> "$LOG"
case ${CASE-} in
  fail) exit 139 ;;
  wrong) echo 'wrong output'; exit 0 ;;
  timed) if [[ $(wc -l < "$LOG") == 4 ]]; then exit 1; fi ;;
  newline) if [[ $MB_JIT == 1 ]]; then printf 'OK image'; exit 0; fi ;;
esac
echo 'OK image'
if [[ ${MB_JIT_STATS-} == 1 ]]; then
  echo "mb-loader: jit stats: blocks_cached=1 block_invocations=${BLOCKS:-2} interpreter_fallbacks=0 code_bytes=10" >&2
fi
SH
chmod +x "$MB_LOADER" "$guest"

bench() { bash "$HERE/scripts/bench-perf.sh" "$@"; }
reject() {
  if bench "$@" > "$tmp/out" 2>&1; then
    echo "unexpected benchmark success" >&2
    exit 1
  fi
}

bench "$guest" > "$tmp/out"
grep -q 'block_invocations=2' "$tmp/out"
printf '0:\n1:\n0:\n1:\n1:\n0:\n0:\n1:\n1:1\n' | diff - "$LOG"
for scenario in fail wrong timed newline; do
  : > "$LOG"
  CASE=$scenario reject "$guest"
  grep -q INVALID "$tmp/out"
done
BLOCKS=0 reject "$guest"
grep -q 'no translated block invocations' "$tmp/out"
for count in 0 -1 08 2.5 '' 3x; do
  PAIRS=$count reject "$guest"
  grep -q 'positive decimal integer' "$tmp/out"
done
reject "$tmp/missing"
grep -q 'non-executable binary' "$tmp/out"
MB_LOADER="$tmp/missing" reject "$guest"
grep -q 'non-executable binary' "$tmp/out"
