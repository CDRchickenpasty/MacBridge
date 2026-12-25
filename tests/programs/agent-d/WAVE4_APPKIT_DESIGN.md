# Agent D — Wave 4 design (app bundle XML Info.plist + real WM + SampleApp)

Branch: `feat/agent-d-wave4-appkit`, based on main `4bae21b` (421 passed /
159 comparisons / 0 failed / 0 skipped). Status: **T1–T6 implemented;
DD4.1–DD4.4 approved as (a) and validated on the D-applied main `4bae21b`
scratch tree and the base `054dec2` fresh-tree simulation.**

## T1 — H XML plist API confirmed on main 4bae21b

Agent H's public `NSPropertyListSerialization` API is present in main:

- `src/mb_foundation_io.h` publishes `NSPropertyListSerialization_class()`
  and `mb_foundation_io_init()`.  With `MB_FOUNDATION_IO_IMPL`, it also
  declares the shared C entry points D needs:
  - `void *mb_h_io_plist_parse_bytes(const uint8_t *bytes, size_t len,
    uint64_t *format_out, void **errp);`
  - `int mb_h_io_dict_get(void *obj, void ***keys, void ***values,
    size_t *count);`
  - `const char *mb_h_io_nsstring_cstr(void *obj, size_t *len);`
  - `uint64_t mb_h_io_call_instance(void *obj, const char *selname,
    uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5);`
  - constants `NSPropertyListXMLFormat_v1_0` (100),
    `NSPropertyListBinaryFormat_v1_0` (200).
- `src/foundation/ns_plist.c` registers the host class method
  `+propertyListWithData:options:format:error:`
  (`@48@0:8@16Q24^Q32^@40`).  Its implementation calls
  `mb_h_io_plist_parse_bytes`, which accepts bplist00 and XML input and
  reports `format_out=100` for XML / `200` for binary.  XML parsing covers
  plist/dict/array/key/string/integer/real/true/false/date/data with
  malformed input returning NULL + NSError (`NSCocoaErrorDomain` 3840).
  Returned objects are H/agent C Foundation objects (NSDictionary,
  NSArray, NSString, NSNumber, NSData, NSDate).  `mb_shims_init()` calls
  `mb_foundation_io_init()`, so the class/helper is registered for
  `mb-loader` runs.
- Current gap: `src/cf/cf_bundle.c` `CFBundleCreate` reads
  `Contents/Info.plist` with `mb_cf_bplist_parse` only; XML bundles fail
  with `CFBundleCreate: ... invalid Info.plist`.  `src/app_bundle.c`
  creates the bundle with `CFBundleCreate` and therefore inherits the
  binary-only limit.  Existing `CFBundleGetIdentifier` and
  `CFBundleGetValueForInfoDictionaryKey` are the public metadata reads;
  `CFBundleName` / `CFBundleShortVersionString` are read through the
  latter.

## DD4.1 — XML Info.plist: recommend (a)

**(a) H's NSPropertyListSerialization parse with D's binary fallback.**
T2 will:

1. In `src/app_bundle.c`, read `Contents/Info.plist` bytes (bounded by
   the existing 16 MiB limit).  If the bytes start with `bplist00`, keep
   the existing `CFBundleCreate` / `CFBinaryPList` path unchanged.
   Otherwise parse XML through H's public parse entry
   (`mb_h_io_plist_parse_bytes`, guarded by `__has_include("mb_foundation_io.h")`
   / a weak fallback so a tree without H still builds).  The XML parse
   returns an H Foundation dictionary.
2. Convert the H Foundation plist tree into a D CFDictionary (recursive
   string/NSNumber bool+integer/real/array/dictionary/data conversion;
   unsupported objects fail with a quoted `Info.plist` error).  Reject a
   non-dictionary root, missing/non-string `CFBundleExecutable`, and the
   existing invalid-executable name rules unchanged.
