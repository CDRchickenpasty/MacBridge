# Agent H — Foundation I/O and serialization breadth

Date: 2026-12-20. Branch: `feat/agent-h-foundation-io`, created off
`main` **045fc0d** (the fresh main merge of agent registration; local
branch `feat/agent-b-objc-loader` was left untouched). Status of this
report: **T1-T3 complete; T4-T8 not started**, blocked on owner signoff
of DH-E1..DH-E6 (hard stop). No existing Foundation or CF file was
edited; registration requests are in `tests/programs/agent-h/apply_registration.py`
and summarized below.

Rule followed throughout: **new files only**; no edit to
`src/foundation/*` (agent C), `src/cf/*`, `src/appkit/*`, `src/objc_*.c`,
`src/mb_foundation.h`, `src/mb_cf.h`, `src/mb_objc.h`, `src/mb_appkit.h`,
`src/mb_app_bundle.h`, or any shared file directly. Shared edits are
delivered only by the registration script after owner signoff.

---

## 1. DH-E1..DH-E6 scope decisions (owner signoff requested)

### DH-E1 — Property list format (recommendation: (a))

**Proposed: (a) own XML plist parser/emitter + binary plist parse through
agent D's `CFBinaryPListCreate` (bplist00) with our own binary emitter.**

- `+propertyListWithData:options:format:error:` auto-detects the format:
  `<?xml` / `<plist` → our XML parser; `bplist00` → call D's
  `CFBinaryPListCreate(NULL, bytes, length)` and convert the returned CF
  graph to Foundation objects; `format` out-parameter is set to 100 or
  200. Anything else is an error (never a silent empty plist).
