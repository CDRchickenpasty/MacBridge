"""Validate and time fresh MacBridge processes in alternating mode order."""

import os
from pathlib import Path
import re
from statistics import median
import subprocess
import sys
from time import monotonic_ns


ROOT = Path(__file__).resolve().parent.parent
WORKLOADS = ("fpbench", "image", "intloop", "matmul", "sort")


def run(loader, guest, env, jit, expected=None, *, timed=False, stats=False):
    run_env = dict(env, MB_JIT=str(jit))
    if stats:
        run_env["MB_JIT_STATS"] = "1"
    start = monotonic_ns()
    result = subprocess.run([loader, guest], env=run_env, capture_output=True)
    elapsed = monotonic_ns() - start
    mode = "JIT" if jit else "interpreter"
    if result.returncode:
        detail = result.stderr.decode(errors="replace").strip()
        raise ValueError(f"{mode} exited {result.returncode}: {detail}")
    if expected is not None and result.stdout != expected:
        raise ValueError(f"{mode} produced {result.stdout[:160]!r}; expected {expected[:160]!r}")
    if stats:
        lines = result.stderr.decode(errors="replace").splitlines()
        for line in lines:
            match = re.fullmatch(r"mb-loader: jit stats: .*\bblock_invocations=([0-9]+) .*", line)
            if match and int(match[1]) > 0:
                return line
        raise ValueError("JIT reported no translated block invocations")
    return elapsed if timed else result.stdout


def benchmark(loader, guest, pairs, env):
    match = re.fullmatch(r"bench-(.+)-O[0-3]", guest.name)
    expected = f"OK {match[1]}\n".encode() if match else None
    expected = run(loader, guest, env, 0, expected)
    run(loader, guest, env, 1, expected)
    samples = [[], []]
    for pair in range(pairs):
        for jit in (pair % 2, 1 - pair % 2):
            samples[jit].append(run(loader, guest, env, jit, expected, timed=True))
    stats = run(loader, guest, env, 1, expected, stats=True)
    interp, jit = (median(values) / 1e6 for values in samples)
    verdict = "faster" if jit < interp else "slower" if jit > interp else "equal"
    print(f"{guest.name:<22} {interp:12.3f} {jit:12.3f} {interp / jit:8.2f}x  "
          f"{verdict} ({(interp - jit) / interp * 100:+.1f}%)")
    print(f"  {stats}")


def main(args):
    raw_pairs = os.environ.get("PAIRS", "5")
    if not re.fullmatch(r"[1-9][0-9]*", raw_pairs):
        raise ValueError("PAIRS must be a positive decimal integer")
    pairs = int(raw_pairs)
    loader = Path(os.environ.get("MB_LOADER", ROOT / "build/mb-loader")).resolve()
    guests = [Path(arg).absolute() for arg in args] if args else [
        ROOT / "tests/fixtures/clang" / f"bench-{name}-O2" for name in WORKLOADS
    ]
    for path in [loader, *guests]:
        if not path.is_file() or not os.access(path, os.X_OK):
            raise ValueError(f"missing or non-executable binary: {path}")
    env = os.environ.copy()
    for variable in ("MB_NO_JIT", "MB_TRACE", "MB_JIT_STATS"):
        env.pop(variable, None)
    print(f"{'benchmark':<22} {'interp(ms)':>12} {'jit(ms)':>12} {'speedup':>9}  verdict")
    failed = False
    for guest in guests:
        try:
            benchmark(loader, guest, pairs, env)
        except (OSError, ValueError) as error:
            print(f"{guest.name}: INVALID ({error})", file=sys.stderr)
            failed = True
    return int(failed)


if __name__ == "__main__":
    try:
        sys.exit(main(sys.argv[1:]))
    except (OSError, ValueError) as error:
        sys.exit(f"bench-perf: {error}")
