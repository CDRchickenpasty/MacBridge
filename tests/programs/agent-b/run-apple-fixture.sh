#!/usr/bin/env bash
# run-apple-fixture.sh — run an owner-provided real Apple-built executable
# or .app in interpreter and JIT (Wave 4 DB4.2 A). Success: rc 0 in both
# modes, identical combined stdout+stderr, and MB_APPLE_FIXTURE_EXPECT (when
# set) present in the output. No real fixture is required in CI; when unset
# run-agent-b prints a SKIP with attribution. This script never claims a
# synthetic fixture is Apple-built.
set -uo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
BIN="$ROOT/build/mb-loader"
path="${1:-${MB_APPLE_FIXTURE:-}}"

if [[ -z $path ]]; then
  echo "SKIP: real Apple fixture (MB_APPLE_FIXTURE unset; synthetic fixtures only; see tests/programs/agent-b/APPLE_FIXTURE.md)"
  exit 0
fi
if [[ ! -e $path && -e "$ROOT/$path" ]]; then
  path="$ROOT/$path"
fi
if [[ ! -e $path ]]; then
  echo "FAIL: real Apple fixture: no such path: $path"
  exit 1
fi
if [[ ! -x $BIN ]]; then
  echo "FAIL: real Apple fixture: missing loader $BIN"
  exit 1
fi
export MB_REPLACE_PREFIX="${MB_REPLACE_PREFIX:-$ROOT/tests/programs/agent-b/out/replacements}"
bash "$HERE/check-apple-fixture.sh" "$path" exe || exit 1

# .app bundles need an X display and the auto-terminate timer; the CLI uses
# the same bounded timeout so a broken fixture cannot hang CI forever.
IS_APP=0
if [[ -d $path || $path == *.app ]]; then
  IS_APP=1
  export MB_APPKIT_AUTOTERMINATE_MS="${MB_APPKIT_AUTOTERMINATE_MS:-2000}"
  echo "info: app fixture DISPLAY=${DISPLAY:-<unset>} MB_APPKIT_AUTOTERMINATE_MS=$MB_APPKIT_AUTOTERMINATE_MS (Xvfb/openbox window trace when available)"
fi

exp="${MB_APPLE_FIXTURE_EXPECT:-}"
if command -v timeout >/dev/null 2>&1; then
  out0=$(timeout 20 env -u MB_JIT -u MB_NO_JIT "$BIN" "$path" 2>&1); rc0=$?
  out1=$(timeout 20 env -u MB_NO_JIT MB_JIT=1 "$BIN" "$path" 2>&1); rc1=$?
else
  out0=$(env -u MB_JIT -u MB_NO_JIT "$BIN" "$path" 2>&1); rc0=$?
  out1=$(env -u MB_NO_JIT MB_JIT=1 "$BIN" "$path" 2>&1); rc1=$?
fi
same=no
[[ "$out0" == "$out1" ]] && same=yes
if [[ $rc0 == 0 && $rc1 == 0 && $same == yes &&
      ( -z "$exp" || "$out0" == *"$exp"* ) ]]; then
  echo "PASS: real Apple fixture $(basename "$path") interpreter/JIT identical rc=0"
  echo "info: expected substring: ${exp:-<none>}"
  exit 0
fi
echo "FAIL: real Apple fixture $(basename "$path") interp_rc=$rc0 jit_rc=$rc1 identical=$same expected=${exp:-<none>}"
echo "--- interpreter output (tail) ---"
printf '%s\n' "$out0" | tail -40
echo "--- JIT output (tail) ---"
printf '%s\n' "$out1" | tail -40
exit 1
