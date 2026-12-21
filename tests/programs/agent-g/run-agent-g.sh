#!/usr/bin/env bash
# Build and run the agent G tests:
#   - host unwinder unit tests (handcrafted .eh_frame, LSDA and __unwind_info)
#   - ARM64 guest @throw/@try/@catch programs in interpreter and JIT modes
# Prints RESULT lines that tests/run.sh turns into PASS/FAIL counters.
set -uo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
BUILD="$ROOT/build"
OUT="$ROOT/tests/fixtures/agent-g"
LOADER="$BUILD/mb-loader"
CLANG="${CLANG:-clang}"
LD="${LD64_LLD:-ld64.lld}"
CC="${CC:-gcc}"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

mkdir -p "$OUT" "$BUILD"

# ---- host unwinder unit tests (no clang required) -------------------------
# Link every host engine/runtime source (except main.c) so the test keeps
# building when later agents add sources in other subdirectories.  The
# dyld_*.c files (other than dyld.c) are include-fragments that dyld.c
# #includes, not translation units of their own.  cg/ and ct/ are included
# because src/shims.c dispatches the CoreGraphics/CoreText shim tables.
HOST_SRCS=()
for f in "$ROOT"/src/*.c; do
  case "$(basename "$f")" in
    main.c|dyld_bind.c|dyld_rebase.c|dyld_load_commands.c|dyld_symbols.c|dyld_objc_sections.c)
      continue ;;
  esac
  [[ -f "$f" ]] && HOST_SRCS+=("$f")
done
for d in cf foundation appkit libdispatch cg ct xpc; do
  for f in "$ROOT/src/$d"/*.c; do
    [[ -f "$f" ]] && HOST_SRCS+=("$f")
  done
done
HOST_BIN="$BUILD/agent-g-host-unwind"
HOST_LOG="$BUILD/agent-g-host-build.log"
if "$CC" -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter \
      -o "$HOST_BIN" \
      "$HERE/agent-g-host-unwind.c" \
      "${HOST_SRCS[@]}" \
      -lm -lX11 2>"$HOST_LOG"; then
  HOUT="$TMP/host.out"
  if "$HOST_BIN" >"$HOUT" 2>"$TMP/host.err"; then
    hrc=0
  else
    hrc=$?
  fi
  hseen=0
  while read -r htag hkind hname hstatus; do
    [[ "$htag" == "RESULT" && "$hkind" == "host" ]] || continue
    hseen=$((hseen + 1))
    echo "RESULT host $hname $hstatus"
  done <"$HOUT"
  if [[ $hseen == 0 ]]; then
    echo "RESULT host host-suite FAIL"
    sed -n '1,40p' "$HOST_LOG" >&2
    sed -n '1,40p' "$TMP/host.err" >&2
  fi
else
  echo "RESULT host host-build FAIL"
  sed -n '1,60p' "$HOST_LOG" >&2
fi

# ---- ARM64 guest @throw/@try/@catch programs ------------------------------
if ! command -v "$CLANG" >/dev/null 2>&1 ||
   ! command -v "$LD" >/dev/null 2>&1; then
  echo "agent-g: clang/ld64.lld not available; guest throw tests skipped" >&2
  exit 0
fi
if [[ ! -x "$LOADER" ]]; then
  echo "RESULT host loader-missing FAIL"
  echo "agent-g: missing $LOADER; run make first" >&2
  exit 0
fi

TARGET=(--target=arm64-apple-macos11)
CFLAGS=(-O0 -fobjc-arc -fobjc-exceptions -fno-constant-cfstrings
        -fobjc-runtime=macosx-11.0 -fno-stack-protector -ffreestanding
        -fno-builtin)
LDFLAGS=(-arch arm64 -platform_version macos 11.0 11.0 -e _main
         -undefined dynamic_lookup)

if ! "$CLANG" "${TARGET[@]}" -O1 -ffreestanding -fno-builtin \
      -fno-stack-protector -c "$ROOT/tests/programs/support.c" \
      -o "$TMP/support.o"; then
  echo "RESULT host guest-support-build FAIL"
  exit 0
fi
if ! "$CLANG" "${TARGET[@]}" -c \
      "$ROOT/tests/programs/agent-c/objc_msgsend_stub.S" \
      -o "$TMP/objc_stub.o"; then
  echo "RESULT host guest-stub-build FAIL"
  exit 0
fi

for t in agent-g-throw-single agent-g-try-catch agent-g-throw-across-frames \
         agent-g-nested-rethrow agent-g-nsexception-catch; do
  src="$HERE/$t.m"
  bin="$OUT/$t"
  log="$TMP/$t.log"
  if ! "$CLANG" "${TARGET[@]}" "${CFLAGS[@]}" -c "$src" -o "$TMP/test.o" \
         2>"$log" ||
     ! "$LD" "${LDFLAGS[@]}" -o "$bin" "$TMP/test.o" "$TMP/objc_stub.o" \
         "$TMP/support.o" 2>>"$log"; then
    echo "RESULT guest $t FAIL interp=build jit=build eq=no marker=no"
    sed -n '1,60p' "$log" >&2
    continue
  fi
  out0=$(MB_JIT=0 "$LOADER" "$bin" 2>&1); rc0=$?
  out1=$(env -u MB_NO_JIT MB_JIT=1 "$LOADER" "$bin" 2>&1); rc1=$?
  eq=no
  mk=no
  [[ "$out0" == "$out1" ]] && eq=yes
  [[ "$out0" == *"OK $t"* ]] && mk=yes
  status=FAIL
  [[ $rc0 == 0 && $rc1 == 0 && $eq == yes && $mk == yes ]] && status=PASS
  echo "RESULT guest $t $status interp=$rc0 jit=$rc1 eq=$eq marker=$mk"
  if [[ $status != PASS ]]; then
    echo "--- $t interpreter output (rc=$rc0) ---" >&2
    printf '%s\n' "$out0" | tail -20 >&2
    echo "--- $t JIT output (rc=$rc1) ---" >&2
    printf '%s\n' "$out1" | tail -20 >&2
    echo "--- $t unwind trace (MB_UNWIND_DEBUG=1, interpreter) ---" >&2
    MB_UNWIND_DEBUG=1 MB_JIT=0 "$LOADER" "$bin" 2>&1 | tail -80 >&2
  fi
done
exit 0