3. Create the `CFBundleRef` from the parsed dictionary through a new
   D-owned extension in `src/mb_cf.h` / `src/cf/cf_bundle.c`
   (`mb_cf_bundle_create_with_info`), so `CFBundleGetMainBundle`,
   `CFBundleGetExecutableName`, `CFBundleGetIdentifier`,
   `CFBundleGetValueForInfoDictionaryKey`, `mb_cf_bundle_set_main` and
   `NSApplicationMain` keep using one CFBundle object.  `CFBundleName`
   and `CFBundleShortVersionString` are exposed through
   `CFBundleGetValueForInfoDictionaryKey` (no silent nil).
4. Keep the explicit error when XML is present without H's parser
   (`XML Info.plist requires agent H NSPropertyListSerialization`);
   binary bundles keep working on raw trees.

Tests (T2): generate an XML Info.plist bundle variant from
`build-test-app.sh` (same ARM64 executable/dylib, XML plist with
`CFBundleExecutable`, `CFBundleIdentifier`, `CFBundleName`,
`CFBundleShortVersionString`); add a guest probe/test that reads the main
bundle's identifier/name/short version and runs the existing Hello label
under interpreter and JIT; add malformed-XML/non-dict/missing-executable
error checks; keep the binary TestApp.app path green.  The XML and binary
bundles use the same launch contract and exit status.

## DD4.2 — Real WM in CI: recommend (a)

**openbox under Xvfb, with bare-Xvfb runs kept.**  T3 will:

- Add `openbox` to the CI X11/Xvfb install lists (`ci.yml` clang-arm64
  step and any package jobs that run AppKit tests); document that it is
  CI-only test tooling, not a MacBridge runtime dependency.
- Add a Wave 4 real-WM test block in `tests/run.sh` that starts Xvfb
  :99 and `openbox --sm-disable` when `openbox` is available, waits for
  the WM (`_NET_SUPPORTING_WM_CHECK` / `xprop -root`), then runs the
  real-WM checks: window reparented/decorated by openbox, `WM_NAME`,
  `_NET_WM_NAME` UTF8_STRING, `WM_CLASS` (`MacBridge`/`NSWindow` or
  `NSPanel`), `WM_NORMAL_HINTS`, `WM_PROTOCOLS` with
  `WM_DELETE_WINDOW`, `WM_DELETE_WINDOW` ClientMessage close, X11 Q
  keycode → Apple keycode 12 + Command Cmd-Q, and configure/resize
  redraw.  Existing bare-Xvfb `TestApp`, `ObjCApp` and Wave 3 blocks stay
  unchanged and separate.
- If `openbox` is missing, the real-WM block reports an explicit skip
  and the bare-Xvfb `agent-d-wm` variant remains the CI fallback; the
  test prints the bare-Xvfb suffix and never claims real-WM decorations.
  In CI openbox is installed and the real-WM PASS is required.
- Signoff note: no details of openbox configuration are needed
  (`--sm-disable`); if the WM fails to start, the block fails loudly
  rather than silently falling back.

## DD4.3 — SampleApp.app scope (recommended as listed)

T4 will add `tests/programs/agent-d/SampleApp.app` built by a D-owned
`build-sample-app.sh` (ARM64 ObjC guest + Info.plist) with:

- two NSWindow instances (distinct titles, one key/order-front, both
  visible) and a content view;
- an in-app NSMenu with titled items and an action;
- an NSButton with target/action;
- an editable NSTextField with a delegate change callback;
- one NSAlert (message/informative/OK modal);
- an NSTimer plus a dispatch main-queue block;
- Cmd-Q termination and close-button termination paths;
- trace/marker output for every interaction, asserting the Wave 3
  features compose in one app.

SampleApp runs via `mb_app_bundle_launch` under Xvfb + openbox, in
interpreter and JIT (`MB_JIT=0` / `MB_JIT=1`), with a 5 s timeout and
`MB_APPKIT_TRACE=1`, asserting identical outputs and exit 0.  No nib
claim beyond H's keyed-archive contract; owner may trim scope before T4.

## DD4.4 — Docs

T6 updates COMPATIBILITY.md's app-bundle section to state that XML and
binary Info.plist are supported (H XML parse + D CFBinaryPList fallback),
notes the openbox real-WM CI coverage and bare-Xvfb fallback, and records
SampleApp.  ARCHITECTURE/CHANGELOG/ROADMAP blocks are applied only
through `apply_registration.py`; no A/B/C/E/F/G/H/I file is edited.

