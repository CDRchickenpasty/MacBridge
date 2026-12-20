# Resume PR #7 on the tested baseline

Work in [CDRchickenpasty/MacBridge](https://github.com/CDRchickenpasty/MacBridge) on the existing [draft PR #7](https://github.com/CDRchickenpasty/MacBridge/pull/7). Use up to 90 minutes of productive time within the session and approved budget. Continue through implementation, testing, CI and measurements. Save progress in the PR description if the session ends. Keep main and PR #6 unchanged. No force pushes or automatic PR merges.

## Recover the missing fixes first

The [original ARM64 job](https://github.com/CDRchickenpasty/MacBridge/actions/runs/50659772179/job/156319724143) ran on a branch that started from `2b63da4`, before PR #6. It had **54 passes and 37 failures**, including 14 JIT runs returning 139. The performance step was skipped. There is no valid benchmark from that job.

A [prepared commit](https://github.com/CDRchickenpasty/MacBridge/commit/e401b8a8da65092b504f2cde633e7fa41bd49fa6) puts PR #6's verified runtime and regression tests on top of PR #7's negative cache. The only changed files are `src/arm64.c`, `scripts/gen-fixtures.py` and `tests/run.sh`. It preserves whole-page ownership and uses the host page size in the cache capacity check.

- Expected old tip of `perf/jit-negative-cache` is `bbb644c224f40f5d2380113cefa202c7a3d0b992`.
- Prepared child commit on `agents/pr7-verified-base` is `e401b8a8da65092b504f2cde633e7fa41bd49fa6`.

Read the live PR head and compare the two revisions first. If the old tip is still current, review the three-file diff and fast-forward **only** `perf/jit-negative-cache` to the prepared child. With GitHub tools use a branch ref update with `force=false` and the expected old SHA where supported. With a shell the following works from a clean checkout.

```bash
set -eu
git fetch origin perf/jit-negative-cache agents/pr7-verified-base
test "$(git rev-parse origin/perf/jit-negative-cache)" = bbb644c224f40f5d2380113cefa202c7a3d0b992
test "$(git rev-parse origin/agents/pr7-verified-base)" = e401b8a8da65092b504f2cde633e7fa41bd49fa6
git push origin e401b8a8da65092b504f2cde633e7fa41bd49fa6:refs/heads/perf/jit-negative-cache
```

If the fixes are already present, continue verification. If the branch diverged, preserve the intervening work and integrate just the missing changes. Do not reset a branch or reapply the old patch blindly. If ref updates are unavailable but a file API is available, copy the three files from the prepared commit only after confirming the old tip matches. Verify all three resulting blob IDs against that commit.

## Verify and continue

1. Monitor the existing PR's Actions runs for the new SHA. Read the ARM64 job log. Require all original 99 checks including 32 interpreter/JIT comparisons, zero failures and zero skips in the full job. Verify the distro, sanitizer, package and code quality jobs. Diagnose failures and rerun. A queued run is a checkpoint.
2. Fix `scripts/bench-perf.sh` in a separate commit. The current script timed two failing modes as valid and ignored a failed timed invocation in local probes. Require exit 0 and correct, identical output on every warm-up and measured invocation. Reject missing binaries and malformed pair counts. Return failure for invalid results. Explicitly select each mode and unset `MB_NO_JIT`, tracing and stats while timing. Alternate I/J then J/I. Use a monotonic clock, keep stats separate, and confirm actual JIT activity for each workload. Ensure the CI pipeline propagates benchmark errors through `tee`. Add a small regression test for invalid results and ordering.
3. Compare PR #6 and the corrected branch on the same runner using identical guest binaries, compiler settings and at least five measured pairs. Report per-benchmark medians for the interpreter and both JIT versions. Separate cache improvement from parity with the interpreter. State what the environment could and could not measure.
4. Profile first. A miss on the very first undecodable instruction ends decoding immediately. The 64-instruction cap is a maximum for a valid block. Investigate linear cache searches and frequent scalar fallbacks. Recount with your actual guest binaries before choosing an optimisation. Add focused tests for the hottest verified case and rerun the full suite. Defer direct block linking until the image, sort and matrix benchmarks reach parity and profiling supports it.

Preserve W^X, vectorisation, O0 through O3, expected values and the interpreter fallback. Keep the draft PR description accurate. Report the tested SHA, run URLs, actual counts, before/after medians, any remaining regression and the next action. If a concrete tool or session limit stops you, record the last verified step.

## Local evidence for the prepared commit

The Linux x86-64 run used GCC, Clang 21 ARM64 guests and Zig's Mach-O linker. It passed 99 checks including all 32 comparisons. GitHub's `ld64.lld` result for this combination needs its own run.

Separate timings below are local medians in milliseconds, including process startup. The same O2 guest binaries ran in a balanced four-mode order for 12 measured rounds after warm-up. Every run had successful and matching output. Separate probes confirmed translated blocks executed.

| Workload | PR #6 interpreter | PR #6 JIT | Combined interpreter | Combined JIT |
| --- | ---: | ---: | ---: | ---: |
| Image | 11.264 | 17.603 | 10.754 | 14.531 |
| Sort | 7.767 | 7.861 | 7.400 | 6.612 |
| Matrix multiply | 5.592 | 7.749 | 5.222 | 6.008 |
| Floating point | 2.432 | 3.320 | 2.153 | 3.183 |
| Integer loop | 586.693 | 37.065 | 593.931 | 36.697 |

On the local image workload, `MB_JIT=1` with `-vv` showed 80,943 interpreter fallbacks. LLVM identified 36,864 LDRB, 12,291 SXTW and 12,290 CSEL operations, together about 76% of the total. Matrix multiply had 13,824 MADD fallbacks out of 31,614. These counts depend on the guest compiler.
