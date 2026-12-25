# Apple-built arm64 fixtures

Real Apple-built Mach-O fixtures for agent B's Wave 4 fixture contract
(`tests/programs/agent-b/APPLE_DESIGN.md`). Do not modify the binaries.

## Files

| Path | Type | Size | sha256 |
| --- | --- | --- | --- |
| `hello-apple` | thin arm64 `MH_EXECUTE` | 51080 bytes | `8d0385b1d47bd801d2d7467b939afa01b400f456fe89eb46a8cedb55ab5317ee` |
| `SampleAppleApp.app/Contents/MacOS/SampleAppleApp` | thin arm64 `MH_EXECUTE` | 53552 bytes | `7fe6fa6a9324b9ddae9be8185ff4ce30430b0bda164898e0b1182eb24ecfca9c` |
| `SampleAppleApp.app/Contents/Info.plist` | binary plist | 325 bytes | — |

Sources: `tools/apple-fixtures/hello.m`, `tools/apple-fixtures/SampleAppleApp.m`,
`tools/apple-fixtures/Info.plist`; built by `.github/workflows/apple-fixtures.yml`.

## Build provenance

- GitHub Actions run `51163060474` (workflow `apple-fixtures`, commit
  `d0586a8`, branch `fixtures/apple-built-macos15`).
- Runner: `macos-15-intel` (macOS 15 Intel, x86-64).
- Apple clang version 17.0.0 (`arm64-apple-macos11.0`).
- Apple ld version 1167.5.
- macOS SDK 15.5.
- Thin arm64 binaries cross-compiled on the Intel runner, targeting macOS 11.0.

Not natively executed on the runner: in run `51163060474` the workflow's
"Run both fixtures on macOS" step was skipped; the run built and statically
verified the Mach-O files only. Execution coverage came from `mb-loader`
(Linux x86-64) with the real-fixture harness.

## Static verification

`file` (both executables):

```
Mach-O 64-bit arm64 executable, flags:<NOUNDEFS|DYLDLINK|TWOLEVEL|PIE>
```

`lipo -info`:

```
Non-fat file: hello-apple is architecture: arm64
Non-fat file: SampleAppleApp.app/Contents/MacOS/SampleAppleApp is architecture: arm64
```

`otool -L` dependency list (the same `LC_LOAD_DYLIB` set recorded by the
build workflow's verification step; confirmed with
`llvm-objdump --macho --dylibs-used` on the committed binaries):

`hello-apple`:

```
/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation (compatibility version 300.0.0, current version 3502.1.255)
/usr/lib/libobjc.A.dylib (compatibility version 1.0.0, current version 228.0.0)
/usr/lib/libSystem.B.dylib (compatibility version 1.0.0, current version 1351.0.0)
/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation (compatibility version 150.0.0, current version 3502.1.255)
```

`SampleAppleApp.app/Contents/MacOS/SampleAppleApp`:

```
/System/Library/Frameworks/AppKit.framework/Versions/C/AppKit (compatibility version 45.0.0, current version 2575.60.5)
/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation (compatibility version 300.0.0, current version 3502.1.255)
/usr/lib/libobjc.A.dylib (compatibility version 1.0.0, current version 228.0.0)
/usr/lib/libSystem.B.dylib (compatibility version 1.0.0, current version 1351.0.0)
/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation (compatibility version 150.0.0, current version 3502.1.255)
```

All dependencies are system paths under `/usr/lib/` or
`/System/Library/Frameworks/`; there are no Swift, `@rpath`,
`@loader_path`, `@executable_path` or third-party dependency paths. Direct
Mach-O header checks used by `tests/programs/agent-b/check-apple-fixture.sh`
also confirm thin ARM64 (`cputype 0x0100000C`, filetype 2) and no fat header.
These are structural/tool provenance checks, not proof of compiler identity.