## T5 — Run-loop pump composition (quote)

Final `src/cf/cf_runloop_dispatch.c`:

```c
int mb_appkit_runloop_pump(int wait_ms) {
    int items = 0;
    /* Drain anything Xlib already buffered (e.g. ConfigureNotify consumed
     * during a synchronous X call) before waiting on the connection fd. */
    if (mb_x11_is_open()) mb_x11_pump();
    /* Drain the main dispatch queue before and after the CFRunLoop turn. */
    items += mb_dispatch_main_queue_pump();
    CFTimeInterval seconds;
    if (wait_ms < 0)
        seconds = 0.02; /* bounded poll: lets main-queue/fd/timer work run */
    else
        seconds = (CFTimeInterval)wait_ms / 1000.0;
    if (seconds > 10.0) seconds = 10.0;
    /* CFRunLoop timers (NSTimer when H Wave 3 merges), fd sources
     * (including the X11 connection fd) and the self-pipe are serviced here. */
    (void)CFRunLoopRunInMode(kCFRunLoopDefaultMode, seconds, 0);
    if (mb_x11_is_open()) mb_x11_pump();
    items += mb_dispatch_main_queue_pump();
    return items;
}
```

`NSApplication_run` loops `mb_appkit_runloop_pump(-1)` while terminating
is unset; the X11 fd source (registered by NSApplication_run), CFRunLoop
timers (H's NSTimer uses CFRunLoopTimer), dispatch main-queue items and
WM events delivered over the X11 fd share that one main-thread loop.  T5
verifies inside SampleApp/WM run: a dispatch main-queue block, an NSTimer
callback, an X11/WM resize or delete event, and a CFRunLoop source all
run once without starvation or duplicate delivery; the pump's return
count and traces are quoted in the validation report.  No worker thread
is created.

## Ownership and verification plan

- Only D-owned files (`src/appkit/*`, `src/cf/*`, `src/app_bundle.c`,
  `src/mb_appkit.h`, `src/mb_cf.h`, `src/mb_app_bundle.h`,
  `src/objc_headers/*`, `tests/programs/agent-d/*`) and the idempotent
  `tests/programs/agent-d/apply_registration.py` are edited; shared files
  only through that script; PR #7 untouched.
- Baseline main `4bae21b`: 421 passed / 159 comparisons / 0 failed /
  0 skipped.  Branch gate: >=421+N checks / >=159+M comparisons; report
  N_D/M_D and idempotent registration on main 4bae21b.
- Keep TestApp/ObjCApp/Wave 3 tests green; no test weakening; no nib
  claims beyond H's keyed-archive contract.

## Signoff

- DD4.1: (a) H NSPropertyListSerialization XML parse + D CFBinaryPList
  binary fallback — approved.
- DD4.2: (a) openbox under Xvfb in CI + real-WM test block; bare-Xvfb
  fallback kept — approved.
- DD4.3: SampleApp scope as listed — approved.
- DD4.4: COMPATIBILITY app-bundle XML/binary + WM CI docs — approved.

## Implementation (T2–T6)

- **T2 XML Info.plist (`src/app_bundle.c`, `src/cf/cf_bundle.c`,
  `src/mb_cf.h`, `src/mb_app_bundle.h`)**: `Contents/Info.plist` is read
  once (16 MiB bound). `bplist00` keeps the existing `CFBundleCreate` /
  `CFBinaryPList` path unchanged. Other bytes go through
  `mb_foundation_io_init()` + H's public
  `mb_h_io_plist_parse_bytes` (`__has_include("mb_foundation_io.h")`;
  explicit `XML Info.plist requires agent H NSPropertyListSerialization`
  error without H). H Foundation objects are converted recursively to a D
  CFDictionary (string, NSNumber bool/int/real, NSData, NSDate, array,
  dictionary; NSNull and unsupported objects are explicit quoted errors)
  and passed to the D-owned extension
  `mb_cf_bundle_create_with_info(allocator, URL, info)`. No H file is
  edited, no `MB_CF_IMPL` access in `app_bundle.c`, no duplicate plist
  parsing. `CFBundleExecutable`, `CFBundleIdentifier`, `CFBundleName` and
  `CFBundleShortVersionString` are validated through
  `TestAppXML.app`; other keys stay in the retained CFDictionary readable
  through `CFBundleGetValueForInfoDictionaryKey` (unsupported object
  types fail explicitly). Malformed XML, non-dictionary roots and missing
  `CFBundleExecutable` error checks are in the Wave 4 run.sh block.
- **T3 openbox real-WM CI (`apply_registration.py`, `x11_backend.c`,
  `agent-d-wm-real.m`)**: CI installs `openbox` and starts
  `openbox --sm-disable` after Xvfb `:99` (explicit warning + bare-Xvfb
  fallback if openbox is missing or fails to start). The Wave 4 block runs
  `agent-d-wm-real` under the WM (wait for reparenting, check
  WM_NAME/_NET_WM_NAME/WM_CLASS/WM_NORMAL_HINTS/WM_PROTOCOLS, resize
  300x200 ConfigureNotify + CG redraw, WM_DELETE_WINDOW close of a
  non-last window, Cmd-Q keycode 12 with Mod4/Mod1), captures
  xprop/xwininfo evidence from the managed client window, runs a separate
  bare-Xvfb display for bare SampleApp checks, and reports an explicit
  `SKIP` when openbox/WM is unavailable. New `mb_x11_test_wm_present` is
  a host Xlib hook; `agent-d-wm` uses it so existing Wave 3 tests take the
  real-WM attribution path when a WM is present.
- **T4 SampleApp (`SampleApp.m`, `build-sample-app.sh`)**:
  `SampleApp.app` (Cmd-Q) and `SampleAppClose.app` (close-button) share
  the same ARM64 ObjC executable, differing by `MBSampleExitMode` in the
  binary Info.plist. Each has two windows (`SampleMain`/`SampleOther`),
  an in-app NSMenu with a target/action item dispatched through
  `NSMenu_performActionForItemAtIndex`, an NSButton target/action, an
  editable NSTextField with `controlTextDidChange:`, an NSAlert runModal,
  an NSTimer, a dispatch main-queue block, a CFRunLoop source probe, an
  X11 resize redraw, and Cmd-Q or close-button termination. Output is
  deterministic (synchronous markers + async summary + OK/FAIL), tested
  interp+JIT under both openbox and bare Xvfb with
  `MB_APPKIT_AUTOTERMINATE_MS=3000` and `timeout 10`.
- **T5 run-loop composition (`src/cf/cf_runloop_dispatch.c`,
  `src/cf/cf_runloop.c`, `app_bundle.c`)**: `mb_appkit_runloop_pump`
  drains E's main queue, drains Xlib-buffered X11 events, runs one
  bounded CFRunLoop turn (H NSTimer timers, CFRunLoop source probe,
  X11 fd source) and drains the main queue again on the main thread; no
  worker thread is created. The app loader now shares the E dispatch and
  H foundation I/O link contexts with AppKit so timer/dispatch guest
  callbacks re-enter the ARM64 engine. SampleApp's finish timer checks
  each mechanism ran exactly once (no duplicates/starvation) before
  requesting termination.
- **T6 registration/docs (`apply_registration.py`)**: Wave 4 run.sh
  blocks are gated on the SampleApp fixture being built (so the legacy
  fresh-tree job without a SampleApp build stays at its 421/159 gate
  while the Wave 4 CI tree runs 439/165). CI patches add openbox,
  `build-sample-app.sh` build steps, ShellCheck/Shell/Python syntax
  entries, and 439/165 gates. ARCHITECTURE/COMPATIBILITY/CHANGELOG/
  ROADMAP Wave 4 blocks are marker-checked; COMPATIBILITY app-bundle
  rows are updated from binary-only to XML+binary. No A/B/C/E/F/G/H/I/J
  file is edited on the branch; shared files are changed only by the
  idempotent registration script.

## Validation

- **D-applied main `4bae21b` scratch**: `apply_registration.py --check`
  lists the Wave 4 patches; apply; second `--check` prints no
  `would patch`; second apply prints no `patched`. Registered tree:
  **Passed: 439  Failed: 0  Skipped: 0**, **165 PASS JIT differential
  lines** (baseline 421/159; N_D = 18, M_D = 6).
- **Raw branch**: `tests/run.sh` on the branch without registered shared
  files: **Passed: 421  Failed: 0  Skipped: 0**, **159 PASS JIT
  differential lines** (shared files untouched on the branch).
- **Fresh-tree base `054dec2` simulation**: applying A/C/B/D/F/H
  registrations on the pinned base + Wave 4 build steps yields
  **Passed: 439  Failed: 0  Skipped: 0**, **165 JIT differential lines**;
  with `SampleApp.app` removed (legacy fresh-tree without the build step),
  Wave 4 blocks are inactive and the same tree yields **Passed: 421
  Failed: 0  Skipped: 0**, **159 JIT differential lines**.
- **Warnings-as-errors**: gcc and clang builds with
  `-std=gnu11 -O2 -g -Wall -Wextra -Werror -Wno-unused-parameter` pass;
  ShellCheck on branch/D scripts and Python syntax pass; `MB-STUB` grep
  in `src` and `tests/programs/agent-d` is 0.
- **CI/fresh-tree quotes and PR checks** (job `159884168900`):
  ```
  Passed: 439  Failed: 0  Skipped: 0
  PASS: agent-d Wave 4 XML Info.plist fixture starts with <?xml
  PASS: AppKit TestAppXML reads XML Info.plist metadata and shows Hello (interp)
  PASS: JIT differential TestAppXML.app == interpreter
  PASS: XML Info.plist malformed XML fails with quoted error (rc=126)
  PASS: XML Info.plist non-dictionary root rejected
  PASS: XML Info.plist missing CFBundleExecutable rejected
  bundle id=dev.macbridge.testapp.xml
  bundle name=TestAppXML
  bundle short=1.1
  bundle exec=TestApp
  ```
  Real-WM evidence captured by the managed `WMReal` client window:
  ```
  _NET_SUPPORTING_WM_CHECK(WINDOW): window id # 0x20011f
  WM_NAME(STRING) = "WMReal"
  _NET_WM_NAME(UTF8_STRING) = "WMReal"
  WM_CLASS(STRING) = "MacBridge", "NSWindow"
  WM_NORMAL_HINTS(WM_SIZE_HINTS):
          program specified minimum size: 1 by 1
          program specified base size: 1 by 1
  WM_PROTOCOLS(ATOM): protocols  WM_DELETE_WINDOW
  ```
  SampleApp deterministic trace:
  ```
  mb-appkit: menu 7 action index=0 title="Choose" selector="menuChosen:"
  mb-appkit: button 9 click title="Click" enabled=1
  mb-appkit: text 10 "Sample edit"
  mb-appkit: window 1 mapped title=SampleMain
  mb-appkit: window 3 mapped title=SampleOther
  mb-appkit: alert 11 runModal message="Sample Alert" informative="Sample informative text" buttons=1
  sample sync menu=1 button=1 field=1 alert=1
  sample async menu=1 button=1 field=1 alert=1 dispatch=1 timer=1 source=1 resize=1
  mb-appkit: terminate source=cmd-q
  sample summary windows=2 menu=1 button=1 field=1 alert=1 dispatch=1 timer=1 source=1 resize=1 mode=cmd-q
  OK agent-d-sample
  ```
  The fresh-tree simulation yields `Passed: 439  Failed: 0  Skipped: 0`
  and the legacy tree without SampleApp yields `Passed: 421  Failed: 0
  Skipped: 0` with explicit `SampleApp.app not built; block inactive`
  attribution.  Without openbox (openbox hidden, bare Xvfb `:99`) the
  registered tree yields **Passed: 431  Failed: 0  Skipped: 3** and
  **162 JIT differential lines** with explicit
  `SKIP: agent-d Wave 4 real WM tests (openbox unavailable or WM not
  running; bare-Xvfb fallback)` while both bare-Xvfb SampleApp variants
  pass (job `159893533449`).  `MB-STUB` grep in `src` and
  `tests/programs/agent-d` produced no output (0 matches).  PR opened
  against main `4bae21b`; the temporary validation workflow is removed
  from the final branch head so the PR keeps the standard shared checks.
