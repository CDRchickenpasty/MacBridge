#!/usr/bin/env bash
# Usage: bash scripts/bench-perf.sh [guest ...]
# Defaults to the five O2 benchmark guests. Set MB_LOADER to select the
# loader and PAIRS to set the measured pair count (default: 5).
# Named benchmarks must print "OK <workload>". For other guest names the
# first successful interpreter run supplies the expected stdout.
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
exec python3 "$HERE/bench-perf.py" "$@"
