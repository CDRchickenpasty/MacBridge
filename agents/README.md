# For Agents

## JIT performance work

[Resume PR #7](PR7-Resume.md) · [Prepared commit](https://github.com/CDRchickenpasty/MacBridge/commit/e401b8a8da65092b504f2cde633e7fa41bd49fa6)

For the existing performance branch, copy this into your agent.

```text
Read https://raw.githubusercontent.com/CDRchickenpasty/MacBridge/main/agents/PR7-Resume.md
Resume PR #7 from its current head. Verify the base before making changes.
Continue through CI, benchmark validation and profiling. Keep the PR unmerged.
```

## General coding sessions

[Extended coding prompt](MacBridge-Long-Run.md) · [Verified ARM64 fixes](https://github.com/CDRchickenpasty/MacBridge/pull/6) · [GitHub Actions](https://github.com/CDRchickenpasty/MacBridge/actions)

Paste this into your coding agent.

```text
Read https://raw.githubusercontent.com/CDRchickenpasty/MacBridge/main/agents/MacBridge-Long-Run.md
Start or resume the work now. Use up to 90 minutes of productive time within the
available session. Continue through implementation, testing, CI and performance
measurement. Keep the draft PR updated so another session can resume.
```

The first performance target is the image benchmark. The earlier JIT run was slower than the interpreter on this workload. Check the current measurements before selecting an optimisation.

## ARM64 patch archive

[PR #6](https://github.com/CDRchickenpasty/MacBridge/pull/6) contains the changes below. Check whether the branch already includes them before using these files.

| File | Purpose |
| --- | --- |
| [MacBridge-Kimi.txt](MacBridge-Kimi.txt) | Original patch instructions with an embedded copy of the diff. |
| [MacBridge-2b63da4.patch](MacBridge-2b63da4.patch) | Exact changes to the ARM64 engine, fixture generator and test runner. |
| [MacBridge-2b63da4-tests.txt](MacBridge-2b63da4-tests.txt) | Local results, toolchain differences, JIT cache trade-offs and timing samples. |

[The original ARM64 job](https://github.com/CDRchickenpasty/MacBridge/actions/runs/50594719665/job/156116089721) had 50 passes and 41 failures. [The PR job](https://github.com/CDRchickenpasty/MacBridge/actions/runs/50658823995/job/156316799193) passed all 99 checks with zero skips, including 32 interpreter/JIT comparisons.

Keep future handoffs in this directory. Record the base commit, include the relevant files and verification results, and update this index and the [main README](../README.md#for-agents) together.
