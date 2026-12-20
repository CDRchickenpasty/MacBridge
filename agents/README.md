# For Agents

The active task is to verify the ARM64 interpreter and JIT fixes on x86-64 Linux. Use the repository's Clang and LLVM job to check the result.

## Start here

Copy this into your coding agent.

```text
Read https://raw.githubusercontent.com/CDRchickenpasty/MacBridge/main/agents/MacBridge-Kimi.txt
Work in CDRchickenpasty/MacBridge. Check current main before applying the patch.
Use a fix branch and preserve newer work. Follow the tests through completion.
Return the tested commit, Actions link, actual pass/fail/skip counts and any blocker.
```

| File | Purpose |
| --- | --- |
| [MacBridge-Kimi.txt](MacBridge-Kimi.txt) | Full prompt with an embedded copy of the patch for agents that can fetch only one file. |
| [MacBridge-2b63da4.patch](MacBridge-2b63da4.patch) | Exact changes to the ARM64 engine, fixture generator and test runner. |
| [MacBridge-2b63da4-tests.txt](MacBridge-2b63da4-tests.txt) | Local results, toolchain differences, JIT cache trade-offs and timing samples. |

## Evidence

[Commit 2b63da4](https://github.com/CDRchickenpasty/MacBridge/commit/2b63da441254350642ecc99ef5b658d1652b2bdf) had [50 passes and 41 failures in the ARM64 job](https://github.com/CDRchickenpasty/MacBridge/actions/runs/50594719665/job/156116089721). The patched local run passed 99 checks, including 32 interpreter and JIT comparisons, using Zig's Mach-O linker. Check [GitHub Actions](https://github.com/CDRchickenpasty/MacBridge/actions/workflows/ci.yml) for a run on the actual source changes with `ld64.lld`.

Keep future handoffs in this directory. Record the base commit, include the exact files and verification results, and update this index and the [main README](../README.md#for-agents) together.
