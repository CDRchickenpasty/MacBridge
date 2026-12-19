---
name: Application compatibility report
about: Report whether a macOS (Mach-O) application runs with MacBridge
labels: compatibility
---

**Application**: name, version, macOS release it was built for, download/source
**Architecture of binary**: x86-64 / arm64 / universal (`file <binary>`)
**Host**: distro, kernel, CPU, GCC/Clang
**Command**:
```
macbridge run ...
```
**Result**: works / partially works / fails
**Exit code**:
**Missing symbols or errors** (from `mb-loader --verbose`):
```

```
**Notes**:
