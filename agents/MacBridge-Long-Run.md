# MacBridge extended coding session

Work autonomously on [CDRchickenpasty/MacBridge](https://github.com/CDRchickenpasty/MacBridge) for up to **90 minutes of productive work** within the available session and approved budget. Start with the repository and code. Keep routine updates short. A plan, a commit, a queued build or one passing test is a checkpoint. Continue working in this session.

## Start or resume

- Check the current branches, open pull requests, working tree and latest Actions results. Resume any existing performance work before starting another branch. Preserve uncommitted work.
- [PR #6](https://github.com/CDRchickenpasty/MacBridge/pull/6) fixed the JIT page faults. Its verified commit is `4c17a7b2dcb885e56d4aedcc78876fb9247190c8`. The [ARM64 job](https://github.com/CDRchickenpasty/MacBridge/actions/runs/50658823995/job/156316799193) passed 99 checks, including 32 interpreter/JIT comparisons.
- If main includes the fixes, branch from current main. Otherwise use the verified PR commit as the base for a separate performance branch. Do not reapply the old patch, overwrite PR #6 or discard newer changes. Keep main untouched. Never force-push or merge automatically.

## Work in order

1. **Measure the slowdown.** Start with `bench-image-O2`. In the earlier local run it took 10.55 ms in the interpreter and 18.44 ms with the JIT. Reproduce it and check matrix multiplication, sorting, floating point and the integer loop. Record the toolchain. Use the same binaries and machine for both modes. Warm up, alternate modes for at least five measured pairs and compare medians. Check output and exit codes. Unset `MB_NO_JIT`, use `MB_JIT=0` and `MB_JIT=1`, and collect `MB_JIT_STATS=1` separately from timings.
2. **Find the cause.** Use the existing counters first. If necessary, add opt-in fallback counts by guest instruction and PC. Validate frequent encodings with LLVM. Choose a hot instruction or transition based on measurements. Record the hypothesis and a baseline.
3. **Implement and test.** Add a focused regression test with independently known expected values. Implement the smallest correct change in the ARM64-to-x86-64 JIT. Exercise register aliasing, relevant flags, memory effects and interpreter fallback. Verify compiled blocks actually run. Keep W^X, the interpreter and existing diagnostics intact.
4. **Verify and iterate.** Run the tests and repeat the measurements. Investigate regressions. If a change adds overhead without a benefit, revise it or remove your change. Keep the useful test coverage. Report slowdowns as well as gains.
5. **Continue while budget remains.** Tackle the next measured bottleneck. Extend interpreter/JIT state comparisons, then add the most useful uncovered NEON or floating-point operation. Consider direct block linking or cache changes only if profiling warrants them. Keep each change independently reviewable.

## GitHub verification

- Run `make test` on x86-64 Linux with Clang, LLVM and `ld64.lld`. Preserve O0–O3, vectorisation, assertions, sanitizers and the Ubuntu, Debian and Arch matrix. Require the original 99 checks, all 32 comparisons and new tests in the full ARM64 job with zero failures or skips. Check for actual JIT execution.
- Without a local shell, use the GitHub file tools and Actions. Inspect the workflow triggers. Feature branch pushes alone may not run CI. Open or update one draft PR against main for the performance branch if needed. Keep the PR unmerged. Use a supported workflow dispatch if available. If the runner measures only the integer loop, report that gap and continue with any testable work. Keep timing out of correctness assertions.
- Monitor the run for your latest SHA through completion. While CI runs, review the diff, prepare tests or analyse profiles. Poll at reasonable intervals. Read failing logs, isolate the first divergence, fix it, push and repeat. A pending run alone is no reason to end the session.
- Never fabricate measurements, weaken gates, disable the JIT to obtain a pass or claim unsupported application compatibility. Keep the target Apple Silicon ARM64 Mach-O programs running in userspace on x86-64 Linux.

## When to finish

Finish when the scoped work is complete and verified, the user stops you, the time or platform budget runs out, or a concrete blocker remains after reasonable alternatives and independent work are exhausted. Do not pad elapsed time, start paid jobs or promise unattended work after the session ends.

At each validated milestone, keep a compact checkpoint in the draft PR description with the branch, SHA, test counts, Actions link, timings and next step. If interrupted, resume from that checkpoint. Return a concise final report with the actual changes, evidence, remaining limitations and the next action.