- Binary **emission** uses our own bplist00 writer because D's
  `CFBinaryPList` is parse-only (`mb_cf.h` declares no binary emitter):
  bool, int (8-byte two's complement so negative values round-trip), real
  (Float64), date (CFAbsoluteTime, 8 bytes), data, ASCII/UTF-16BE strings,
  arrays and dictionaries. We parse our own output through D's parser in
  tests, which proves the writer is format-compatible.
- XML parser/emitter support `<dict>`, `<key>`, `<array>`, `<string>`,
  `<integer>`, `<real>`, `<true/>`, `<false/>`, `<data>` (base64),
  `<date>` (UTC ISO-8601, no fractional seconds), comments, XML
  declaration and the plist DOCTYPE. Unsupported tags/entities are
  explicit errors; no external entity expansion.
- **Known C-API gap to report:** `mb_cf.h` has no public dictionary
  enumeration (`CFDictionaryGetKeysAndValues`) and no public bundle-path
  getter. Binary conversion therefore needs the `__CFDictionary`
  keys/values/count arrays declared in `mb_cf.h`'s `MB_CF_IMPL` section.
  The dependency is isolated to one accessor in `ns_plist.c` (define
  `MB_CF_IMPL` before including `../mb_cf.h`, read `keys`/`values`/`count`;
  no D internal functions are called). Request to D/coordinator: add
  public `CFDictionaryGetKeysAndValues` later and replace the accessor.
  `NSBundle` avoids `struct __CFBundle` by deriving its path from the
  launch command line / `MB_BUNDLE_PATH` (see DH-E3).
- Rationale: matches Apple's layering (binary Info.plist/bplist via D),
  avoids a second full bplist parser, and keeps XML self-contained.
- Trade-off: binary parse inherits D parser limits (bplist null is
  rejected by D, sets come back as arrays, UID becomes a number). XML
  has no `<null>`. Format options (`NSPropertyListMutableContainers*`)
  are outside this ticket.

### DH-E2 — JSON (recommendation: own minimal parser/emitter)

**Proposed: own strict JSON parser/emitter for strings, numbers, bool,
null, arrays and dictionaries; no options or streaming.**

- Parse `+JSONObjectWithData:options:error:`: UTF-8 JSON object graph;
  strings decode `\" \\ \/ \b \f \n \r \t \uXXXX` including surrogate
  pairs and reject unescaped control characters; numbers parse integers
  to `long long` when exact and doubles otherwise, rejecting overflow and
  non-finite values; `true`/`false` become `NSNumber`; `null` becomes the
  `NSNull` singleton (a supporting class not present in agent C's
  Foundation); objects require string keys; trailing data, depth beyond
  256 and malformed input are errors. Top-level arrays and dictionaries
  are accepted (and fragments too, documented).
- Emit `+dataWithJSONObject:options:error:`: accepts `NSArray`,
  `NSDictionary` (string keys), `NSString`, `NSNumber` (bool encoded
  with its `objCType`; NaN/Inf rejected), `NSNull`; escapes control
  characters/quotes/backslash; UTF-8 output; rejects cycles and depth
  beyond 256.
- `NSJSONReading*`/`NSJSONWriting*` option bits are **not** honoured in
  this ticket; options must be 0 (nonzero is an explicit error), so
  there is no silent partial option behaviour. `+isValidJSONObject:` is
  included and uses the same validation walk.
- Rationale: 150-250 lines, no dependency and no streaming contract;
  round-trip tests are deterministic.

### DH-E3 — NSBundle (recommendation: minimal, no nib loading)

**Proposed: `+mainBundle`, `-bundlePath`, `-pathForResource:ofType:` only.**

- `+mainBundle` returns a singleton NSBundle object. `bundlePath` is
  resolved in this order:
  1. `MB_BUNDLE_PATH` environment override when set (documented test
     hook; does not require an actual bundle);
  2. the launch command line (`/proc/self/cmdline`, skipping loader flags
     and `--`): an `.app` argument (checked with agent D's public
     `mb_app_bundle_is_app`) is the bundle path; otherwise the directory
     of the guest executable argument (dirname rule, no executable
     access needed if the directory exists);
  3. if no candidate exists, `nil` from `bundlePath` and
     `pathForResource:ofType:` returns nil (never a fake empty path).
- `pathForResource:ofType:` searches, in order,
  `<bundlePath>/Contents/Resources/<name>.<type>`,
  `<bundlePath>/Resources/<name>.<type>` and `<bundlePath>/<name>.<type>`
  (with `<name>` alone when `ofType` is nil/empty). Returns the first
  existing path as an autoreleased string; no nib loading, no `.lproj`
  localisation, no `bundleIdentifier`/`infoDictionary` claims.
- Uses D's public `mb_app_bundle_is_app`/`mb_app_bundle.h` information
  where applicable; `CFBundleGetMainBundle` is not required for path
  resolution. Rationale: works for both `mb-loader <binary>` and
  `mb-loader <App.app>` launches without touching D-owned files.

### DH-E4 — NSRegularExpression (recommendation: POSIX wrapper)

**Proposed: POSIX `regcomp`/`regexec` wrapper; no ICU, no named groups.**

- `+regularExpressionWithPattern:options:error:` maps options:
  `0` → `REG_EXTENDED`; `NSRegularExpressionCaseInsensitive` (1) →
  `REG_EXTENDED | REG_ICASE`. Any other regex option bit is an explicit
  error (nil + NSError), so unsupported ICU features are never silently
  claimed.
- `-numberOfMatchesInString:options:range:` returns the number of
  non-overlapping matches inside the requested NSRange; the range is
  passed on ARM64 in x4/x5 and validated (out-of-range returns 0).
  Matching options are accepted only when 0; empty matches advance by
  one byte to avoid loops. No `NSTextCheckingResult`, no capture groups,
  no replacement API, no ICU/Unicode property classes; POSIX byte
  semantics in the C locale are documented.
- The compiled `regex_t` is created and `regfree`d within each call;
  the object stores only its pattern bytes in the guest arena. This
  avoids a leak because agent C's `mb_objc_object_cleanup` has no hook
  for new host classes (see T1).

### DH-E5 — ObjC @interface headers (recommendation: do not edit D's headers)

**Proposed: do not edit `src/objc_headers/*` (agent D); provide C header
`src/mb_foundation_io.h` and `tests/programs/agent-h/foundation_io_test.h`.**

- Class registration is done in new `.c` files via the host-class
  runtime path available on main (`mb_objc_host_class_create` /
  `mb_objc_host_add_methods`, declared in `src/objc_internal.h`); no
  public `class_addMethod` exists on main. Guest symbol imports
  `_OBJC_CLASS_$_<name>` / `_OBJC_METACLASS_$_<name>` are resolved by
  our `mb_foundation_io_lookup_symbol` wired into `src/shims.c` by the
  registration request, and `mb_shims_init()` calls
  `mb_foundation_io_init()` so NSData's added methods exist before any
  guest instruction runs.
- Submit a registration request to coordinator/D to add Objective-C
  headers for these classes to `src/objc_headers/` after merge. Tests
  use the C-level class/method surface and their own ObjC declarations
  (`foundation_io_test.h`) rather than Apple SDK headers, matching
  agent C's test approach.
- Rationale: avoids touching D's in-flight headers and keeps the branch
  mergeable with D-E; no headers are silently edited.

### DH-E6 — NSUserDefaults storage (recommendation: memory + plist file)

**Proposed: in-memory storage plus a persistent plist under
`MB_USERDEFAULTS_DIR` (or a temp directory), documented.**

- `+standardUserDefaults` is a singleton; values live in an
  `NSMutableDictionary`. `setObject:forKey:` retains the object,
  `removeObjectForKey:` removes it, `registerDefaults:` stores a
  separate defaults dictionary consulted when no value is present.
- File location: `MB_USERDEFAULTS_DIR` when set and non-empty, else
  `TMPDIR` when set, else `/tmp`; file `<dir>/NSUserDefaults.plist`.
  The file is a property list written atomically by
  `NSPropertyListSerialization` (XML format) in `-synchronize` (returns
  YES/NO). The file is loaded lazily on first use if present; an
  unreadable/malformed file starts an empty store (documented, no
  silent partial read). Values should be plist types for persistence;
  non-plist objects remain in memory and make `-synchronize` fail with
  NO (explicit, not a silent drop). No `NSUserDefaults` command-line
  argument domain, no suite/domain argument, no notification centre.
- Tests set `MB_USERDEFAULTS_DIR` to a per-run temp directory and check
  both memory fallback and the emitted plist file.

---

## 2. T3 export manifest

Public header `src/mb_foundation_io.h` (published with this branch;
not installed as a system header):

### 2.1 Classes registered at runtime (host classes, superclass `NSObject`)

| Class | Instance size | Class symbols (Mach-O, clang) | Notes |
|---|---:|---|---|
| `NSFileManager` | 8 | `_OBJC_CLASS_$_NSFileManager`, `_OBJC_METACLASS_$_NSFileManager` | singleton `+defaultManager` |
| `NSURL` | 16 | `_OBJC_CLASS_$_NSURL`, `_OBJC_METACLASS_$_NSURL` | file URLs only |
| `NSPropertyListSerialization` | 8 | `_OBJC_CLASS_$_NSPropertyListSerialization`, `_OBJC_METACLASS_$_NSPropertyListSerialization` | class methods only |
| `NSJSONSerialization` | 8 | `_OBJC_CLASS_$_NSJSONSerialization`, `_OBJC_METACLASS_$_NSJSONSerialization` | class methods only |
| `NSUserDefaults` | 24 | `_OBJC_CLASS_$_NSUserDefaults`, `_OBJC_METACLASS_$_NSUserDefaults` | singleton + persistence |
| `NSBundle` | 8 | `_OBJC_CLASS_$_NSBundle`, `_OBJC_METACLASS_$_NSBundle` | path-derived main bundle |
| `NSDate` | 16 | `_OBJC_CLASS_$_NSDate`, `_OBJC_METACLASS_$_NSDate` | UTC format/parse |
| `NSRegularExpression` | 16 | `_OBJC_CLASS_$_NSRegularExpression`, `_OBJC_METACLASS_$_NSRegularExpression` | POSIX wrapper |
| `NSNull` (supporting class for DH-E2) | 8 | `_OBJC_CLASS_$_NSNull`, `_OBJC_METACLASS_$_NSNull` | singleton, JSON null |

Existing class extended (no new class symbol):
`NSData` gets `+dataWithContentsOfFile:` and `-writeToFile:atomically:`
through `mb_objc_host_add_methods(mb_foundation_nsdata_class(), ...)`
after agent C's `mb_foundation_init()`.

### 2.2 Public C symbols in `mb_foundation_io.h`

Class accessors (host-side wrappers, also usable by tests):

- `NSFileManager_class`, `NSURL_class`, `NSPropertyListSerialization_class`,
  `NSJSONSerialization_class`, `NSUserDefaults_class`, `NSBundle_class`,
  `NSDate_class`, `NSRegularExpression_class`, `NSNull_class`

Lifecycle/lookup:

- `mb_foundation_io_init` — idempotent registration of all classes and
  the NSData additions; safe before/after `mb_objc_bootstrap`.
- `mb_foundation_io_class_named(const char *name)` — our class lookup
  only (does not shadow agent C's `mb_foundation_class_named`).
- `mb_foundation_io_lookup_symbol(const char *name)` — resolves our
  `_OBJC_CLASS_$_` / `_OBJC_METACLASS_$_` Mach-O names and the C helper
  symbols below; returns NULL for everything else so existing shims
  are unchanged. Registration request wires it into `mb_shim_lookup`
  and calls `mb_foundation_io_init` from `mb_shims_init`.

C helper API for tests/wrappers (pure C, no ObjC objects required):

- `mb_fio_file_exists(path)`
- `mb_fio_create_directory(path, with_intermediates, err, errlen)`
- `mb_fio_remove_item(path, err, errlen)`
- `mb_fio_read_file(path, &bytes, &len, err, errlen)` (caller frees bytes)
- `mb_fio_write_file(path, bytes, len, atomically, err, errlen)`
- `mb_fio_list_directory(path, &names, &count, err, errlen)` +
  `mb_fio_free_list(names, count)`
- `mb_fio_date_now()`, `mb_fio_format_date_utc(epoch, buf, cap)`,
  `mb_fio_parse_date_iso8601(text, &epoch)`
- `mb_fio_regex_count(pattern, regex_options, subject, subject_len,
  range_location, range_length, matching_options, err, errlen)`

Mach-O C helper import names exposed by our lookup use the leading
underscore form clang emits (`_mb_fio_file_exists`, etc.). All helpers
take at most six integer/pointer arguments (the guest shim-call limit).

### 2.3 Selectors and type encodings (host IMPs)

Encodings use the same conventions as agent C's Foundation (`BOOL` as
`c`, self at 0, `_cmd` at 8; total argument-frame sizes follow the
existing tables). All IMPs take `self, sel, a2..a5` (at most 4 user
arguments beyond self/sel); `double` arguments arrive in the FP snapshot
because the guest stub stores d0-d7 there; `double` returns use
`MB_IMP_HOST_DOUBLE` derived from the `d` return type.

| Class | Selector | Encoding | IMP notes |
|---|---|---|---|
| NSFileManager | `+defaultManager` | `@16@0:8` | singleton |
| NSFileManager | `-fileExistsAtPath:` | `c24@0:8@16` | `stat`; dirs count as existing |
| NSFileManager | `-createDirectoryAtPath:withIntermediateDirectories:attributes:error:` | `c48@0:8@16c24@32^@40` | recursive when intermediate=YES |
| NSFileManager | `-createDirectoryAtPath:attributes:` | `c32@0:8@16@24` | legacy non-recursive form |
| NSFileManager | `-removeItemAtPath:error:` | `c32@0:8@16^@24` | recursive removal, no symlink follow |
| NSFileManager | `-contentsOfDirectoryAtPath:error:` | `@32@0:8@16^@24` | sorted NSString array |
| NSURL | `+fileURLWithPath:` | `@24@0:8@16` | copies path to guest arena |
| NSURL | `+fileURLWithPath:isDirectory:` | `@32@0:8@16c24` | isDirectory stored/ignored; documented |
| NSURL | `-path` | `@16@0:8` | autoreleased NSString |
| NSURL | `-isFileURL` | `c16@0:8` | always 1 for this class |
| NSData | `+dataWithContentsOfFile:` | `@24@0:8@16` | reads whole file |
| NSData | `-writeToFile:atomically:` | `c32@0:8@16c24` | temp+rename when atomic |
| NSPropertyListSerialization | `+propertyListWithData:options:format:error:` | `@48@0:8@16Q24^Q32^@40` | XML/bplist detect |
| NSPropertyListSerialization | `+dataWithPropertyList:format:options:error:` | `@48@0:8@16Q24Q32^@40` | XML/bplist emit |
| NSPropertyListSerialization | `+propertyList:isValidForFormat:` | `c32@0:8@16Q24` | structural check |
| NSJSONSerialization | `+JSONObjectWithData:options:error:` | `@40@0:8@16Q24^@32` | strict JSON parse |
| NSJSONSerialization | `+dataWithJSONObject:options:error:` | `@40@0:8@16Q24^@32` | strict JSON emit |
| NSJSONSerialization | `+isValidJSONObject:` | `c24@0:8@16` | same validation walk |
| NSUserDefaults | `+standardUserDefaults` | `@16@0:8` | singleton |
| NSUserDefaults | `-objectForKey:` | `@24@0:8@16` | in-memory/registered |
| NSUserDefaults | `-setObject:forKey:` | `v32@0:8@16@24` | retains key/value |
| NSUserDefaults | `-removeObjectForKey:` | `v24@0:8@16` | exposes registered fallback |
| NSUserDefaults | `-stringForKey:` | `@24@0:8@16` | nil for non-NSString |
| NSUserDefaults | `-integerForKey:` | `q24@0:8@16` | NSNumber/NSString parse |
| NSUserDefaults | `-boolForKey:` | `c24@0:8@16` | NSNumber/NSString parse |
| NSUserDefaults | `-doubleForKey:` | `d24@0:8@16` | NSNumber/NSString parse |
| NSUserDefaults | `-registerDefaults:` | `v24@0:8@16` | copied dictionary |
| NSUserDefaults | `-synchronize` | `c16@0:8` | atomic XML plist write |
| NSBundle | `+mainBundle` | `@16@0:8` | singleton |
| NSBundle | `-bundlePath` | `@16@0:8` | env/cmdline derived, nil if none |
| NSBundle | `-pathForResource:ofType:` | `@32@0:8@16@24` | searches 3 locations |
| NSDate | `+date` | `@16@0:8` | current epoch seconds |
| NSDate | `+dateWithTimeIntervalSince1970:` | `@24@0:8d16` | reads FP snapshot d[0] |
| NSDate | `-timeIntervalSince1970` | `d16@0:8` | double bits in x0 |
| NSDate | `-description` | `@16@0:8` | `YYYY-MM-DD HH:MM:SS +0000` UTC |
| NSDate | `-isEqual:` | `c24@0:8@16` | exact double equality |
| NSRegularExpression | `+regularExpressionWithPattern:options:error:` | `@40@0:8@16Q24^@32` | validates via regcomp |
| NSRegularExpression | `-numberOfMatchesInString:options:range:` | `Q48@0:8@16Q24{_NSRange=QQ}32` | NSRange in x4/x5 |
| NSNull | `+null` | `@16@0:8` | singleton |
| NSNull | `-description` | `@16@0:8` | `"<null>"` |
| NSNull | `-isEqual:` | `c24@0:8@16` | either NSNull |

ABI notes: host IMPs are called through the ARM64 guest stub and
`mb_objc_shim_call` with only x0..x5; no method above has more than four
user arguments. `NSRange` is two 64-bit integers passed in x4/x5 on
AAPCS64. Guest-visible bytes (NSString UTF-8, NSData bytes, URL/bundle/
regex path/pattern storage) are allocated from `mb_objc_guest_alloc` so
the interpreter's `mem_ok` accepts guest direct loads; immutable object
state lives in the guest arena and does not need a per-class cleanup
hook (agent C's `mb_objc_object_cleanup` is not edited). Singletons live
for process lifetime.

Registration requests (no shared file edited here):
1. `src/shims.c`: include `mb_foundation_io.h`; in `mb_shim_lookup`
   call `mb_foundation_io_lookup_symbol(name)` before the final NULL
   return (after existing libSystem/CF/AppKit/stdout/environ checks);
   in `mb_shims_init` call `mb_foundation_io_init()` after stdin setup.
2. `tests/run.sh`: add the agent H hook block (like agent C's) before
   the compiled ARM64 programs comment; it reads `RESULT` lines emitted
   by `tests/programs/agent-h/run-agent-h.sh` and turns each passing
   test into one PASS check plus one `JIT differential` PASS.
3. `tests/programs.manifest`: no new guest program is built by
   `build-clang-programs.sh` because the agent H tests are ObjC `.m`
   files with the agent C `objc_msgSend` stub; add only a comment
   documenting the separate runner (script does this idempotently).
4. `Makefile`: no manual source edit is needed — `SRCS` already has
   `$(wildcard src/foundation/*.c)` and `HDRS` has `$(wildcard
   src/mb_*.h)`; the script verifies both wildcards and adds nothing
   duplicate.
5. Docs: `ARCHITECTURE.md`, `COMPATIBILITY.md`, `CHANGELOG.md` blocks
   (and a short ROADMAP milestone 5 note) in the registration script.
6. Coordinator/D request: add Objective-C headers for these classes to
   `src/objc_headers/` and consider a public `CFDictionaryGetKeysAndValues`
   and `CFBundleCopyBundleURL` so the isolated `MB_CF_IMPL` accessor can
   be removed later.

---

## 3. T1 inventory — APIs available on main 045fc0d

### 3.1 ObjC runtime APIs

Available **public** (from `src/mb_objc.h`):

- Class lookup: `objc_getClass`, `objc_lookUpClass`, `objc_getMetaClass`,
  `mb_objc_get_class`, `object_getClass`, `object_getClassName`,
  `class_getSuperclass`, `class_getName`, `class_getInstanceSize`.
- Class pair: `objc_allocateClassPair(super, name, extra)`,
  `objc_registerClassPair(cls)`, `class_createInstance`, `objc_alloc`,
  `objc_alloc_init`, `objc_allocWithZone`.
- Method introspection: `class_getInstanceMethod`,
  `class_getClassMethod`, `class_getMethodImplementation`,
  `method_getImplementation`, `method_getName`, `method_getTypeEncoding`,
  `class_respondsToSelector`, `object_respondsToSelector`.
- Selectors: `sel_registerName`, `sel_getUid`, `sel_getName`, `sel_isEqual`.
- ARC/weak/autorelease: `objc_retain`, `objc_release`,
  `objc_autorelease`, `objc_autoreleaseReturnValue`,
  `objc_retainAutoreleasedReturnValue`, `objc_storeStrong`,
  `objc_retainAutorelease`, `objc_retainBlock`,
  `objc_unsafeClaimAutoreleasedReturnValue`, `objc_initWeak`,
  `objc_destroyWeak`, `objc_loadWeakRetained`, `objc_storeWeak`,
  `objc_autoreleasePoolPush/Pop`, `objc_autoreleasePoolPush`.

**Add-method path on main:** there is **no public `class_addMethod`**,
`class_replaceMethod`, `class_addIvar` or `method_setImplementation` in
`mb_objc.h`. The only method-add path on main is the host-class path
declared in `src/objc_internal.h` and implemented in
`objc_runtime.c`/`objc_class_register.c`:

```
mb_objc_host_class_create(name, super, instance_size, instance_methods)
  -> allocates meta/class/ro, sets MB_RO_HOST (+ MB_RO_ROOT for root),
     registers info for meta and class, calls mb_objc_host_add_methods
mb_objc_host_add_methods(cls, is_meta, methods)
  -> mb_objc_register_info(cls->isa for meta, else cls)
  -> mb_objc_info_add_method(info, name, types, imp,
                             mb_imp_kind_from_types(types), 0, 0)
```

`mb_objc_info_add_method` / `mb_objc_register_info` /
`mb_objc_lookup_method_entry` / `mb_objc_intern_sel` are also in
`objc_internal.h`; `objc_allocateClassPair` + `objc_registerClassPair`
create a host pair but still expose no public way to add methods after
allocation. Agent D-E's `src/objc_headers` / `mb_objc_class_bridge.h`
is not on main (guard with `__has_include` later if available; do not
rely on it now). Our new files include `../objc_internal.h` and use the
host-class path; this is the isolated internal dependency reported in
the manifest.

Class registration/visibility: `mb_objc_register_info` adds our classes
to the runtime registry, so `objc_getClass("NSFileManager")` works after
`mb_foundation_io_init()`. Guest link-time resolution of
`_OBJC_CLASS_$_NSFileManager` goes through `ctx.lookup_shim`:
`main.c:lookup_shim` → `mb_shim_lookup(name)` → `mb_objc_lookup_symbol(name)`
→ `mb_foundation_class_named` (only agent C's classes). We therefore
add our own lookup hook in `mb_shim_lookup` (registration request); it
calls `mb_foundation_io_init()` and returns our class/metaclass addresses
before falling through to C's lookup.

### 3.2 Existing Foundation surface from agent C (usable unchanged)

- `NSObject` root: `alloc`, `new`, `retain`, `release`, `autorelease`,
  `isEqual:`, `description`, `class`, `superclass`, `isKindOfClass:`,
  `isMemberOfClass:`, `respondsToSelector:`.
- `NSString`: `+string`, `+stringWithUTF8String:`, `+stringWithString:`,
  `+stringWithFormat:` (integer/pointer registers and guest-stack
  varargs; `%@ %s %d %f` supported), `-length`, `-UTF8String`,
  `-isEqualToString:`, `-description`, `-stringByAppendingString:`.
  C helpers `mb_nsstring_from_cstr`, `mb_nsstring_from_bytes`,
  `mb_nsstring_new_owned`, `mb_nsstring_cstr`, `mb_nsstring_is_obj`.
- `NSArray` / `NSMutableArray` / constant array: count, objectAtIndex,
  containsObject, array/arrayWithObject(s), addObject, removeLastObject.
- `NSDictionary` / `NSMutableDictionary` / constant dictionary: count,
  objectForKey, dictionary/dictionaryWithObjectsAndKeys, setObject:forKey,
  removeObjectForKey.
- `NSNumber` + constant number classes: int/long/long long/unsigned/
  bool/float/double values, `getValue:`, `objCType`, `stringValue`,
  `description`, equality. C helpers `mb_nsnumber_double_value`,
  `mb_nsnumber_object_equal`, `mb_nsnumber_is_obj`.
- `NSData`: `+dataWithBytes:length:`, `-length`, `-bytes`, `isEqual:`,
  `description`. C helpers `mb_nsdata_is_obj`, `mb_nsdata_cleanup`.
- `NSException`/`NSError`: `exceptionWithName:reason:userInfo:`,
  `errorWithDomain:code:userInfo:`, domain/code/userInfo; C helpers
  `mb_nsexception_is_obj`, `mb_nsexception_cleanup`.
- `NSThread`/`NSRunLoop`: singletons and no-op run modes (not extended
  here).
- Cleanup dispatch: `foundation_init.c:mb_objc_object_cleanup` recognizes
  only agent C's classes via `mb_ns*_is_obj`; there is no generic
  cleanup hook for new host classes. Our immutable fields live in the
  guest arena / process lifetime and need no cleanup; regex compilation
  is per-call; see DH-E4.
- Guest arena: `mb_objc_guest_alloc(size)` returns zeroed memory at the
  guest stack bottom; required for any pointer guest code can read
  directly (`UTF8String`, `bytes`, URL/bundle paths). Object allocations
  and guest-visible buffers must use it, not host malloc alone.

### 3.3 agent D CoreFoundation surface on main

Public (`src/mb_cf.h`): `CFBinaryPListCreate` (returns `CFTypeRef` root,
`NULL` + `mb_cf_last_error()`), `CFPropertyListCreateWithData`,
`CFStringCreateWithCString/WithBytes/WithCopy`, `CFStringGetLength`,
`CFStringGetCString`, `CFStringGetCStringPtr`, `CFStringCompare`,
`CFStringGetTypeID`; `CFArrayCreate/Copy`, count, valueAtIndex;
`CFDictionaryCreate/Copy`, count, getValue, getValueIfPresent,
containsKey; `CFNumberCreate/GetValue/GetType`; `CFBooleanGetValue`;
`CFDataCreate/Copy`, length, bytePtr; `CFDateCreate/GetAbsoluteTime`;
`CFBundleCreate/GetMainBundle/GetExecutableName/GetValueForInfoDictionaryKey/GetIdentifier`,
`mb_cf_bundle_set_main`; `CFURL` file path helpers; CF type IDs and
retain/release/equal.

Gaps relevant to H: no public `CFDictionaryGetKeysAndValues` (binary
parse conversion uses the `__CFDictionary` fields under `MB_CF_IMPL`,
isolated in `ns_plist.c`), no binary plist emitter (we write our own),
no `CFBundleCopyBundleURL`/bundle path getter (NSBundle uses
`/proc/self/cmdline` + `MB_BUNDLE_PATH` instead), CFString public API
returns UTF-8 with NUL termination (embedded NUL is a documented gap).
D's `CFBinaryPListCreate` parser itself supports bool/int/real/date/
data/ASCII/UTF-16BE/UTF-8 strings/array/set/dictionary/UID; null is
rejected; sets return arrays (documented inherited limits).

### 3.4 Build/test integration on main

- `Makefile` compiles `$(wildcard src/foundation/*.c)` and headers
  `$(wildcard src/mb_*.h)` into `build/mb-loader`. New files under
  `src/foundation/` and `src/mb_foundation_io.h` are picked up with no
  Makefile edit.
- `tests/run.sh` build uses `"$HERE"/src/foundation/*.c`; its test hook
  area before `# ---- compiled ARM64 Mach-O programs (Clang + LLVM
  ld64.lld)` is shared with agent C's hook (C inserts before that
  comment; our hook anchors the same comment and composes).
- `tests/programs/agent-c/run-agent-c.sh` pattern: clang
  `--target=arm64-apple-macos11`, `-O0 -fobjc-arc -fobjc-exceptions
  -fno-constant-cfstrings -fobjc-runtime=macosx-11.0 -fno-stack-protector
  -ffreestanding -fno-builtin`, `ld64.lld -e _main -undefined
  dynamic_lookup`, link `support.o` + `objc_msgsend_stub.S`; run with
  `MB_JIT=0` and `MB_JIT=1`, require identical output and marker.
  Agent H's runner reuses the agent C `objc_msgsend_stub.S` and
  `support.c` (read-only; no edits).
- Existing baseline on main 045fc0d: `Passed: 157  Failed: 0  Skipped: 0`
  (with CI's Xvfb/AppKit path; 53 JIT comparisons). New branch gate:
  at least 157+N PASS / 53+M comparisons, 0 fail, 0 skip; planned N=16
  (8 tests × 2 PASS lines) and M=8 from the agent H hook, subject to
  measured CI confirmation after implementation.

### 3.5 Missing methods/classes that T4-T6 will add

- `NSFileManager` (all four requested families), `NSURL` (file URL),
  `NSData` file methods, `NSPropertyListSerialization` XML+binary,
  `NSJSONSerialization` + `NSNull`, `NSUserDefaults` persistence,
  `NSBundle` main/resource path, `NSDate` epoch/description,
  `NSRegularExpression` POSIX match count. No nib loading, no Keychain,
  no NSURLSession/streams, no NSKeyedArchiver, no JSON/plist options or
  streaming, no mutable dates/strings, no Unicode regex classes.

---

## 4. Planned implementation files (after signoff)

| File | Planned lines (cap) | Contents |
|---|---:|---|
| `src/mb_foundation_io.h` | ~120 | public C API/class accessors/constants; private impl declarations under `MB_FOUNDATION_IO_IMPL` |
| `src/foundation/ns_file_manager.c` | ~450 | NSFileManager, NSData file ops, pure C file helpers |
| `src/foundation/ns_url.c` | ~100 | NSURL file paths |
| `src/foundation/ns_plist.c` | ~800 | XML parse/emit, bplist parse via D + bplist emit, NS<->CF conversion |
| `src/foundation/ns_json.c` | ~450 | strict JSON parse/emit, NSNull class |
| `src/foundation/ns_user_defaults.c` | ~260 | NSUserDefaults singleton + plist persistence |
| `src/foundation/ns_bundle.c` | ~150 | NSBundle main/resource path |
| `src/foundation/ns_date.c` | ~130 | NSDate UTC epoch/description/parse |
| `src/foundation/ns_regex.c` | ~170 | NSRegularExpression POSIX wrapper |
| `tests/programs/agent-h/foundation_io_test.h` | ~120 | test ObjC declarations/NSRange |
| `tests/programs/agent-h/run-agent-h.sh` | ~180 | build/run 8 ObjC tests interp+JIT, RESULT lines |
| `tests/programs/agent-h/agent-h-*.m` | 8 files | one focused test each |
| `tests/programs/agent-h/apply_registration.py` | ~250 | idempotent shared-file registration |
| `tests/programs/agent-h/DESIGN.md` | this file | proposal, inventory, manifest |
| `.github/workflows/agent-h-foundation-io.yml` | ~60 | branch-local CI for the branch only |

No shared file is edited directly; the registration script and the new
branch workflow are the only integration points. Builds are expected to
compile with `-Wall -Wextra` under both gcc and clang and to keep the
sanitizer job clean (no leaks in guest arena; host allocations freed).

---

## 5. Tests planned (T7)

Each test is compiled as an ARM64 Objective-C guest program with the
agent C stub, run through `build/mb-loader` under interpreter
(`MB_JIT=0`) and JIT (`MB_JIT=1`), required rc 0, identical output and
marker; no skips once clang/ld64.lld are present:

1. `agent-h-file-ops` — `+defaultManager` identity; create nested dirs
   with intermediates; create/read file via NSData; contents sorted;
   recursive remove; error out-param on missing paths.
2. `agent-h-plist-xml` — XML emit/parse of dict/array/string/int/bool/
   real/data; format out == 100; error on malformed XML.
3. `agent-h-plist-binary` — bplist emit (checks magic), parse through
   D's `CFBinaryPListCreate` via the Foundation API; round-trip bool/
   int/real/date/data/string/array/dict; format out == 200; truncated
   input rejected.
4. `agent-h-json` — parse strings/escapes/numbers/bool/null/arrays/
   dicts; `NSNull` singleton; invalid JSON error; emit/parse round-trip;
   trailing data rejected.
5. `agent-h-userdefaults` — singleton; set/object/string/integer/bool/
   double; remove; registered defaults; synchronize writes XML plist
   under `MB_USERDEFAULTS_DIR`; reload from file on a fresh store
   verified by parsing the file.
6. `agent-h-bundle` — `mainBundle` singleton; `bundlePath` from
   `MB_BUNDLE_PATH`; `pathForResource:ofType:` finds
   `Contents/Resources` file and bundle-dir file; nil for missing.
7. `agent-h-date` — `+date` near current epoch; epoch 0 and 1700000000
   round-trip and exact UTC descriptions; equality; ISO-8601 parse
   helper through the date/plist path.
8. `agent-h-regex` — pattern/options validation; match counts in full
   string and subrange; case-insensitive option; invalid pattern error;
   unsupported option error.

Verification plan: after T4-T6 and a green branch-local CI run, report
branch-local counts, per-test diffs, exact registration API used, and
known gaps. Until signoff, no T4-T6 code has been written.

---

## 6. Known gaps (planned/documented, never silent no-ops)

- No ICU regex (POSIX C-locale byte semantics; no named groups/captures,
  no `NSTextCheckingResult`, no replacement APIs).
- JSON/plist options and streaming not implemented; nonzero options are
  explicit errors where an error parameter exists.
- XML plist: no `<null>`, no external entities, UTC dates with seconds
  only; binary plist parse inherits D limits (no bplist null, sets as
  arrays, UID as number); binary plist emit supports Foundation types
  only.
- NSBundle: no nib/storyboard loading, no localized resources, no
  `bundleIdentifier`/`infoDictionary`; `MB_BUNDLE_PATH` is a documented
  test override; main bundle path from launch command line only.
- NSUserDefaults: no command-line domain, no suites, no notifications;
  malformed file starts empty; non-plist values fail synchronize.
- NSRegularExpression/NSRange option support is minimal; matching options
  other than 0 are ignored/return 0 (documented), regex options other
  than CaseInsensitive are explicit errors.
- No per-class cleanup hook for new host classes; all immutable storage
  is in the guest arena, singletons live to process exit, and regex
  compile/free is per call.
- Binary plist conversion relies on the isolated `MB_CF_IMPL`
  `__CFDictionary` fields until D exposes a public enumeration API;
  CFString conversion uses UTF-8 C strings (embedded NUL not preserved).

Owner signoff requested for DH-E1(a), DH-E2, DH-E3, DH-E4, DH-E5, DH-E6
above. T4-T8 remain unstarted until that signoff (hard stop).



---

# ADDENDUM — T4-T8 IMPLEMENTED (post-signoff)

Owner signoff received on DH-E1(a), DH-E2, DH-E3, DH-E4, DH-E5 and DH-E6
("Approved all recommendations as stated, proceed with T4-T8"). Implementation
is complete on branch `feat/agent-h-foundation-io` (commits `3731210`,
`b6c483d`, `b87f7bb`, plus this documentation update). No existing Foundation
or CF file is edited on the branch; shared edits are applied only by
`tests/programs/agent-h/apply_registration.py` in the branch-local workflow.

## Actual implementation files (new files only)

| File | Lines (approx.) | Contents |
|---|---:|---|
| `src/mb_foundation_io.h` | 295 | public class accessors, lookup/init hooks, constants, C helper API, internal declarations under `MB_FOUNDATION_IO_IMPL` |
| `src/foundation/ns_file_manager.c` | 1044 | shared runtime/UTF-8/error helpers, NSFileManager, NSData file operations, top-level init and Mach-O lookup resolver |
| `src/foundation/ns_url.c` | 102 | NSURL file URLs (`fileURLWithPath:*`, `path`, `isFileURL`) |
| `src/foundation/ns_plist.c` | 1809 | XML plist parser/emitter, bplist00 parse via D's `CFBinaryPListCreate`, bplist00 emitter, CF→NS conversion |
| `src/foundation/ns_json.c` | 861 | strict JSON parser/emitter and NSNull singleton class |
| `src/foundation/ns_user_defaults.c` | 282 | NSUserDefaults singleton, registered defaults and XML plist persistence |
| `src/foundation/ns_bundle.c` | 204 | NSBundle mainBundle/bundlePath/pathForResource:ofType: |
| `src/foundation/ns_date.c` | 224 | NSDate epoch/description/equality plus UTC helpers |
| `src/foundation/ns_regex.c` | 213 | NSRegularExpression POSIX regcomp/regexec wrapper |
| `tests/programs/agent-h/foundation_io_test.h` | 144 | test ObjC declarations, constants and NSRange |
| `tests/programs/agent-h/run-agent-h.sh` | 134 | builds/runs 8 ObjC guest tests in interpreter and JIT, emits RESULT lines |
| `tests/programs/agent-h/agent-h-*.m` | 8 files (~650 total) | one focused test each |
| `tests/programs/agent-h/apply_registration.py` | ~260 | idempotent shared-file registration script |
| `.github/workflows/agent-h-foundation-io.yml` | 51 | branch-local CI: registration, make, TestApp/Xvfb, full `tests/run.sh` |

## Measured validation (commit `b87f7bb`)

Branch-local run:
https://github.com/CDRchickenpasty/MacBridge/actions/runs/50713413589/job/156488872550

- Workflow **Agent H Foundation I/O + serialization: PASS** (55s).
- `tests/run.sh`: **Passed: 173  Failed: 0  Skipped: 0** — baseline
  `157/53/0/0` plus 16 PASS checks (8 tests + 8 JIT differential lines) and
  8 JIT comparison checks (53 + 8 = 61 comparisons).
- `run-agent-h.sh`: **agent-h: Passed: 8  Failed: 0  Skipped: 0**.
- Per-test results (all `interp=0 jit=0 eq=yes marker=yes`):
  `agent-h-file-ops`, `agent-h-plist-xml`, `agent-h-plist-binary`,
  `agent-h-json`, `agent-h-userdefaults`, `agent-h-bundle`,
  `agent-h-date`, `agent-h-regex`.
- The workflow applies `apply_registration.py` before `make` and
  `tests/run.sh`; `make` and the `tests/run.sh` loader build both compiled
  every new source with `-Wall -Wextra` (gcc on the runner) and the guest
  tests compiled with clang `-fobjc-arc` and the agent C ARM64 dispatch stub.

## Registration API actually used

- Host-class creation/add-method path from `src/objc_internal.h`:
  `mb_objc_host_class_create`, `mb_objc_host_add_methods` (which use
  `mb_objc_register_info`, `mb_objc_info_add_method` and
  `mb_imp_kind_from_types`).
- Runtime introspection/dispatch: `class_getClassMethod`,
  `class_getInstanceMethod`, `method_getImplementation`,
  `object_getClass`, `object_respondsToSelector`, `sel_registerName`,
  `mb_objc_alloc_raw`, `objc_retain`, `objc_release`, `objc_autorelease`.
- Existing Foundation cross-file helpers: `mb_foundation_nsobject_class`,
  `mb_foundation_nsstring_class`, `mb_foundation_nsarray_class`,
  `mb_foundation_nsmutablearray_class`, `mb_foundation_nsdictionary_class`,
  `mb_foundation_nsmutabledictionary_class`, `mb_foundation_nsnumber_class`,
  `mb_foundation_nsdata_class`, `mb_foundation_nserror_class`,
  `mb_nsstring_from_cstr`, `mb_nsstring_from_bytes`, `mb_nsstring_cstr`,
  `mb_nsstring_is_obj`, `mb_nsarray_is_obj`, `mb_nsdictionary_is_obj`,
  `mb_nsdata_is_obj`, `mb_nsnumber_is_obj`, `mb_nsnumber_double_value`,
  `mb_nsstring_object_equal`, `mb_objc_guest_alloc`.
- Agent D public CF API: `CFBinaryPListCreate`, `CFGetTypeID`,
  `CFString*`, `CFArray*`, `CFNumber*`, `CFBoolean*`, `CFData*`, `CFDate*`,
  `CFRelease`, `mb_cf_last_error`; plus the one isolated `MB_CF_IMPL`
  `struct __CFDictionary` keys/values/count field read in `ns_plist.c`
  (no D internal functions called; public enumeration request remains).

Shared-file edits made by the registration script (not on the branch files):
`src/shims.c` include/`mb_foundation_io_init`/`mb_foundation_io_lookup_symbol`;
`tests/run.sh` agent H hook; `tests/programs.manifest` comment only;
`ARCHITECTURE.md`, `COMPATIBILITY.md`, `CHANGELOG.md` and `ROADMAP.md`
blocks. `Makefile` needed no edit because `$(wildcard src/foundation/*.c)`
and `$(wildcard src/mb_*.h)` already pick up the new files (the script
checks both wildcards).

## Implementation notes and remaining gaps

- All new host classes store immutable fields in the guest bump arena and
  live to process/autorelease-pool lifetime; agent C's
  `mb_objc_object_cleanup` dispatch is not edited. `NSRegularExpression`
  compiles and `regfree`s its `regex_t` per call to avoid a cleanup hook.
- `NSURL -fileURLWithPath:isDirectory:` accepts the flag for ABI/source
  compatibility and does not store it (documented minimal).
- `NSRegularExpression` accepts options 0 and CaseInsensitive only;
  matching options other than 0 return 0; other regex option bits are
  explicit nil+NSError errors. POSIX C-locale byte semantics; no ICU, named
  groups, capture result objects or replacement APIs.
- JSON/plist options and streaming are not implemented; nonzero options are
  explicit errors where an NSError ** exists. XML has no `<null>`; binary
  parse inherits D limits (no bplist null, sets as arrays, UID as number);
  binary emit supports Foundation plist types only.
- `NSBundle` has no nib/storyboard loading, localized resources or
  `bundleIdentifier`/`infoDictionary`; `MB_BUNDLE_PATH` is the documented
  test override, with `/proc/self/cmdline` launch-path derivation otherwise.
- `NSUserDefaults` has no command-line/suite domains or notifications;
  malformed persistence starts an empty store; non-plist values fail
  `synchronize`.
- The isolated `MB_CF_IMPL` `__CFDictionary` access should be replaced
  when coordinator/D adds a public `CFDictionaryGetKeysAndValues`; CFString
  conversion uses UTF-8 C strings (embedded NUL is not preserved).
- Objective-C `@interface` headers for guest source compatibility remain a
  request to coordinator/D's `src/objc_headers/`; guest tests use
  `tests/programs/agent-h/foundation_io_test.h`, and runtime callers can use
  `mb_foundation_io.h` / `objc_getClass` immediately.



---

# MERGE-ELIGIBILITY CLOSURE NOTES (agent H)

- **Branch workflow removed before merge**: `.github/workflows/agent-h-foundation-io.yml`
  was used for the branch-local validation runs above and is deleted from the
  final branch head; it is absent from the PR diff.
- **Private C runtime isolation**: only `src/foundation/ns_file_manager.c`
  calls `mb_objc_host_class_create` and `mb_objc_host_add_methods` (the
  private `objc_internal.h` host-class path; not present in main's public
  `mb_objc.h`). All other agent H files call the `mb_h_io_new_host_class()`
  wrapper declared in `mb_foundation_io.h` under `MB_FOUNDATION_IO_IMPL`.
  Coordination request: agent C to export a stable class/method-add API
  (equivalent to the host-class path) from `mb_objc.h`; no C file was edited.
- **CF private access marker**: the single isolated `MB_CF_IMPL`
  `struct __CFDictionary` keys/values/count read in `src/foundation/ns_plist.c`
  is marked `/* CONTRACT-PRIVATE: agent-d CFDictionary enumeration */`.
  Coordination request: agent D to expose public `CFDictionaryGetKeysAndValues`
  and `CFBundleCopyBundleURL` (the latter for NSBundle path retrieval when
  available), replacing the private read later.
- **Foundation idempotency delta**: new class pairs are created only for
  `NSFileManager`, `NSURL`, `NSPropertyListSerialization`,
  `NSJSONSerialization`, `NSUserDefaults`, `NSBundle`, `NSDate`,
  `NSRegularExpression` and `NSNull`. `NSData` is the existing agent C class:
  only two selectors are added through `mb_objc_host_add_methods` on that
  existing class pair (`+dataWithContentsOfFile:` and
  `-writeToFile:atomically:`), guarded by a one-time static flag in
  `mb_h_io_register_nsdata_methods()`. No duplicate NSData class pair or
  duplicate selectors; existing NSData methods are untouched.
- **Idempotent registration**: on the integrated 045fc0d tree, `--check`
  before apply reported the expected `would patch` set; after apply #1,
  `--check` reported all entries `already applied`; apply #2 reported all
  entries `already applied`; `--check` after apply #2 reported all entries
  `already applied` with no `would patch`/`patched` lines. No shared file is
  edited on the branch; the branch diff is additions-only to H-owned files.
- **Measured H-only integrated counts**: `Passed: 173  Failed: 0  Skipped: 0`
  with `jit_differential_passed=61` (baseline 157/53 + 16/8) and
  `agent-h: Passed: 8  Failed: 0  Skipped: 0`, at commit `331d298`
  (branch workflow run job 156491989928). The full A/B/C/D follow-up
  milestone-block combination (expected 205/73) is not present in 045fc0d
  alone; 045fc0d already contains the A/B/C/D base registration blocks
  (157/53). Shared ci.yml matrix/Clang-ARM64 validation is run by the PR
  against main 045fc0d on the final workflow-free head.
