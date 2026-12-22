# Agent H — Wave 3: keyed archiving and Foundation breadth

Date: 2026-12-20 (implementation/CI record updated 2026-12-21).
Branch: `feat/agent-h-wave-3`, created off `main` **054dec2** (Wave 2
merged, H I/O suite in tree).  Status of this report: **T1-T9
complete** — owner signoff received for DH3.1..DH3.7; keyed archiving,
Foundation breadth, tests, registration and CI re-validation are
implemented and recorded below.  No A/B/C/D/E/F/G/I file is edited by
this branch; the shared-file edits (`src/main.c` link-ctx hook and the
documentation blocks) are delivered only by
`tests/programs/agent-h/apply_registration.py`.

Rule followed throughout: **new files only for other agents' trees**;
no edit to `src/foundation/*` owned by agent C (except agent H's own
Wave 2 files `ns_file_manager.c`, `ns_url.c`, `ns_plist.c`, `ns_json.c`,
`ns_user_defaults.c`, `ns_bundle.c`, `ns_date.c`, `ns_regex.c`), no edit
to `src/cf/*` (agent D), `src/appkit/*` (agent D), `src/cg/*` (agent F),
`src/libdispatch/*` (agent E), `src/objc_*.c` (agent C), `src/shims.c`
or `src/main.c` (shared) except through `apply_registration.py`.

---

## 1. DH3.1..DH3.7 scope decisions (owner signoff received)

### DH3.1 — Serialization scope (recommendation: (b) Foundation types +
custom NSCoding, plus the plist/JSON option work below)

**Proposed: Foundation types plus custom `NSCoding` guest callbacks,
with an H-owned bplist00 reader that preserves UIDs.**

- `NSKeyedArchiver` / `NSKeyedUnarchiver` implement the Apple keyed
  archive graph (section 2.4) for `NSString` / `NSMutableString`,
  `NSArray` / `NSMutableArray`, `NSDictionary` / `NSMutableDictionary`,
  `NSData`, `NSNumber`, `NSDate`, `NSNull`, `NSValue` and
  `NSIndexSet`.  Values are shared/cycle-safe through a UID table; nil
  is UID 0 (`$null`).
- Custom `NSCoding`: `-encodeObject:forKey:` on a non-Foundation object
  calls its `encodeWithCoder:`; decoding a class dictionary resolves
  `$classname` through the runtime class table and, when the class has
  an `initWithCoder:` instance method, allocates the instance and calls
  it.  Host-class methods are called directly; guest methods are run
  through the new H re-entry helper
  `mb_foundation_io_call_guest()` with the link context installed in
  `src/main.c` by the registration script (section 9).
  `+setClass:forClassName:` / `+classForClassName:` are honoured.
- When a class dictionary names a class with no `initWithCoder:` method
  (all AppKit template classes), decoding returns an
  `NSMutableDictionary` with every decoded key plus `"$classname"`
  (NSString).  This is the agent D nib-loader contract (DH3.7).
- Minimal `NSSecureCoding` surface: `-requiresSecureCoding` /
  `-setRequiresSecureCoding:`; `+supportsSecureCoding` is queried on
  the class when secure coding is required (a class without it is an
  explicit decode error); `-decodeObjectOfClass:forKey:` /
  `-decodeObjectOfClasses:forKey:` validate the allowed class/superclass
  chain; `+unarchivedObjectOfClass:fromData:error:` /
  `+unarchivedObjectOfClasses:fromData:error:` are the error-reporting
  entry points.  No `NSKeyedArchiverDelegate` /
  `NSKeyedUnarchiverDelegate`, no `NSInvocation`/KVC/KVO, no
  `NSKeyedArchiver` XML output (`outputFormat` is binary only),
  no streaming, no bplist15/16, no non-keyed (sequential) `NSCoder`.
- `NSKeyedArchiver` surface: `+archivedDataWithRootObject:`,
  `-init`, `-initRequiringSecureCoding:`, `-requiresSecureCoding`,
  `-setRequiresSecureCoding:`, `-encodeObject:forKey:`,
  `-encodeBool:forKey:`, `-encodeInt:forKey:`, `-encodeInt64:forKey:`,
  `-encodeInteger:forKey:`, `-encodeFloat:forKey:`,
  `-encodeDouble:forKey:`, `-encodeBytes:length:forKey:`,
  `-finishEncoding`, `-encodedData`, `-allowsKeyedCoding`.
  `-initForWritingWithMutableData:` is included for source
  compatibility but takes an `NSData` object and replaces its bytes and
  length in place (agent C has no `NSMutableData`; documented; the
  passed object must be one created by `NSData`, not a constant).
- `NSKeyedUnarchiver` surface: `+unarchiveObjectWithData:`,
  `-initForReadingWithData:`, `-decodeObjectForKey:`,
  `-containsValueForKey:`, `-decodeBoolForKey:`, `-decodeInt32ForKey:`,
  `-decodeInt64ForKey:`, `-decodeFloatForKey:`,
  `-decodeDoubleForKey:`, `-decodeIntegerForKey:`,
  `-decodeBytesForKey:returnedLength:`, `-decodeObjectOfClass:forKey:`,
  `-decodeObjectOfClasses:forKey:`, `-requiresSecureCoding`,
  `-setRequiresSecureCoding:`, `-finishDecoding`,
  `-allowsKeyedCoding`.
- **bplist00 reader**: H owns a small bplist00 reader in
  `ns_keyed_archiver.c` shared with `ns_plist.c`.  It preserves the
  UID object kind (`0x8`) so keyed archives can distinguish object
  references from equal integers, and it accepts bplist null (`0x0`) as
  `NSNull`.  D's `CFBinaryPListCreate` maps UIDs to numbers and rejects
  null; with the H reader, `NSPropertyListSerialization` binary parse
  no longer calls `CFBinaryPListCreate` and no longer needs the
  isolated `MB_CF_IMPL` `__CFDictionary` access in `ns_plist.c`.
  This supersedes DH-E1's parse choice (DH-E1(b) binary emit stays).
  D's public parser is unchanged; H simply stops using it.
- **`NSPropertyListSerialization` all types** (DH3.1 extension):
  binary parse/emit covers strings (UTF-8/UTF-16/ASCII), data, dates,
  bools, integers (signed and unsigned 64-bit), reals, arrays,
  dictionaries and `NSNull`; binary UID parses as `NSNumber` (plist has
  no UID type) and binary sets parse as `NSArray` (no `NSSet` class).
  XML covers the standard plist types (dict/key/array/string/integer/
  real/true/false/data/date); `NSNull` in XML is an explicit error
  (Apple's XML plist has no null).  Options:
  `NSPropertyListImmutable` / `NSPropertyListMutableContainers` /
  `NSPropertyListMutableContainersAndLeaves`; the mutable options
  return `NSMutableArray` / `NSMutableDictionary` containers and (for
  Leaves) `NSMutableString` leaves; `NSData`/`NSNumber`/`NSDate` stay
  immutable.  Unknown option bits are explicit NSError failures.
- **`NSJSONSerialization` options** (DH3.1 extension): reading
  `NSJSONReadingMutableContainers` (mutable arrays/dictionaries),
  `NSJSONReadingMutableLeaves` (`NSMutableString` strings),
  `NSJSONReadingAllowFragments` (any top-level value; otherwise the
  top level must be an array or dictionary); writing
  `NSJSONWritingPrettyPrinted` (2-space indentation, `": "` separator,
  newlines; exact whitespace is H-defined, not claimed byte-identical
  to Apple) and `NSJSONWritingSortedKeys` (bytewise-sorted dictionary
  keys).  Unknown bits are explicit errors.  No streaming, no
  `NSJSONReadingJSON5Allowed`/`NSJSONWritingWithoutEscapingSlashes`.
- **Limits**: input archive limit 64 MiB, 1,048,576 objects, nesting
  depth 256; truncated/overlapping bplist offsets, non-dict top level,
  wrong `$archiver`/`$version`, missing `$top`/`$objects`, unknown
  class refs and out-of-range UIDs are explicit NSError failures
  (`NSCocoaErrorDomain` 3840 / 4864, documented codes).
- Rationale: real apps archive custom model objects and nib archives
  need UID references; Foundation-only archiving would fail on the
  first real model class, while full Apple secure-coding/delegate
  surface is much larger than the ticket.  The dictionary fallback
  keeps D's nib loader independent of H's class registry.
- Rejected: (a) Foundation types only (no custom models, no nib
  dictionary fallback); (c) full `NSSecureCoding` + delegates +
  XPC/`NSKeyedArchiver` XML output (scope creep; XPC is agent I).

### DH3.2 — Date/number formatting and calendar data (recommendation:
(a) ICU-lite pattern engine, no ICU dependency)

**Proposed: own formatter pattern engine, small built-in locale table,
fixed-offset `NSTimeZone`, Gregorian `NSCalendar`.**

- `NSLocale`: `+currentLocale` (from `LC_ALL`/`LC_NUMERIC`/`LANG`,
  first `ll_CC` before `.`/`@`, `-` accepted as `_`; unset or unknown
  defaults to `en_US_POSIX`), `+localeWithLocaleIdentifier:`,
  `-localeIdentifier`, `-objectForKey:`.  Supported symbol table:
  `en_US`, `en_US_POSIX`, `en_GB`, `de_DE`, `fr_FR` (decimal
  separator, grouping separator, currency symbol/code, language and
  country codes).  Unknown identifiers keep the identifier and parse
  `ll`/`CC`; their symbols fall back to `en_US_POSIX` (documented;
  never a nil locale).  Keys: `NSLocaleIdentifier`,
  `NSLocaleLanguageCode`, `NSLocaleCountryCode`,
  `NSLocaleDecimalSeparator`, `NSLocaleGroupingSeparator`,
  `NSLocaleCurrencySymbol`, `NSLocaleCurrencyCode`.
- `NSTimeZone`: `+timeZoneWithName:` (`UTC`, `GMT`, `GMT±HHMM`,
  `GMT±HH:MM`, `UTC±HHMM`, `UTC±HH:MM`), `+timeZoneForSecondsFromGMT:`
  (range ±18 h), `+systemTimeZone` / `+localTimeZone` (`TZ` env of the
  same forms, else UTC), `-name` (`GMT`, `GMT+HHMM`/`GMT-HHMM`),
  `-secondsFromGMT`, `-isDaylightSavingTime` (0), `-isEqualToTimeZone:`.
  No zoneinfo database, no DST rules, no abbreviations other than
  `UTC`/`GMT`.
- `NSCalendar` / `NSDateComponents`: Gregorian only,
  `+currentCalendar`, `+calendarWithIdentifier:` (`"gregorian"` only;
  other identifiers return nil), `-timeZone` / `-setTimeZone:`,
  `-components:fromDate:` (units bitmask: year, month, day, hour,
  minute, second, weekday; values computed in the calendar time zone),
  `-dateFromComponents:` (strict field validation: month 1-12, valid
  day for the month/leap year, hour 0-23, minute/second 0-59; invalid
  returns nil, no silent normalization), `-dateByAddingComponents:
  toDate:options:` is not included (documented gap).
  `NSDateComponents` has `setYear:`/`year`, `setMonth:`/`month`,
  `setDay:`/`day`, `setHour:`/`hour`, `setMinute:`/`minute`,
  `setSecond:`/`second`, `weekday` (read-only from
  `components:fromDate:`).
- `NSDateFormatter`: `-init` (defaults: `en_US_POSIX`, UTC, Gregorian),
  `-setDateFormat:` / `-dateFormat`, `-setLocale:` / `-locale`,
  `-setTimeZone:` / `-timeZone`, `-setCalendar:` / `-calendar`,
  `-stringFromDate:`, `-dateFromString:`.  Pattern letters: `yyyy`,
  `yy`, `MMMM`, `MMM`, `MM`, `M`, `dd`, `d`, `HH`, `H`, `hh`, `h`,
  `a`, `mm`, `m`, `ss`, `s`, `SSS`, `S`, `EEE`, `EEEE`, `z`, `zzz`,
  `Z`, `ZZZ`, `'literal'`, `''`.  Unquoted ASCII letters outside the
  subset are explicit nil results (not silently literal).  English
  month/weekday/AM-PM names only; month names follow the locale
  language column in the table (English only is claimed).  `SSS` is
  derived from the fractional seconds of the epoch double.
  `-dateFromString:` must consume the whole string and yields nil on
  mismatch/trailing data/invalid dates (strict, no lenient parsing).
  No `dateStyle`/`timeStyle`, no relative dates, no timezone names
  beyond `z`/`zzz` (fixed offset or `UTC`/`GMT`).
- `NSNumberFormatter`: `-init`, `-setNumberStyle:` / `numberStyle`
  (`NSNumberFormatterNoStyle` → `stringValue`; `NSNumberFormatterDecimalStyle`
  supported; other styles return nil, documented), `-setLocale:` /
  `-locale`, `-setUsesGroupingSeparator:` / `usesGroupingSeparator`,
  `-setMinimumFractionDigits:` / `minimumFractionDigits`,
  `-setMaximumFractionDigits:` / `maximumFractionDigits`,
  `-setMinimumIntegerDigits:` / `minimumIntegerDigits`,
  `-setMaximumIntegerDigits:` / `maximumIntegerDigits`,
  `-stringFromNumber:`, `-numberFromString:`.  Fraction defaults:
  min 0, max 3.  Formatting is done with integer arithmetic on the
  `double` (no host `snprintf` locale dependence), groups every three
  integer digits with the locale grouping separator, pads/rounds
  (half-away-from-zero) to the fraction bounds, and returns nil for
  non-finite values and out-of-range magnitudes (|value| >= 2^53).
  `-numberFromString:` accepts optional sign, grouped/ungrouped decimal
  digits (`grouping separator` only between 3-digit groups when
  grouping is enabled) and returns an `NSNumber` (double) or nil; no
  exponent, currency or percent parsing.
- Rationale: formatters are the most-used Foundation classes in real
  apps; the common patterns are small and deterministic without ICU.
  The built-in table keeps CI independent of host locales.
- Rejected: linking ICU (new dependency, owner approval), scanning host
  locale files (nondeterministic on CI), skipping formatters (real
  apps cannot display dates/numbers).

### DH3.3 — Networking (recommendation: (a) plain HTTP over host sockets)

**Proposed: minimal `NSURLSession` data-task API over plain HTTP
(`http://`), no TLS, no async worker, no delegate.**

- `NSURLRequest` / `NSMutableURLRequest`: `+requestWithURL:`,
  `-URL`, `-setURL:` (mutable), `-HTTPMethod` (default `"GET"`),
  `-setHTTPMethod:`, `-HTTPBody`, `-setHTTPBody:`,
  `-allHTTPHeaderFields`, `-valueForHTTPHeaderField:`,
  `-setValue:forHTTPHeaderField:` (mutable).  No cache policy,
  timeout property, cookies, credentials or proxy.
- `NSURL` additions (H-owned `ns_url.c`): `+URLWithString:`
  (`scheme://[user@]host[:port][/path][?query]`; file scheme allowed;
  invalid/empty host for non-file schemes returns nil),
  `-absoluteString`, `-scheme`, `-host`, `-port` (`NSNumber` or nil),
  `-query`.  `-path` returns the path component for all URLs;
  `-isFileURL` is true only for the file scheme; the existing
  `fileURLWithPath:` methods are unchanged.  No percent-decoding (the
  stored path/query text is kept as written), no `standardizedURL`, no
  `URLByAppendingPathComponent:`.
- `NSURLResponse` / `NSHTTPURLResponse`: `-URL`, `-MIMEType`,
  `-expectedContentLength` (long long), `-textEncodingName`,
  `-statusCode`, `-allHeaderFields`, `-valueForHTTPHeaderField:`
  (case-insensitive header lookup for the HTTP response).
- `NSURLSession` / `NSURLSessionTask`: `+sharedSession`,
  `-dataTaskWithURL:completionHandler:`,
  `-dataTaskWithRequest:completionHandler:`; task `-resume`, `-cancel`,
  `-state` (`NSURLSessionTaskStateRunning=0`, `Suspended=1`,
  `Canceling=2`, `Completed=3`), `-response`, `-error`.
  A new task starts `Suspended`; `-resume` performs the exchange
  synchronously on the calling thread and invokes the completion
  handler before returning (no worker thread, no delegate, no queue).
  `-cancel` before `-resume` produces `NSURLErrorCancelled` on resume;
  after completion it is a no-op.  No upload/download tasks, no
  `NSURLSessionConfiguration`, no `finishTasksAndInvalidate`.
- Transport: host C calls Linux `socket`/`connect`/`send`/`recv` on a
  `AF_UNSPEC` `SOCK_STREAM` resolved with `getaddrinfo` (IPv4/IPv6),
  `poll()` with a 10 s timeout for connect/read/write.  Only `http://`
  is supported; `https://` or other schemes complete with
  `NSURLErrorUnsupportedURL` (domain `NSURLErrorDomain`, error object)
  and nil data/response.  Request: `GET` (default), `HEAD` and `POST`
  with HTTPBody; any method string is sent as given; `Host` and
  `Connection: close` and `Content-Length` (when a body is present)
  are added if absent; caller header fields are sent verbatim.
  Response: status line, headers (stored in a dictionary, original
  case), body delimited by `Content-Length`, else read to EOF;
  `Transfer-Encoding: chunked` is an explicit NSError (documented gap);
  no redirect following (3xx is returned as-is), no decompression, no
  cookies/cache.
- Tests run against a fixture HTTP server started by
  `run-agent-h.sh` on `127.0.0.1` (a Python 3 `http.server` one-liner
  if `python3` exists; the runner writes the chosen port to
  `MB_AGENT_H_HTTP_URL`/`MB_AGENT_H_HTTP_PORT`; if no Python is
  available the test starts a small host-side loopback server through
  the same loader? no: the runner falls back to a bash `/dev/tcp` echo
  server for one request).  No external network access; no TLS.
- Rationale: plain HTTP covers local services and the common real-app
  fetch path; TLS needs OpenSSL/mbedTLS approval (not in tree) and is
  explicitly deferred.  Synchronous resume keeps the interpreter/JIT
  differential deterministic.
- Rejected: HTTPS/TLS (needs a TLS library or owner-approved
  OpenSSL use), libcurl (new dependency), async dispatch/worker
  threads (E's dispatch exists but cross-thread guest completion
  ordering is nondeterministic and out of this ticket).

### DH3.4 — NSBundle localization (recommendation: (a) `en.lproj` +
`inDirectory:`)

**Proposed: English development-region `en.lproj` lookup plus
`-pathForResource:ofType:inDirectory:`, no preferred-language list.**

- `-pathForResource:ofType:` searches, for each existing root in order
  (`Contents/Resources`, `Resources`, bundle dir), the localized path
  `<root>/en.lproj/<name>.<type>`, then the non-localized
  `<root>/<name>.<type>`; the first existing file wins (localized
  beats non-localized, matching Apple for an English development
  region).  A missing file returns nil.
- `-pathForResource:ofType:inDirectory:` searches
  `<root>/<directory>/<name>.<type>` (and `<root>/<directory>/en.lproj/
  <name>.<type>` for the localized pass) with the same roots; a
  nil/empty directory behaves like `-pathForResource:ofType:`.
  Directory components containing `..` or a leading `/` are rejected
  (nil) so the lookup stays inside the bundle (documented).
- No `localizedStringForKey:value:table:`, no `preferredLocalizations`/
  `localizations` arrays, no `.strings` parser, no user preferred
  language list, no nib/storyboard lookup (nib loading is agent D's),
  no `bundleIdentifier`/`infoDictionary`.
- Rationale: the `en.lproj` convention is the one real apps use for
  English resources and is fully testable with the existing
  `MB_BUNDLE_PATH` fixture; `inDirectory:` is a small extension of an
  existing search loop.
- Rejected: full `CFBundleCopyLocalizedString` (D-owned CF, depends on
  bundle tables), preferred-language resolution (no guest user
  settings), skipping localization (test would not cover a real app).

### DH3.5 — NSTimer and NSRunLoop additions (recommendation: (a) D's
`CFRunLoopTimer` source)

**Proposed: `NSTimer` implemented on D's public `CFRunLoopTimer` API,
plus one new `NSRunLoop` selector (`-addTimer:forMode:`).**

- `NSTimer`: `+timerWithTimeInterval:target:selector:userInfo:repeats:`,
  `+scheduledTimerWithTimeInterval:target:selector:userInfo:repeats:`,
  `-fire`, `-invalidate`, `-isValid`, `-timeInterval`, `-userInfo`.
  Time intervals are in seconds (`double` in the FP snapshot d0); the
  timer uses `CFRunLoopTimerCreate` /
  `CFRunLoopAddTimer` / `CFRunLoopRemoveTimer` /
  `CFRunLoopTimerInvalidate` from `src/mb_cf.h` on
  `CFRunLoopGetCurrent()` (default mode).  `+scheduledTimer...` adds
  the timer immediately; `+timer...` leaves it unscheduled until
  `-fire` or `-addTimer:forMode:`.  The callout re-enters the guest
  target/selector (host target directly, guest target through
  `mb_foundation_io_call_guest()` with x0=target, x1=SEL, x2=timer);
  a repeating timer reschedules until invalidated, a one-shot timer
  becomes invalid after firing.  `-fire` invokes the target directly
  (even before the fire date; a one-shot becomes invalid, a repeating
  timer keeps its schedule) and is a no-op after invalidation.
- `NSRunLoop`: H adds **only** the new selector `-addTimer:forMode:`
  on the existing C-owned `NSRunLoop` class through
  `mb_objc_host_add_methods(mb_foundation_nsrunloop_class(), 0, ...)`
  in `ns_runloop_additions.c`; the existing C-owned `run`,
  `runMode:beforeDate:` (no-op returns 1), `runUntilDate:` (returns
  0) and singletons are untouched and cannot be overridden (the runtime
  appends methods and finds C's first).  `-addTimer:forMode:` registers
  the timer's `CFRunLoopTimer` in that mode (`NSDefaultRunLoopMode`
  is the CF default mode string).
- **ABI gap honored**: `CFRunLoopRunInMode` / `CFRunLoopTimerCreate`
  take `double`/seven arguments and are not callable from guests
  through the current six-word `mb_shim_call` (D's DESIGN gap 8).  The
  timer test therefore exercises `-fire`, `-invalidate`, the
  target/selector callback and `-addTimer:forMode:`; any real run-loop
  pump from guest code is attributed to D/C post-merge FP marshalling
  and is not claimed here.
- Rationale: D's CFRunLoop already implements timers host-side and is
  the same loop AppKit drains; a private worker thread would add
  nondeterminism and another thread lifetime.
- Rejected: `mb_dispatch` timer source (block/worker-thread ordering),
  a host `pthread` timer (no integration with run loop), implementing
  a guest-visible CFRunLoop timer in H (D owns CF).

### DH3.6 — NSProcessInfo data source (recommendation: loader data
symbols `_NXArgc` / `_NXArgv` / `_environ`)

**Proposed: read the loader-provided arguments and environment through
`mb_shim_lookup()`; no new process globals.**

- `NSProcessInfo` is a singleton (`+processInfo`).  `-arguments`
  returns an `NSArray` of `NSString` from the loader's guest argv:
  `mb_shim_lookup("_NXArgc")` / `mb_shim_lookup("_NXArgv")` return
  the addresses of the data symbols, so H reads `*(int *)addr` and
  `*(char ***)addr` (main `shims.c` lines 533-535; `mb_shims_init` +
  `mb_shims_set_args(guest_argc, guest_argv)` run before
  `mb_a64_run` in `main.c`).  `-environment` returns an
  `NSDictionary` of `NSString` from `environ` (`"KEY=VALUE"` entries;
  entries without `=` are skipped; later duplicates win).
  `-processName` is the basename of argv[0] (fallback `"mb-loader"`).
  `-processIdentifier` returns the host `getpid()` (guest pid is the
  loader pid).  `-operatingSystemName` returns
  `"NSMACHOperatingSystem"`, `-operatingSystemVersionString` returns
  a fixed `"MacBridge"`-derived string? **No** — only the four data
  accessors above plus `-globallyUniqueString`? no; the minimal set is
  `processInfo`, `arguments`, `environment`, `processName`,
  `processIdentifier`.  No host name, thermal state, activities,
  `isOperatingSystemAtLeastVersion:` or `environment` mutation.
- Rationale: the loader already exposes exactly these data symbols to
  the guest; reading them from H requires no shared-file change and
  matches what an unmodified CLI app sees.
- Rejected: adding new globals in `src/shims.c` (shared edit not
  needed), reading `/proc/self/cmdline` for arguments (that is the
  loader command line, not the guest's aligned argv; NSBundle uses it
  only for the bundle path), `__progname` alone (loses arguments).

### DH3.7 — NSKeyedUnarchiver contract for agent D's nib loader
(recommendation: Foundation graph with dictionary fallback + C top
entry point)

**Proposed: H publishes `mb_fio_keyed_unarchive_top()` and
`mb_fio_keyed_archive_available()`; D reconstructs AppKit objects.**

- H does not know, link or edit any AppKit class.  D's
  `mb_appkit_nib_available()` returns
  `mb_fio_keyed_archive_available()` when `src/mb_keyed_archiver.h`
  is present (`__has_include`); on main 054dec2 that probe is absent
  and D keeps returning 0 with the explicit nib-unavailable gap.
- `mb_fio_keyed_unarchive_top(const uint8_t *bytes, size_t len,
  void ***out_keys, void ***out_objects, size_t *out_count,
  void **errp)`:
  - Validates the bplist00 keyed archive (`$version == 100000`,
    `$archiver == "NSKeyedArchiver"`, `$top` dict, `$objects` array)
    and decodes every `$top` entry; returns 1 on success, 0 plus an
    `NSError` in `*errp` on a malformed/unsupported archive.
  - `*out_keys` is a malloc'd array of `NSString *` (the `$top` keys,
    +1 retained), `*out_objects` is a malloc'd array of decoded
    objects (+1 retained), `*out_count` is the entry count; free with
    `mb_fio_keyed_free_top(keys, objects, count)` (also valid for
    count 0 with NULL arrays).
  - Foundation classes decode natively: `NSString`/`NSMutableString`,
    `NSArray`/`NSMutableArray`, `NSDictionary`/`NSMutableDictionary`,
    `NSData`, `NSNumber`, `NSDate`, `NSNull`, `NSValue`, `NSIndexSet`.
    `NSValue` geometry values (`NS.special` 1/2/3 with
    `NS.pointval`/`NS.sizeval`/`NS.rectval`) decode to `NSValue` whose
    `-getValue:` fills the raw struct bytes and `-objCType` returns
    `{CGRect={CGPoint=dd}{CGSize=dd}}` (and point/size encodings); D
    reads them with `mb_h_io_call_instance` or the H C helpers.
  - A class dictionary whose `$classname` has no `initWithCoder:`
    method decodes as an `NSMutableDictionary` containing every
    decoded key plus `"$classname"` → `NSString` (the `$class`
    reference is removed).  Nested dictionaries/arrays and UIDs are
    decoded recursively and shared references keep pointer identity.
    A class dictionary whose runtime class does implement
    `initWithCoder:` is instantiated and decoded normally.
  - UID 0 (`$null`) decodes as nil inside arrays/dictionary values;
    top-level `$top` entries are never UID 0.
- D's nib loader then walks the decoded graph, builds the concrete
  AppKit classes listed in its T1 inventory, applies `NSFrame` (NSValue
  rect bytes), `NSTitle`, `NSSubviews`, `NSAction`/`NSTarget`,
  `NSNibConnector` selectors, and returns its `NSArray` of top-level
  objects.  H makes no claim that D's nib loader or AppKit classes
  exist before D's T9 merges; nib tests remain attributed to D/H.
- Rationale: keeps the module boundary clean (Foundation vs AppKit),
  works for D's hand-built keyed fixtures and for real keyed archives
  without H knowing D's class layouts.
- Rejected: (a) H calling AppKit `initWithCoder:` (D's classes do not
  implement it in T1; cross-ownership); (b) D parsing bplist/UIDs itself
  (duplicate decoder, UID bugs); (c) no C top-entry API (D would have
  to drive ObjC dispatch for `$top` keys and could not check
  availability cleanly).

---

## 2. T1 symbol inventory on main 054dec2

### 2.1 ObjC runtime and blocks available now

Public `src/mb_objc.h` (agent C):

- Class/instance creation: `objc_allocateClassPair`,
  `objc_registerClassPair`, `class_createInstance`, `objc_alloc`,
  `objc_alloc_init`, `objc_allocWithZone`, `objc_getClass`,
  `objc_lookUpClass`, `objc_getMetaClass`, `object_getClass`,
  `object_getClassName`, `class_getSuperclass`, `class_getName`,
  `class_getInstanceSize`.
- Method/introspection: `class_getInstanceMethod`,
  `class_getClassMethod`, `method_getImplementation`,
  `method_getName`, `method_getTypeEncoding`,
  `class_getMethodImplementation`, `class_respondsToSelector`,
  `object_respondsToSelector`, `class_getInstanceVariable`,
  `object_getIvar`, `object_setIvar`, `sel_registerName`, `sel_getUid`,
  `sel_getName`, `sel_isEqual`.
- ARC/weak/autorelease: `objc_retain`, `objc_release`,
  `objc_autorelease`, `objc_autoreleaseReturnValue`,
  `objc_retainAutoreleasedReturnValue`, `objc_storeStrong`,
  `objc_initWeak`, `objc_destroyWeak`, `objc_loadWeakRetained`,
  `objc_storeWeak`, `objc_retainAutorelease`, `objc_retainBlock`,
  `objc_unsafeClaimAutoreleasedReturnValue`,
  `objc_autoreleasePoolPush/Pop`.
- Bootstrap: `mb_objc_bootstrap`, `mb_objc_register_image`,
  `mb_objc_lookup_imp` / `mb_objc_lookup_super_imp` /
  `mb_objc_lookup_super2_imp`, `mb_objc_lookup_symbol`,
  `mb_objc_shim_call`, `mb_objc_image_has_classes`.

Internal `src/objc_internal.h` (usable by H files, as in Wave 2):

- `mb_objc_runtime_init`, `mb_objc_alloc_raw(cls, extra)`,
  `mb_objc_host_class_create`, `mb_objc_host_add_methods`,
  `mb_objc_register_info`, `mb_objc_info_add_method`,
  `mb_objc_lookup_method_entry`, `mb_objc_find_own_method`,
  `mb_objc_is_host_class`, `mb_objc_is_meta_class`,
  `mb_objc_guest_alloc(size_t)` (guest arena), `mb_objc_retain_internal`,
  `mb_objc_release_internal`, `mb_objc_object_cleanup`.
- Host-class method add has **no public `class_addMethod`** on main;
  H keeps the Wave 2 pattern: only `ns_file_manager.c` includes the
  private runtime types; all other H files call
  `mb_h_io_new_host_class()` / `mb_h_io_call_class()` /
  `mb_h_io_call_instance()` / `mb_h_io_invoke()`.
  `mb_objc_host_add_methods` appends to the class-info method list
  (`objc_runtime.c` `mb_objc_info_add_method`, no category flag);
  method lookup returns the first entry, so an existing C-owned method
  on `NSRunLoop` cannot be overridden by H (section DH3.5).
- Guest method IMPs are ARM64 guest code (`mb_method_entry_t.imp_kind`
  = guest); calling them from host C requires re-entering the engine
  (D's `mb_appkit_call_guest_fn` precedent: copies the link context,
  fakes an `MB_ENTRY_UNIXTHREAD` image with `x[0..3]`, LR =
  `MB_SHIM_RETURN_PC`, calls `mb_a64_run`).  H adds its own copy of
  this pattern through `mb_foundation_io_call_guest()` and a link
  context installed by `main.c` via the registration script.
- Blocks (`src/mb_blocks.h`): `mb_block_layout_t` has `isa`, `flags`,
  `reserved`, `invoke` at offset 16, `descriptor`; `mb_blocks_is_block`
  and block classes (`NSConcreteStackBlock`/`MallocBlock`/`GlobalBlock`)
  are available; `_Block_copy`/`_Block_release` are exported by
  `objc_runtime_dylib_bootstrap.c`.  H reads `invoke` at +16 and does
  not copy blocks (completion handler is invoked synchronously during
  `-resume`; documented lifetime constraint).
- Not on main (out of scope, no claims): public `class_addMethod`,
  `NSInvocation`/`NSMethodSignature`, KVC/KVO, `NSNotificationCenter`
  (agent C's job; not implemented here), associated objects beyond the
  C runtime's existing helpers, `NSMutableData`, `NSSet`, `NSInvocation`.

### 2.2 Foundation surface on main (C-owned + agent H Wave 2)

- Classes: `NSObject`, `NSString`, `NSMutableString`, `NSArray`,
  `NSMutableArray`, `NSDictionary`, `NSMutableDictionary`, `NSNumber`
  (+ constant number classes), `NSData`, `NSException`, `NSError`,
  `NSRunLoop`, `NSThread` (C) and `NSFileManager`, `NSURL`
  (file-only), `NSPropertyListSerialization`, `NSJSONSerialization`,
  `NSUserDefaults`, `NSBundle`, `NSDate`, `NSRegularExpression`,
  `NSNull` (H Wave 2).
- Layouts usable through `MB_FOUNDATION_IO_IMPL` mirrors
  (`mb_h_io_array_t`, `mb_h_io_dict_t`, `mb_h_io_data_t`,
  `mb_h_io_date_t`, ...): array `{isa, count, items}`, dictionary
  `{isa, hashOptions, count, keys, objects}`, data `{isa, bytes,
  length}`, number `{isa, const char *encoding, uint64_t value}` with
  `NSConstantDoubleNumber`/`FloatNumber` storing at offset 8 and
  dynamic numbers at offset 16.  C's immutable collections copy
  items/keys on construction; `NSMutableArray`/`NSMutableDictionary`
  have mutable add/remove/set methods (addObject:, addObjectsFromArray:?,
  setObject:forKey:, removeObjectForKey:, removeLastObject).
- Helpers already published in `src/mb_foundation_io.h`:
  `mb_h_io_invoke`, `mb_h_io_call_class`, `mb_h_io_call_instance`,
  `mb_h_io_responds`, `mb_h_io_new_host_class`, `mb_h_io_string`,
  `mb_h_io_string_len`, `mb_h_io_nsstring_cstr`, `mb_h_io_cstr_obj`,
  `mb_h_io_array`, `mb_h_io_dictionary`, `mb_h_io_number_ll`,
  `mb_h_io_number_bool`, `mb_h_io_number_double`, `mb_h_io_data`,
  `mb_h_io_data_get`, `mb_h_io_array_get`, `mb_h_io_dict_get`,
  `mb_h_io_dict_lookup`, `mb_h_io_dict_set`, `mb_h_io_dict_remove`,
  `mb_h_io_mutable_dict_new`, `mb_h_io_mutable_array_new`,
  `mb_h_io_make_error`, `mb_h_io_clear_error`, `mb_h_io_set_error`,
  `mb_h_io_utf8_validate`, `mb_h_io_utf8_to_utf16`,
  `mb_h_io_is_nsdate`, `mb_h_io_nsdate_get`, `mb_h_io_nsdate_new`,
  `mb_h_io_is_nsnull`, `mb_h_io_nsnull`,
  `mb_h_io_plist_parse_bytes`, `mb_h_io_plist_emit_bytes`,
  `mb_h_io_json_parse_bytes`, `mb_h_io_json_emit_bytes`,
  `mb_h_io_bundle_path_cstr`, `mb_h_io_regex_check_pattern`.
- NSNumber C class methods: `+numberWithInt:`, `+numberWithLong:`,
  `+numberWithLongLong:`, `+numberWithUnsignedInteger:`,
  `+numberWithBool:`, `+numberWithFloat:`, `+numberWithDouble:`;
  instance `-objCType` returns the encoding string, `-longLongValue`,
  `-doubleValue`, `-boolValue` exist.  There is **no**
  `numberWithUnsignedLongLong:` (documented gap for > INT64_MAX).
- NSNumber `objCType` on main: `c`/`B` bool, `q`/`Q`/`i`/`I`/`L`/`S`/`C`
  integers, `d`/`f` reals; `-description` is `stringValue`.
- NSDate on main: Unix epoch seconds (`double`), `+date`,
  `+dateWithTimeIntervalSince1970:`, `-timeIntervalSince1970`,
  `-description` UTC, `-isEqual:`; `mb_fio_date_now`,
  `mb_fio_format_date_utc`, `mb_fio_parse_date_iso8601`; no calendar
  or timezone math.
- NSBundle on main: `+mainBundle`, `-bundlePath`, `-pathForResource:
  ofType:` in the three roots; `mb_h_io_bundle_path_cstr` returns a
  malloc'd normalized path; `mb_app_bundle_is_app` (D public) is used
  for the `.app` argument check.
- NSURL on main: file URLs only (`mb_h_io_url_t {isa, path}`), instance
  size 16; extension to HTTP URLs and new fields is planned for T7
  (instance size grows; update `ns_url.c`'s registration).
- NSPropertyListSerialization on main: XML parse/emit, bplist00 parse
  through D's `CFBinaryPListCreate` and the isolated `MB_CF_IMPL`
  `__CFDictionary` keys/values/count read; bplist00 emit; options must
  be 0; XML has no `<null>`; sets parse as arrays, UID becomes a
  number (D parser limits).
- NSJSONSerialization on main: strict parse/emit for strings, numbers,
  bool, null, arrays, dictionaries; options must be 0; `NSNull` class
  with `+null`, `-description`, `-isEqual:`.
- NSRunLoop on main (C-owned): `+currentRunLoop`, `+mainRunLoop`,
  `-run`, `-runMode:beforeDate:` (returns 1, no-op), `-runUntilDate:`
  (returns 0, no-op); singleton.  NSThread: `+currentThread`,
  `+mainThread`, `-isMainThread` (1), `+isMainThread`.
- `MB_FOUNDATION_IO_IMPL` mirrors in `src/mb_foundation_io.h`:
  `mb_h_io_array_t`, `mb_h_io_dict_t`, `mb_h_io_data_t`,
  `mb_h_io_url_t`, `mb_h_io_date_t`, `mb_h_io_regex_t`,
  `mb_h_io_defaults_t`.

### 2.3 CF / dispatch / loader surfaces on main

- Agent D public CF (`src/mb_cf.h`): `CFRunLoopGetCurrent`,
  `CFRunLoopGetMain`, `CFRunLoopRun`, `CFRunLoopRunInMode`,
  `CFRunLoopStop`, `CFRunLoopWakeUp`, `CFRunLoopIsWaiting`,
  `CFRunLoopTimerCreate`, `CFRunLoopAddTimer`, `CFRunLoopRemoveTimer`,
  `CFRunLoopTimerInvalidate`, `CFRunLoopTimerIsValid`,
  `CFAbsoluteTimeGetCurrent`, `kCFRunLoopDefaultMode`,
  `kCFRunLoopCommonModes`, `CFString*`, `CFArray*`, `CFDictionary*`,
  `CFData*`, `CFNumber*`, `CFDate*`, `CFBinaryPListCreate`,
  `CFRelease`, `mb_cf_last_error`.
  Guest ABI gaps (D DESIGN section 6/8): `CFRunLoopRunInMode` /
  `CFRunLoopTimerCreate` take `double`/7 arguments and are not
  callable through the current six-word `mb_shim_call`; host-side use
  is valid and is what H's NSTimer uses.  `mb_cf_shim_lookup` /
  `mb_cf_shim_call` are wired into `src/shims.c` lines 496/520.
- Agent E (`src/mb_dispatch.h`): `mb_dispatch_main_queue_pump`,
  `mb_dispatch_get_main_queue`, `mb_dispatch_async_f`,
  `mb_dispatch_guest_call(fn, x0, x1)` (two args only, background
  threads); `mb_dispatch_set_link_ctx` is called in `main.c`; H does
  not use dispatch for Wave 3 (network and completion handlers are
  synchronous).
- Loader (`src/shims.h`, `src/shims.c`): `mb_shim_lookup(name)` returns
  function and data-symbol addresses; `_NXArgc`, `_NXArgv`, `_environ`
  are returned as data addresses (lines 533-535); `mb_shims_set_args`
  is called in `main.c` before `mb_a64_run`; `mb_shim_call` dispatches
  six-word calls to the shim tables.  No socket/bind/connect/accept
  shims exist in `src/shims.c` (grep found none), so guest socket
  calls are out of scope; H's HTTP client calls Linux sockets directly
  from host C.
- `src/main.c` (shared, via registration script): `mb_appkit_set_link_ctx`
  and `mb_dispatch_set_link_ctx` are already called around the run;
  Wave 3 requests adding `mb_foundation_io_set_link_ctx(&ctx)` before
  `mb_shims_init()`/`mb_a64_run` and clearing it after the run for the
  guest re-entry helper (section 9).  `tests/programs/agent-h/
  apply_registration.py` does not patch `main.c` in Wave 2.
- TLS: no in-tree TLS/OpenSSL headers or libraries (`ldd`/headers not
  inspected here; no TLS code in `src/`), so HTTPS is deferred and
  needs owner approval before adding a dependency (section DH3.3).
- Build: `Makefile` compiles `$(wildcard src/foundation/*.c)` and
  `$(wildcard src/mb_*.h)`; `src/mb_keyed_archiver.h` is picked up
  without a Makefile edit.  `tests/run.sh` has the agent H hook at
  lines 201-229 (RESULT lines -> PASS + JIT differential) and the
  final `Passed/Failed/Skipped` gate; H's runner
  `tests/programs/agent-h/run-agent-h.sh` builds every
  `agent-h-*.m` with clang `-fobjc-arc` and the agent C
  `objc_msgsend_stub.S`, runs interpreter and JIT, and compares
  output + marker.  Current eight H tests are registered in
  `run-agent-h.sh` `check_test` lines 119-126.

### 2.4 NSKeyedArchiver graph format notes

Reference format implemented in T4 (compatible with Apple's keyed
archive bplist00; matches D's nib object graph inventory):

- Top level: binary property list (`bplist00`) whose root is a dict
  with:
  - `$version`: integer 100000.
  - `$archiver`: string `"NSKeyedArchiver"`.
  - `$top`: dict mapping root/entry keys to UIDs (e.g. `"root"` for
    `+archivedDataWithRootObject:`; nib archives use their own keys).
  - `$objects`: array; index 0 is the string `"$null"`.  Object
    references are bplist UIDs (`0x8`) indexing into `$objects`;
    UID 0 is nil.
- Object encoding in `$objects`:
  - Inline (no class dict): `NSString` → bplist string; `NSNumber` →
    bplist bool/integer/real; `NSDate` → bplist date
    (CFAbsoluteTime, seconds since 2001-01-01 UTC; H adds 978307200 to
    reach NSDate's Unix epoch on decode and subtracts it on encode);
    `NSData` → bplist data.
  - Container: dict with `$class` → UID of a class-info dict, plus:
    - `NSArray` / `NSMutableArray`: `NS.objects` → array of UIDs.
    - `NSDictionary` / `NSMutableDictionary`: `NS.keys` and
      `NS.objects` → arrays of UIDs (same order).
    - `NSMutableString`: `NS.string` → string (immutable strings are
      inline).
    - `NSNull`: `$class` only (H convention; decoder accepts it).
    - `NSValue` special geometry: `NS.special` integer 1 (point),
      2 (size), 3 (rect) and `NS.pointval`/`NS.sizeval`/`NS.rectval`
      string (`"{x, y}"`, `"{w, h}"`, `"{{x, y}, {w, h}}"`); point and
      size decode with `{CGPoint=dd}` / `{CGSize=dd}` type encodings,
      rect with `{CGRect={CGPoint=dd}{CGSize=dd}}` (32 bytes, 4
      doubles).  Generic values: `NS.value` → data of the raw bytes
      and `NS.objCType` → encoding string; decoder also accepts
      generic `$0` type string + `$1` inline number/data.
    - `NSIndexSet`: `NSRangeCount` integer; one range uses
      `NSLocation` + `NSLength`; multiple ranges use `NSRangeData`
      (data of varint location/length pairs, low 7 bits per byte with
      continuation bit 0x80, matching the GNUstep/Apple key names).
  - Custom classes: dict with `$class` → class-info UID plus keys
    written by the class's `encodeWithCoder:` (scalars via
    `encodeBool:`/`encodeInt:`/`encodeInt64:`/`encodeInteger:`/
    `encodeFloat:`/`encodeDouble:` are inline `NSNumber` values;
    `encodeBytes:length:forKey:` is an inline inline `NSData`; nested
    `encodeObject:forKey:` values are UIDs).
- Class-info dict: `$classname` → NSString (the encoded class name)
  and `$classes` → array of class-name strings, first the class then
  its superclasses up to the root.  (Optional `$classhints` is written
  by Apple for some classes; H ignores it.)  `$class` references are
  emitted after the instance entry, matching Apple ordering; the
  decoder does not depend on that order.
- Keys: keys passed to `encode...:forKey:` are used verbatim except a
  leading `$` is escaped by doubling (`"$foo"` → `"$$foo"`); a
  dict/object encoding context has its own generic `$0`, `$1`, ...
  sequence for `encodeObject:` without a key.  Duplicate keys in one
  object are rejected on decode? (last value kept or explicit error;
  T4 decides: explicit corrupt error for duplicate keys in a class
  dict; documented).
- Encoding entry points: `+archivedDataWithRootObject:` encodes the
  object under `"root"` in `$top`; `-initForReadingWithData:` accepts
  any `$top` keys; `+unarchiveObjectWithData:` decodes `"root"` when
  present, else the sole `$top` entry, else nil.
- Limits and errors (DH3.1): bplist00 only, depth 256, 1,048,576
  objects, 64 MiB input; invalid UID/class refs, missing required
  keys, wrong version/archiver, non-dict root and non-bplist00 input
  produce NSError (`NSCocoaErrorDomain`, codes 3840/4864, documented).
  NSKeyedArchiver emits binary only; XML keyed archives are rejected
  on decode (documented).
- Agent D nib loader: D's T1 inventory lists top-level `$version`,
  `$archiver`, `$top`, `$objects`/`$null`, class refs with `$classes`,
  concrete AppKit classes and nib keys (`NSFrame`, `NSWindowStyleMask`,
  `NSBackingStoreType`, `NSTitle`, `NSSubviews`, `NSWindowContent`,
  `NSString`/`NSTextFieldString`, `NSEditable`, `NSDelegate`, `NSAction`,
  `NSTarget`, `NSButtonType`, `NSItems`, `NSSubmenu`, `NSKeyEquivalent`,
  `NSWindowNibName`, `NSWindow`, `NSMessageText`, `NSInformativeText`,
  `NSButtons`, `NSNibConnector`/`NSNibOutletConnector`/
  `NSNibControlConnector` with `NSSource`/`NSDestination`/`NSLabel`/
  `NSKey`).  All of those class dicts have no `initWithCoder:` in D's
  T1, so H returns NSMutableDictionary objects with `"$classname"` and
  the decoded keys; D resolves connector selectors itself through its
  AppKit class tables.  H never calls AppKit code.

---

## 3. T3 export manifest

Published on this branch (T3; declarations only, no implementation):

- `src/mb_foundation_io.h` — Wave 3 additions: class accessors for the
  17 new Foundation breadth classes, constants, C helper declarations,
  `mb_foundation_io_set_link_ctx` / `mb_foundation_io_call_guest`,
  updated `mb_h_io_url_t` layout (instance size change is applied in
  T7 when `ns_url.c` is extended), per-module register prototypes
  under `MB_FOUNDATION_IO_IMPL`.
- `src/mb_keyed_archiver.h` — new header: `NSKeyedArchiver_class`,
  `NSKeyedUnarchiver_class`, `mb_fio_keyed_archive_available`,
  `mb_fio_keyed_unarchive_top`, `mb_fio_keyed_free_top`, and the
  internal T4-T7 declarations under `MB_KEYED_ARCHIVER_IMPL`.

### 3.1 New classes (host classes, superclass `NSObject`)

| Class | Instance size | Class symbols (Mach-O, clang) | Notes |
|---|---:|---|---|
| `NSKeyedArchiver` | 16 | `_OBJC_CLASS_$_NSKeyedArchiver`, `_OBJC_METACLASS_$_NSKeyedArchiver` | keyed archive writer; state pointer |
| `NSKeyedUnarchiver` | 16 | `_OBJC_CLASS_$_NSKeyedUnarchiver`, `_OBJC_METACLASS_$_NSKeyedUnarchiver` | keyed archive reader; state pointer |
| `NSValue` | 32 | `_OBJC_CLASS_$_NSValue`, `_OBJC_METACLASS_$_NSValue` | type string + raw bytes in guest arena |
| `NSIndexSet` | 24 | `_OBJC_CLASS_$_NSIndexSet`, `_OBJC_METACLASS_$_NSIndexSet` | sorted non-overlapping ranges |
| `NSLocale` | 16 | `_OBJC_CLASS_$_NSLocale`, `_OBJC_METACLASS_$_NSLocale` | identifier in guest arena |
| `NSTimeZone` | 24 | `_OBJC_CLASS_$_NSTimeZone`, `_OBJC_METACLASS_$_NSTimeZone` | offset + name in guest arena |
| `NSCalendar` | 16 | `_OBJC_CLASS_$_NSCalendar`, `_OBJC_METACLASS_$_NSCalendar` | Gregorian + timezone object |
| `NSDateComponents` | 72 | `_OBJC_CLASS_$_NSDateComponents`, `_OBJC_METACLASS_$_NSDateComponents` | 8 integer fields |
| `NSDateFormatter` | 16 | `_OBJC_CLASS_$_NSDateFormatter`, `_OBJC_METACLASS_$_NSDateFormatter` | state pointer (pattern/locale/tz/calendar) |
| `NSNumberFormatter` | 16 | `_OBJC_CLASS_$_NSNumberFormatter`, `_OBJC_METACLASS_$_NSNumberFormatter` | state pointer (style/locale/digits) |
| `NSProcessInfo` | 8 | `_OBJC_CLASS_$_NSProcessInfo`, `_OBJC_METACLASS_$_NSProcessInfo` | singleton |
| `NSFileHandle` | 16 | `_OBJC_CLASS_$_NSFileHandle`, `_OBJC_METACLASS_$_NSFileHandle` | fd + closed flag |
| `NSTimer` | 64 | `_OBJC_CLASS_$_NSTimer`, `_OBJC_METACLASS_$_NSTimer` | CFRunLoop timer + target/sel/userInfo/interval |
| `NSURLRequest` | 40 | `_OBJC_CLASS_$_NSURLRequest`, `_OBJC_METACLASS_$_NSURLRequest` | URL/method/body/headers |
| `NSMutableURLRequest` | 40 | `_OBJC_CLASS_$_NSMutableURLRequest`, `_OBJC_METACLASS_$_NSMutableURLRequest` | subclass of `NSURLRequest` |
| `NSURLResponse` | 40 | `_OBJC_CLASS_$_NSURLResponse`, `_OBJC_METACLASS_$_NSURLResponse` | URL/MIME/length/encoding |
| `NSHTTPURLResponse` | 56 | `_OBJC_CLASS_$_NSHTTPURLResponse`, `_OBJC_METACLASS_$_NSHTTPURLResponse` | subclass of `NSURLResponse`; status/headers |
| `NSURLSession` | 8 | `_OBJC_CLASS_$_NSURLSession`, `_OBJC_METACLASS_$_NSURLSession` | singleton |
| `NSURLSessionTask` | 64 | `_OBJC_CLASS_$_NSURLSessionTask`, `_OBJC_METACLASS_$_NSURLSessionTask` | supporting class for data tasks; state/response/error/completion block |

Existing classes extended (no new class symbol):

| Class | Added selectors | Notes |
|---|---|---|
| `NSURL` | `+URLWithString:`, `-absoluteString`, `-scheme`, `-host`, `-port`, `-query` | file methods unchanged; `-path` extended to HTTP path; `-isFileURL` scheme check; T7 updates instance size |
| `NSBundle` | `-pathForResource:ofType:inDirectory:` | localized `en.lproj` pass added to existing `-pathForResource:ofType:` (behavior change, no selector change) |
| `NSRunLoop` | `-addTimer:forMode:` | appended to the C-owned class via `mb_objc_host_add_methods`; existing methods not overridden |
| `NSPropertyListSerialization` | none | existing selectors; all types + options behavior added in T7 |
| `NSJSONSerialization` | none | existing selectors; options behavior added in T7 |

### 3.2 Public C symbols in `mb_foundation_io.h` (Wave 3 additions)

Class accessors: `NSKeyedArchiver_class` (in `mb_keyed_archiver.h`),
`NSKeyedUnarchiver_class` (in `mb_keyed_archiver.h`),
`NSValue_class`, `NSIndexSet_class`, `NSDateFormatter_class`,
`NSNumberFormatter_class`, `NSLocale_class`, `NSTimeZone_class`,
`NSCalendar_class`, `NSDateComponents_class`, `NSProcessInfo_class`,
`NSFileHandle_class`, `NSTimer_class`, `NSURLRequest_class`,
`NSMutableURLRequest_class`, `NSURLResponse_class`,
`NSHTTPURLResponse_class`, `NSURLSession_class`,
`NSURLSessionTask_class`.

Lifecycle/lookup updates (T4-T7): `mb_foundation_io_init` calls the new
per-module register functions; `mb_foundation_io_class_named` returns
the new class objects; `mb_foundation_io_lookup_symbol` maps their
`_OBJC_CLASS_$_`/`_OBJC_METACLASS_$_` symbols (goes through
`mb_foundation_io_class_named`) and the new C helper symbols.

Constants (Apple values): `NSNumberFormatterStyle` enum,
`NSCalendarUnit` flags, `NSURLSessionTaskState` enum,
`NSURLErrorDomain` code enum (`NSURLErrorCancelled` -999,
`NSURLErrorBadURL` -1000, `NSURLErrorTimedOut` -1001,
`NSURLErrorUnsupportedURL` -1002, `NSURLErrorCannotFindHost` -1003,
`NSURLErrorCannotConnectToHost` -1004,
`NSURLErrorNetworkConnectionLost` -1005).

Re-entry helpers (T4-T7):

- `mb_foundation_io_set_link_ctx(void *link_ctx)` — main.c hook.
- `mb_foundation_io_call_guest(fn, x0, x1, x2, x3, &ret)` — runs a
  guest ARM64 function (custom NSCoding callbacks, URLSession block
  completes, NSTimer target selectors) on a copied link context with a
  fake `MB_ENTRY_UNIXTHREAD` image, LR = `MB_SHIM_RETURN_PC`; returns
  1 on success.  (D's `mb_appkit_call_guest_fn` pattern; H owns its
  copy, D is not linked.)

### 3.3 Selectors and type encodings (new host IMPs)

Conventions match agent C's Foundation and the guest stub: self `@0`,
sel `:8`, integer/pointer args in the next x registers, `BOOL` as `c`,
`double` in d0 and `double` returns as `d` return type; at most four
user arguments after self/sel, plus FP args in the d0-d7 snapshot.

| Class | Selector | Encoding | IMP notes |
|---|---|---|---|
| NSKeyedArchiver | `+archivedDataWithRootObject:` | `@24@0:8@16` | binary keyed archive |
| NSKeyedArchiver | `-init` | `@16@0:8` | returns self; lazy state |
| NSKeyedArchiver | `-initRequiringSecureCoding:` | `@20@0:8c16` | returns self |
| NSKeyedArchiver | `-setRequiresSecureCoding:` / `-requiresSecureCoding` | `v20@0:8c16` / `c16@0:8` | flag |
| NSKeyedArchiver | `-encodeObject:forKey:` | `v32@0:8@16@24` | Foundation inline or `encodeWithCoder:` |
| NSKeyedArchiver | `-encodeBool:forKey:` | `v28@0:8c16@20` | inline NSNumber |
| NSKeyedArchiver | `-encodeInt:forKey:` | `v28@0:8i16@20` | inline NSNumber |
| NSKeyedArchiver | `-encodeInt64:forKey:` | `v32@0:8q16@24` | inline NSNumber |
| NSKeyedArchiver | `-encodeInteger:forKey:` | `v32@0:8q16@24` | inline NSNumber |
| NSKeyedArchiver | `-encodeFloat:forKey:` | `v28@0:8f16@20` | inline NSNumber |
| NSKeyedArchiver | `-encodeDouble:forKey:` | `v32@0:8d16@24` | FP snapshot d[0] |
| NSKeyedArchiver | `-encodeBytes:length:forKey:` | `v40@0:8*16Q24@32` | inline NSData |
| NSKeyedArchiver | `-finishEncoding` | `v16@0:8` | builds `$version`/`$archiver`/`$top`/`$objects` |
| NSKeyedArchiver | `-encodedData` | `@16@0:8` | NSData (binary plist) |
| NSKeyedArchiver | `-allowsKeyedCoding` | `c16@0:8` | 1 |
| NSKeyedUnarchiver | `+unarchiveObjectWithData:` | `@24@0:8@16` | root/sole `$top` |
| NSKeyedUnarchiver | `-initForReadingWithData:` | `@24@0:8@16` | validates archive; nil on error |
| NSKeyedUnarchiver | `-decodeObjectForKey:` | `@24@0:8@16` | nil on missing/UID 0 |
| NSKeyedUnarchiver | `-containsValueForKey:` | `c24@0:8@16` | key present (even nil/UID 0) |
| NSKeyedUnarchiver | `-decodeBoolForKey:` | `c24@0:8@16` | NSNumber boolValue |
| NSKeyedUnarchiver | `-decodeInt32ForKey:` | `i24@0:8@16` | NSNumber intValue |
| NSKeyedUnarchiver | `-decodeInt64ForKey:` | `q24@0:8@16` | NSNumber longLongValue |
| NSKeyedUnarchiver | `-decodeFloatForKey:` | `f24@0:8@16` | NSNumber floatValue |
| NSKeyedUnarchiver | `-decodeDoubleForKey:` | `d24@0:8@16` | NSNumber doubleValue |
| NSKeyedUnarchiver | `-decodeIntegerForKey:` | `q24@0:8@16` | NSNumber longLongValue |
| NSKeyedUnarchiver | `-decodeBytesForKey:returnedLength:` | `*32@0:8@16^Q24` | NSData bytes/len |
| NSKeyedUnarchiver | `-decodeObjectOfClass:forKey:` | `@32@0:8#16@24` | allowed-class check |
| NSKeyedUnarchiver | `+unarchivedObjectOfClass:fromData:error:` | `@40@0:8#16@24^@32` | secure decode entry |
| NSKeyedUnarchiver | `+unarchivedObjectOfClasses:fromData:error:` | `@40@0:8@16@24^@32` | class list entry |
| NSKeyedUnarchiver | `-setRequiresSecureCoding:` / `-requiresSecureCoding` | `v20@0:8c16` / `c16@0:8` | flag |
| NSKeyedUnarchiver | `-finishDecoding` | `v16@0:8` | clears state |
| NSKeyedUnarchiver | `-allowsKeyedCoding` | `c16@0:8` | 1 |
| NSKeyedUnarchiver | `+setClass:forClassName:` | `v32@0:8#16@24` | class map |
| NSKeyedUnarchiver | `+classForClassName:` | `#24@0:8@16` | class map lookup |
| NSValue | `+valueWithBytes:objCType:` | `@32@0:8*16*24` | copies bytes into guest arena |
| NSValue | `+valueWithPointer:` | `@24@0:8*16` | pointer value |
| NSValue | `+valueWithRange:` | `@40@0:8QQ16` | NSRange in x2/x3 |
| NSValue | `-getValue:` | `v24@0:8^v16` | copies raw bytes out |
| NSValue | `-objCType` | `*16@0:8` | encoding string |
| NSValue | `-pointerValue` | `*16@0:8` | pointer value |
| NSValue | `-isEqual:` | `c24@0:8@16` | type + bytes |
| NSIndexSet | `+indexSet` | `@16@0:8` | empty |
| NSIndexSet | `+indexSetWithIndex:` | `@24@0:8Q16` | one index |
| NSIndexSet | `+indexSetWithIndexesInRange:` | `@40@0:8QQ16` | NSRange in x2/x3 |
| NSIndexSet | `-count` | `Q16@0:8` | total indexes |
| NSIndexSet | `-containsIndex:` | `c24@0:8Q16` | membership |
| NSIndexSet | `-firstIndex` | `Q16@0:8` | NSNotFound when empty |
| NSIndexSet | `-lastIndex` | `Q16@0:8` | NSNotFound when empty |
| NSIndexSet | `-isEqualToIndexSet:` | `c24@0:8@16` | range equality |
| NSDateFormatter | `-init` | `@16@0:8` | defaults en_US_POSIX/UTC/Gregorian |
| NSDateFormatter | `-setDateFormat:` / `-dateFormat` | `v24@0:8@16` / `@16@0:8` | pattern |
| NSDateFormatter | `-setLocale:` / `-locale` | `v24@0:8@16` / `@16@0:8` | locale |
| NSDateFormatter | `-setTimeZone:` / `-timeZone` | `v24@0:8@16` / `@16@0:8` | timezone |
| NSDateFormatter | `-setCalendar:` / `-calendar` | `v24@0:8@16` / `@16@0:8` | calendar |
| NSDateFormatter | `-stringFromDate:` | `@24@0:8@16` | ICU-lite pattern |
| NSDateFormatter | `-dateFromString:` | `@24@0:8@16` | strict parse |
| NSNumberFormatter | `-init` | `@16@0:8` | defaults |
| NSNumberFormatter | `-setNumberStyle:` / `-numberStyle` | `v24@0:8q16` / `q16@0:8` | style |
| NSNumberFormatter | `-setLocale:` / `-locale` | `v24@0:8@16` / `@16@0:8` | locale |
| NSNumberFormatter | `-setUsesGroupingSeparator:` / `-usesGroupingSeparator` | `v20@0:8c16` / `c16@0:8` | grouping |
| NSNumberFormatter | `-setMinimumFractionDigits:` / `-minimumFractionDigits` | `v20@0:8q16` / `q16@0:8` | fraction bounds |
| NSNumberFormatter | `-setMaximumFractionDigits:` / `-maximumFractionDigits` | `v20@0:8q16` / `q16@0:8` | fraction bounds |
| NSNumberFormatter | `-setMinimumIntegerDigits:` / `-minimumIntegerDigits` | `v20@0:8q16` / `q16@0:8` | integer bounds |
| NSNumberFormatter | `-setMaximumIntegerDigits:` / `-maximumIntegerDigits` | `v20@0:8q16` / `q16@0:8` | integer bounds |
| NSNumberFormatter | `-stringFromNumber:` | `@24@0:8@16` | decimal output |
| NSNumberFormatter | `-numberFromString:` | `@24@0:8@16` | strict decimal parse |
| NSLocale | `+currentLocale` | `@16@0:8` | env-derived or en_US_POSIX |
| NSLocale | `+localeWithLocaleIdentifier:` | `@24@0:8@16` | table/fallback |
| NSLocale | `-localeIdentifier` | `@16@0:8` | identifier |
| NSLocale | `-objectForKey:` | `@24@0:8@16` | symbol keys only |
| NSTimeZone | `+timeZoneWithName:` | `@24@0:8@16` | UTC/GMT fixed offsets |
| NSTimeZone | `+timeZoneForSecondsFromGMT:` | `@24@0:8q16` | ±18 h |
| NSTimeZone | `+systemTimeZone` / `+localTimeZone` | `@16@0:8` | TZ env or UTC |
| NSTimeZone | `-name` | `@16@0:8` | GMT±HHMM |
| NSTimeZone | `-secondsFromGMT` | `q16@0:8` | fixed offset |
| NSTimeZone | `-isDaylightSavingTime` | `c16@0:8` | 0 |
| NSTimeZone | `-isEqualToTimeZone:` | `c24@0:8@16` | offsets equal |
| NSCalendar | `+currentCalendar` | `@16@0:8` | Gregorian, current tz |
| NSCalendar | `+calendarWithIdentifier:` | `@24@0:8@16` | "gregorian" only |
| NSCalendar | `-timeZone` / `-setTimeZone:` | `@16@0:8` / `v24@0:8@16` | tz |
| NSCalendar | `-components:fromDate:` | `@32@0:8Q16@24` | units mask |
| NSCalendar | `-dateFromComponents:` | `@24@0:8@16` | strict fields |
| NSDateComponents | `-setYear:` / `-year` | `v20@0:8q16` / `q16@0:8` | fields |
| NSDateComponents | `-setMonth:` / `-month` | `v20@0:8q16` / `q16@0:8` | fields |
| NSDateComponents | `-setDay:` / `-day` | `v20@0:8q16` / `q16@0:8` | fields |
| NSDateComponents | `-setHour:` / `-hour` | `v20@0:8q16` / `q16@0:8` | fields |
| NSDateComponents | `-setMinute:` / `-minute` | `v20@0:8q16` / `q16@0:8` | fields |
| NSDateComponents | `-setSecond:` / `-second` | `v20@0:8q16` / `q16@0:8` | fields |
| NSDateComponents | `-weekday` | `q16@0:8` | 1 = Sunday |
| NSProcessInfo | `+processInfo` | `@16@0:8` | singleton |
| NSProcessInfo | `-arguments` | `@16@0:8` | NSArray of NSString |
| NSProcessInfo | `-environment` | `@16@0:8` | NSDictionary of NSString |
| NSProcessInfo | `-processName` | `@16@0:8` | basename argv[0] |
| NSProcessInfo | `-processIdentifier` | `i16@0:8` | getpid |
| NSFileHandle | `+fileHandleForReadingAtPath:` | `@24@0:8@16` | open O_RDONLY |
| NSFileHandle | `+fileHandleForWritingAtPath:` | `@24@0:8@16` | open O_WRONLY\|O_TRUNC |
| NSFileHandle | `-fileDescriptor` | `i16@0:8` | fd |
| NSFileHandle | `-readDataOfLength:` | `@24@0:8Q16` | NSData (may be empty) |
| NSFileHandle | `-readDataToEndOfFile` | `@16@0:8` | NSData |
| NSFileHandle | `-writeData:` | `v24@0:8@16` | writes bytes |
| NSFileHandle | `-seekToFileOffset:` | `v24@0:8Q16` | lseek |
| NSFileHandle | `-offsetInFile` | `Q16@0:8` | lseek(0, SEEK_CUR) |
| NSFileHandle | `-closeFile` | `v16@0:8` | close fd; invalid after |
| NSTimer | `+timerWithTimeInterval:target:selector:userInfo:repeats:` | `@56@0:8d16@24:32@40c48` | d0 interval; x2..x5 |
| NSTimer | `+scheduledTimerWithTimeInterval:target:selector:userInfo:repeats:` | `@56@0:8d16@24:32@40c48` | adds to current run loop |
| NSTimer | `-fire` | `v16@0:8` | direct callback |
| NSTimer | `-invalidate` | `v16@0:8` | removes + invalidates |
| NSTimer | `-isValid` | `c16@0:8` | validity |
| NSTimer | `-timeInterval` | `d16@0:8` | interval |
| NSTimer | `-userInfo` | `@16@0:8` | userInfo |
| NSRunLoop | `-addTimer:forMode:` | `v32@0:8@16@24` | added selector only |
| NSURL | `+URLWithString:` | `@24@0:8@16` | scheme://host[:port]/path?query |
| NSURL | `-absoluteString` | `@16@0:8` | reconstructed URL |
| NSURL | `-scheme` | `@16@0:8` | scheme or nil |
| NSURL | `-host` | `@16@0:8` | host or nil |
| NSURL | `-port` | `@16@0:8` | NSNumber or nil |
| NSURL | `-query` | `@16@0:8` | query or nil |
| NSURLRequest | `+requestWithURL:` | `@24@0:8@16` | method GET |
| NSURLRequest | `-URL` | `@16@0:8` | retained URL |
| NSURLRequest | `-HTTPMethod` | `@16@0:8` | default "GET" |
| NSURLRequest | `-HTTPBody` | `@16@0:8` | NSData or nil |
| NSURLRequest | `-allHTTPHeaderFields` | `@16@0:8` | NSDictionary or nil |
| NSURLRequest | `-valueForHTTPHeaderField:` | `@24@0:8@16` | case-insensitive |
| NSMutableURLRequest | `-setURL:` | `v24@0:8@16` | mutate |
| NSMutableURLRequest | `-setHTTPMethod:` | `v24@0:8@16` | mutate |
| NSMutableURLRequest | `-setHTTPBody:` | `v24@0:8@16` | mutate |
| NSMutableURLRequest | `-setValue:forHTTPHeaderField:` | `v32@0:8@16@24` | mutate |
| NSURLResponse | `-URL` | `@16@0:8` | response URL |
| NSURLResponse | `-MIMEType` | `@16@0:8` | header Content-Type or nil |
| NSURLResponse | `-expectedContentLength` | `q16@0:8` | Content-Length or -1 |
| NSURLResponse | `-textEncodingName` | `@16@0:8` | charset or nil |
| NSHTTPURLResponse | `-statusCode` | `q16@0:8` | parsed status |
| NSHTTPURLResponse | `-allHeaderFields` | `@16@0:8` | NSDictionary |
| NSHTTPURLResponse | `-valueForHTTPHeaderField:` | `@24@0:8@16` | case-insensitive |
| NSURLSession | `+sharedSession` | `@16@0:8` | singleton |
| NSURLSession | `-dataTaskWithURL:completionHandler:` | `@48@0:8@16@?24` | block in x3 |
| NSURLSession | `-dataTaskWithRequest:completionHandler:` | `@48@0:8@16@?24` | block in x3 |
| NSURLSessionTask | `-resume` | `v16@0:8` | synchronous exchange |
| NSURLSessionTask | `-cancel` | `v16@0:8` | cancel before resume |
| NSURLSessionTask | `-state` | `q16@0:8` | task state |
| NSURLSessionTask | `-response` | `@16@0:8` | response or nil |
| NSURLSessionTask | `-error` | `@16@0:8` | error or nil |
| NSBundle | `-pathForResource:ofType:inDirectory:` | `@40@0:8@16@24@32` | inDirectory in x4 |

ABI notes: every new host IMP has at most four user arguments after
self/sel plus one `double` (in d0) for `NSTimer`'s interval and
`float`/`double` scalar encoding; `NSValue +valueWithRange:` and
`NSIndexSet +indexSetWithIndexesInRange:` pass `{QQ}` in x2/x3
(AAPCS64); completion-handler blocks are passed as a block pointer in
x3 and invoked at offset +16 with x0=block, x1=data, x2=response,
x3=error (guest target classes are re-entered through
`mb_foundation_io_call_guest`).  Guest-visible bytes (strings, data,
URL components, value bytes, bundle paths, error messages) are
allocated from `mb_objc_guest_alloc`; per-object state lives in the
guest arena so no per-class cleanup hook is needed (agent C's
`mb_objc_object_cleanup` is not edited).  Existing host classes on
this list (NSURL, NSBundle, NSRunLoop, NSPropertyListSerialization,
NSJSONSerialization) keep their Wave 2 class pairs; only new selectors
are added through `mb_objc_host_add_methods` on the existing class
pointer (NSRunLoop is the only C-owned class extended this way).

### 3.4 Agent D nib-loader contract (T3 note)

- D can include `src/mb_keyed_archiver.h` behind `__has_include`:
  ```c
  #if __has_include("mb_keyed_archiver.h")
  #include "mb_keyed_archiver.h"
  #define MB_APPKIT_HAS_H_KEYED_ARCHIVE 1
  #else
  #define MB_APPKIT_HAS_H_KEYED_ARCHIVE 0
  #endif
  ```
  and implement `mb_appkit_nib_available()` as
  `#if MB_APPKIT_HAS_H_KEYED_ARCHIVE` `mb_fio_keyed_archive_available()`
  `#else 0 #endif`.  `mb_appkit_nib_available()` still returns 0 on
  main 054dec2 (H's implementation is not in main yet) and on this
  branch until T4/T9; D's T9/T11 nib tests remain attributed to H.
- D calls `mb_fio_keyed_unarchive_top(bytes, len, &keys, &objects,
  &count, &err)` after reading the nib file; keys/objects are +1 and
  freed with `mb_fio_keyed_free_top(keys, objects, count)`.
- For each top-level object: `NSDictionary`/`NSMutableDictionary`,
  `NSArray`/`NSMutableArray`, `NSString`/`NSMutableString`, `NSData`,
  `NSNumber`, `NSDate`, `NSValue`, `NSIndexSet`, `NSNull` are H's
  Foundation objects; a class dict for D's AppKit classes is returned
  as an `NSMutableDictionary` with its decoded keys plus
  `"$classname"` (NSString) and no `$class` entry.  D resolves the
  class name to its AppKit class, builds the object, applies keys
  (`NSFrame` NSValue → `-getValue:` 32-byte rect, `NSTitle`,
  `NSSubviews`, `NSAction`/`NSTarget`, connectors, etc.) and resolves
  connector selectors through its own AppKit tables.  Unknown selectors
  remain D's explicit errors.
- H makes no AppKit calls, no nib loading and no claim that D's
  `mb_nib_load_named`/`mb_nib_load_path` work before D's T9 lands.
  The format is H's authoritative keyed archive format (section 2.4);
  D's hand-built fixtures must use it (`$version` 100000, `$archiver`
  "NSKeyedArchiver", `$top`/`$objects`, UIDs, `$classname`/`$classes`,
  `NSFrame` as NSValue rect: `$class` NSValue, `NS.special` 3,
  `NS.rectval` `"{{x, y}, {w, h}}"`).
- C-level alternative for D: `mb_h_io_data_get`, `mb_h_io_array_get`,
  `mb_h_io_dict_lookup`, `mb_h_io_cstr_obj`, `mb_h_io_nsstring_cstr`,
  `mb_h_io_call_instance` are already public in `mb_foundation_io.h`;
  no D header is edited by H.

---

## 4. Design summary

- **Keyed archiving (T4):** H-owned bplist00 reader/writer in
  `ns_keyed_archiver.c`/`ns_keyed_unarchiver.c` preserves the UID
  kind and null; archive state lives in the guest arena.  Encoder:
  object table (UID = index in `$objects`, `$null` at 0), inline
  Foundation types, class-info dicts with `$classname`/`$classes`,
  `encodeWithCoder:` through host dispatch or guest re-entry,
  `finishEncoding` builds `$version`/`$archiver`/`$top`/`$objects`
  and emits bplist00.  Decoder: validates the top dict, memoizes
  decoded objects by UID (cycles shared), inline Foundation objects,
  class dicts: Foundation native classes; custom class with
  `initWithCoder:` instantiated and decoded; else
  `NSMutableDictionary` + `"$classname"`.  Error policy: explicit
  NSError (NSCocoaErrorDomain 3840/4864) for every corrupt/unsupported
  archive; `-initForReadingWithData:` returns nil on invalid data;
  `+unarchiveObjectWithData:` returns nil.  `NSSecureCoding` minimal
  as in DH3.1.  NSKeyedArchiver and NSKeyedUnarchiver are host
  classes with `NSObject` superclass, 16-byte state pointer; added
  selectors listed in section 3.3.
- **NSValue / NSIndexSet (T4):** NSValue stores an encoding string
  and raw bytes (guest arena), supports scalar/pointer and geometry
  type encodings via a small ObjC type-size walker (AAPCS64 natural
  alignment), `getValue:`, `objCType`, `pointerValue`, equality;
  NSIndexSet stores sorted non-overlapping `{location, length}`
  ranges in guest arena and exposes count/contains/first/last/equality;
  both are keyed-archive native types (section 2.4).
- **Formatters and calendar data (T5):** own ICU-lite date pattern
  engine (supported letters listed in DH3.2; unknown letters → nil),
  own decimal number formatter with integer rounding (no host
  `snprintf` locale dependence), built-in locale symbol table
  (`en_US`, `en_US_POSIX`, `en_GB`, `de_DE`, `fr_FR`), fixed-offset
  NSTimeZone (`UTC`/`GMT`/`GMT±HHMM`, no zoneinfo/DST), Gregorian
  NSCalendar with strict civil-date validation and NSDateComponents.
  Calendar math converts Unix epoch seconds to civil UTC fields with
  the calendar offset using an integer days algorithm (leap-year
  rules), so it is deterministic across hosts.
- **NSProcessInfo / NSFileHandle / NSTimer / NSRunLoop (T6):**
  NSProcessInfo reads `_NXArgc`/`_NXArgv` through `mb_shim_lookup`
  (data-symbol address) and `environ`; NSFileHandle wraps a host fd
  (`open`/`read`/`write`/`lseek`/`close`) and returns NSData;
  NSTimer uses D's CFRunLoopTimer host API with guest target
  re-entry; NSRunLoop adds only `-addTimer:forMode:` to C's existing
  class.
- **URLSession plain HTTP (T7):** NSURL gains `URLWithString:` and
  HTTP components (layout extended; registration instance size
  updated); NSURLRequest/NSMutableURLRequest/NSURLResponse/
  NSHTTPURLResponse/NSURLSession/NSURLSessionTask implement a
  synchronous GET/HEAD/POST over Linux sockets (`getaddrinfo`,
  `poll` 10 s, `Connection: close`), Content-Length or EOF bodies,
  chunked as explicit error, completion handler invoked before
  `-resume` returns; no TLS, no redirects/cookies/cache, no async.
- **Bundle localization + serialization options (T7):** NSBundle
  `en.lproj` pass + `inDirectory:`; NSPropertyListSerialization
  all Foundation plist types (binary null/UID via H reader) and
  mutable-container/leaves options; NSJSONSerialization reading/
  writing options (mutable containers/leaves, allow fragments,
  pretty-printed, sorted keys).  H's bplist00 reader replaces the D
  parser path in `ns_plist.c` (the isolated `MB_CF_IMPL` access is
  removed).
- **Guest re-entry (T4/T6/T7):** `mb_foundation_io_set_link_ctx` is
  installed in `main.c` by the registration script; `mb_foundation_io_
  call_guest()` copies the link context, builds an
  `MB_ENTRY_UNIXTHREAD` fake image with x0..x3 and
  `MB_SHIM_RETURN_PC`, and calls `mb_a64_run`; fails (returns 0)
  when the link context is absent (documented; tests run after the
  registration script).

---

## 5. Implementation files | lines (T4-T8 implemented)

Branch tree (all additions/edits are in agent H-owned files and the H
registration script; no A/B/C/D/E/F/G/I file is edited):

- `src/mb_foundation_io.h` — 452 lines: Wave 3 class accessors,
  constants, link-ctx helpers, register prototypes, extended URL
  mirror and internal helpers.
- `src/mb_keyed_archiver.h` — 140 lines: new keyed archiver header
  (classes, C helper API, D nib contract helpers, internal bnode
  declarations).
- `src/foundation/ns_keyed_archiver.c` — 1847 lines: bplist00 reader/
  writer, NSKeyedArchiver class, shared archive helpers and guest
  re-entry trampoline.
- `src/foundation/ns_keyed_unarchiver.c` — 1057 lines: NSKeyedUnarchiver
  class, native Foundation decode, custom `initWithCoder:` guest
  callback, dictionary fallback and NSSecureCoding surface.
- `src/foundation/ns_value.c` — 357 lines: NSValue + ObjC type-size
  walker.
- `src/foundation/ns_index_set.c` — 248 lines: NSIndexSet.
- `src/foundation/ns_locale.c` — 224 lines: NSLocale + built-in table.
- `src/foundation/ns_timezone.c` — 205 lines: NSTimeZone fixed offsets.
- `src/foundation/ns_calendar.c` — 302 lines: NSCalendar +
  NSDateComponents + civil-date math.
- `src/foundation/ns_date_formatter.c` — 693 lines: ICU-lite pattern
  engine + NSDateFormatter.
- `src/foundation/ns_number_formatter.c` — 416 lines:
  NSNumberFormatter.
- `src/foundation/ns_process_info.c` — 213 lines: NSProcessInfo.
- `src/foundation/ns_file_handle.c` — 243 lines: NSFileHandle.
- `src/foundation/ns_timer.c` — 248 lines: NSTimer + CFRunLoop callout.
- `src/foundation/ns_runloop_additions.c` — 46 lines: NSRunLoop
  `addTimer:forMode:`.
- `src/foundation/ns_url_session.c` — 1062 lines: NSURLRequest/
  NSMutableURLRequest/NSURLResponse/NSHTTPURLResponse/NSURLSession/
  NSURLSessionTask + host HTTP client.
- `src/foundation/ns_url.c` — 312 lines (Wave 2 file edited):
  URLWithString:, components, extended layout/instance size, existing
  file methods preserved.
- `src/foundation/ns_bundle.c` — 281 lines (Wave 2 file edited):
  en.lproj pass + pathForResource:ofType:inDirectory:.
- `src/foundation/ns_plist.c` — 1857 lines (Wave 2 file edited): H
  bplist00 reader path (null/UID/sets), NSNull, options; D's CF parse
  kept as fallback (single MB_CF_IMPL access remains used).
- `src/foundation/ns_json.c` — 992 lines (Wave 2 file edited):
  reading/writing options.
- `src/foundation/ns_file_manager.c` — 1114 lines (Wave 2 file edited):
  Wave 3 registration/lookup tables and `mb_h_io_add_methods`.
- `tests/programs/agent-h/foundation_io_test.h` — 422 lines (edited):
  ObjC declarations for the new classes/constants.
- `tests/programs/agent-h/agent-h-*.m` — 12 new tests, 1,229 lines
  total: keyed-archive 182, keyed-unarchive-data 120, dateformatter
  100, numberformatter 92, locale 81, timezone 62, calendar 93,
  processinfo 45, filehandle 65, timer 103, urlsession-http 185,
  bundle-lproj 101.
- `tests/programs/agent-h/http_fixture.py` — 73 lines (new): loopback
  HTTP fixture.
- `tests/programs/agent-h/run-agent-h.sh` — 210 lines (edited):
  `-fblocks`, Wave 3 gate, HTTP fixture start, bundle `en.lproj`
  fixtures, 12 new `check_test` lines.
- `tests/programs/agent-h/apply_registration.py` — 431 lines (edited):
  `main.c` link-ctx hook + Wave 3 documentation blocks; composition-safe
  and idempotent.
- `tests/programs/agent-h/WAVE3_DESIGN.md` — this document (updated
  with implementation and results).
- Branch-local workflow (used for the section 7 run, deleted before the
  PR head so the PR diff adds no workflow): registration,
  gcc/clang `-Werror` compile, ObjCApp/TestApp/Xvfb, full
  `tests/run.sh`, plain-main and base re-validation.

The tree compiles clean under `-std=gnu11 -O2 -g -Wall -Wextra -Werror
-Wno-unused-parameter` with both gcc and clang.  Guest tests run in
interpreter and JIT modes with identical output; no host malloc leak is
left by the new code (bnode trees and HTTP bodies are freed, state and
guest-visible buffers live in the guest arena, the timer is invalidated,
blocks are not copied).

---

## 6. Tests + diff results (T8 complete)

Twelve new ObjC guest tests (compiled with clang `-fobjc-arc -fblocks`,
run through the agent C dispatch stub in interpreter and JIT modes with
identical output required; each prints `OK <name>`):

1. `agent-h-keyed-archive` — archives a Foundation graph
   (dict/array/string/number bool+int+double/data/null/NSValue
   CGRect/NSIndexSet/custom `HTKeyedModel` with `+supportsSecureCoding`,
   shared array reference); checks `bplist00` magic, `$version` 100000,
   `$archiver`, `$top`/`$objects`, full round-trip of every value,
   in-place `-initForWritingWithMutableData:`, corrupt data → nil,
   `+unarchivedObjectOfClass:` success and wrong-class error, plain
   `NSObject` root → nil.
2. `agent-h-keyed-unarchive-data` — `mb_fio_keyed_archive_available()`
   is 1; `mb_fio_keyed_unarchive_top()` returns `$top` keys/objects
   (guest-visible arena arrays) for a `root` archive and a multi-key
   `-init` archive; shared reference identity through
   `-unarchiveObjectWithData:`; corrupt archive returns 0 + NSError
   with NULL arrays; `mb_fio_keyed_free_top` releases.
3. `agent-h-dateformatter` — patterns `yyyy-MM-dd HH:mm:ss`,
   `MMM d, yyyy`, fraction `SSS`, quoted literals, `z`/`Z`, +0530
   timezone conversion, unknown `QQ` → nil, trailing/invalid dates
   → nil.
4. `agent-h-numberformatter` — decimal style with en_US/de_DE
   separators and grouping, rounding half-away (0 fraction digits),
   negative values, NoStyle, other styles nil, parse round-trips,
   invalid strings and 2^53 → nil.
5. `agent-h-locale` — en_US/en_US_POSIX/de_DE/en_GB symbols, unknown
   identifier fallback, `currentLocale` deterministic, invalid
   identifier nil.
6. `agent-h-timezone` — UTC/GMT name, `GMT±HHMM`/`UTC+HH:MM`, seconds
   offsets, equality, invalid names/offsets nil, system/local zone UTC
   default.
7. `agent-h-calendar` — Gregorian components/date round-trips, leap
   year, weekday, invalid month/day/hour nil, identifier check, +0530
   offset conversion.
8. `agent-h-processinfo` — singleton, processName basename,
   processIdentifier > 0, arguments from `_NXArgv`, environment has
   `MB_AGENT_H_ENV=1` (packed guest-arena strings).
9. `agent-h-filehandle` — write/read temp file, offsets, seek,
   readDataOfLength/ToEndOfFile, close invalidates fd, missing file nil.
10. `agent-h-timer` — properties, `-fire` guest target callback,
    one-shot invalidates, repeating stays valid until `-invalidate`,
    scheduled timer + NSRunLoop `addTimer:forMode:`, negative interval
    nil.
11. `agent-h-urlsession-http` — loopback HTTP fixture: URL parsing,
    sharedSession singleton, synchronous GET/HEAD/POST completion via
    block, 200/404 status, headers/body/MIMEType, task state/response/
    error, https → NSURLErrorUnsupportedURL, cancel-before-resume →
    NSURLErrorCancelled.
12. `agent-h-bundle-lproj` — runner-prepared `en.lproj` fixture:
    localized preference, plain resource, `inDirectory:@"sub"`,
    sub/en.lproj preference, missing nil, `..` and absolute directory
    rejected.

Existing eight H tests stay green (file-ops, plist-xml, plist-binary,
json, userdefaults, bundle, date, regex) — binary plist test parses
through H's bplist00 reader first (D's CF parser kept as fallback).
Parser/date/regex/etc. tests in `tests/programs/agent-c/`,
`tests/programs/agent-d/` (nib tests gated behind their signoff),
`tests/programs/agent-e/`, `tests/programs/agent-f/`,
`tests/programs/agent-g/`, `tests/programs/agent-i/` are re-run
unchanged by `tests/run.sh`.

Diff results: the branch diff versus main `054dec2` is additions/edits
to agent H-owned files only (section 5 list) plus
`tests/programs/agent-h/apply_registration.py`; no A/B/C/D/E/F/G/I file
is modified.  Attribution: `agent-h-timer` and `agent-h-processinfo`
use D's CF/loader data surfaces (`CFRunLoopTimer*` host API,
`_NXArgc`/`_NXArgv`/`_environ`); `agent-h-urlsession-http` uses Linux
sockets and the runner fixture (not C/A); `agent-h-keyed-unarchive-data`
and `agent-h-keyed-archive` cover D's nib contract without calling
D AppKit; no A-dependent by-value CG or C-dependent KVC/KVO/
NSInvocation paths are used.

---

## 7. CI result (branch-local): passed

- Baseline on main `054dec2` (Wave 2 merged): `Passed: 302  Failed: 0
  Skipped: 0`, 107 comparisons (H Wave 2: `agent-h` 8 tests, 16 PASS
  lines + 8 JIT differential checks).
- Branch `feat/agent-h-wave-3` (registered tree, commit `448b1d1`,
  branch-local workflow run on GitHub Actions, job `157364630378`,
  run `50973589542`, 3m 17s): `Passed: 326  Failed: 0  Skipped: 0`,
  119 comparisons.  Wave 3 gate met: `>= 326 PASS / >= 119 comparisons`
  (302 + N_H / 107 + M_H with N_H = 24 new PASS lines — 12 new tests ×
  2 (test + JIT differential) — and M_H = 12 new comparisons; agent H
  suite now 20 tests total, 40 PASS lines of which 24 are new).
- Same branch job also passed: registration `--check` → apply →
  `--check` (`would patch` 0) → second apply (no `patched ` lines) on
  the branch tree; stub-marker grep 0; gcc and clang `-Werror` compiles;
  ObjCApp/agent-d tests/TestApp.app builds; Xvfb + full `tests/run.sh`.
- Registration idempotency on plain main `054dec2` passed in the same
  job (`--check` → apply → `--check` → second apply, no changes,
  `main` verified at `054dec2`).
- Re-validation on main `054dec2` with the Wave 1+2 registration
  scripts and the H Wave 3 files copied in: `Passed: 326  Failed: 0
  Skipped: 0` (same 119 comparisons; plain main with the Wave 1+2
  scripts only stays 302/107).  No shared A/B/C/D/E/F/G/I file is
  deleted or edited outside `apply_registration.py`; PR #7 is not
  touched; the temporary branch workflow
  `.github/workflows/agent-h-wave-3.yml` is deleted before the PR head.
- PR #32 checks (commit `2956af1`, vs `main` `054dec2`): **15/15
  passed** — 10 build-and-test matrix jobs (ubuntu 22.04/24.04,
  debian 12/13, archlinux × gcc/clang; ~51-68 s each), ASan+UBSan
  (gcc, ubuntu 24.04; 1m 3s), Clang + LLVM ARM64 Mach-O programs
  (2m 23s), ShellCheck + Python syntax (11 s), cppcheck +
  warnings-as-errors (1m 13s), Build release artifacts (x86-64)
  (1m 19s).  On the unregistered PR tree the Wave 3 tests are gated
  off by `run-agent-h.sh`, so shared `ci.yml` keeps its strict
  302/107 assertions; registered-tree numbers remain 326/119 as
  recorded above.

---

## 8. Known gaps

- TLS/HTTPS deferred: plain HTTP only; no TLS library in tree and no
  OpenSSL/TLS addition without owner approval.  `https://` URLs return
  `NSURLErrorUnsupportedURL`.
- Formatter locale subset: built-in `en_US`/`en_US_POSIX`/`en_GB`/
  `de_DE`/`fr_FR` symbols only; no host locale files, no timezone
  database/DST, no preferred-localization tables, English month/
  weekday/AM-PM names only; date patterns are an ICU-lite subset,
  unknown pattern letters yield nil; `dateStyle`/`timeStyle` not
  implemented.
- Nib loading is D's: H provides the keyed unarchiver graph and
  D-contract C API; `NSKeyedUnarchiver` does not instantiate AppKit
  classes without `initWithCoder:`, and D's `mb_nib_load_named/
  path`/`mb_appkit_nib_available()` remain D's T9.  H makes no nib
  claim.
- KVC/KVO/`NSNotificationCenter`/`NSInvocation`/`NSMutableData`/
  `NSSet`/`NSDateFormatter` styles are not implemented (agent C's
  job or out of ticket); NSNumber has no unsigned long long
  constructor (values > INT64_MAX go through double, documented).
- Keyed archives: binary bplist00 only; no XML keyed archives, no
  bplist15/16, no streaming, no `NSKeyedArchiverDelegate`/
  `NSKeyedUnarchiverDelegate`, no non-keyed coder; secure coding is
  the minimal `NSSecureCoding` surface only; custom class decode
  without `initWithCoder:` returns an NSMutableDictionary (documented;
  used by D's nib loader).
- HTTP client: synchronous completion on the calling thread, no
  worker thread/async queue/delegate; stack-block completion must be
  resumed before the creating scope ends (documented); no chunked
  bodies, redirects, cookies, cache, compression, auth or proxy; no
  guest socket shims (host Linux sockets only); `getaddrinfo` relies
  on the host resolver.
- `NSRunLoop` existing `runMode:beforeDate:`/`runUntilDate:` are
  C-owned no-ops and cannot be overridden by H; only `addTimer:forMode:`
  is added; guest `CFRunLoopRunInMode`/`CFRunLoopTimerCreate` FP/7-arg
  ABI is D/C post-merge (D DESIGN gap 8), so the timer test uses
  `-fire` for callback invocation.
- `NSProcessInfo`: only processInfo/arguments/environment/processName/
  processIdentifier; no hostName, thermal state, activities or OS
  version APIs; argv/environ come from the loader's data symbols.
- `NSFileHandle`: no exceptions; read/seek/close errors return
  nil/0/empty data; `writeData:` has no error result (void signature,
  documented); no `readInBackgroundAndNotify`/pipe/`NSPipe`.
- `NSBundle`: `en.lproj` only; no `localizedStringForKey:value:table:`,
  no preferred-localizations arrays, no `.strings` parser, no
  `bundleIdentifier`/`infoDictionary`; `..`/absolute directory
  components in `inDirectory:` return nil.
- `NSPropertyListSerialization` in XML has no `<null>`; binary UID
  parses as NSNumber and sets as NSArray (plist limitations);
  mutable-leaves creates NSMutableString only (NSData/NSNumber/NSDate
  immutable); JSON pretty-print whitespace is H-defined (not claimed
  byte-identical to Apple).
- `CFDictionaryGetKeysAndValues`/`CFBundleCopyBundleURL` D requests
  from Wave 2 remain open; H's bplist00 reader removes H's
  `MB_CF_IMPL` private CFDictionary read, so that request is no
  longer needed for H's bplist parse (D may still want it).
- Host ASan/LSan: per-object state in the guest arena; no host malloc
  leak from H classes; HTTP socket fd closed; block not copied;
  timer invalidated.  No per-class cleanup hook exists for new host
  classes (agent C's `mb_objc_object_cleanup` not edited).
- Keyed archive state is allocated in the guest arena; the encoder and
  decoder state structs are kept small (16 context slots and 16
  allowed classes) so repeated archive/unarchive calls do not exhaust
  the stack-bottom arena that `mb_objc_guest_alloc` shares with the
  guest stack.  Context nesting beyond 16 entries is an explicit
  encode/decode error.
- `mb_fio_keyed_unarchive_top` returns its keys/objects arrays in the
  guest arena so guest callers can read them under the interpreter's
  address checks; `mb_fio_keyed_free_top` releases the +1 objects and
  only host-`free`s arrays that fell back to host allocation.
- NSProcessInfo environment values are immutable NSString objects
  packed into one guest-arena block (layout: isa, utf8, length); they
  are not entered in the refcount table, so retain/release on them are
  no-ops and they live for the process.
- Keyed archive generic NSValue decoding accepts the geometry strings
  with `{`, `}` and `,` separators (rect `"{{x, y}, {w, h}}"`); custom
  `+supportsSecureCoding` is queried through the guest re-entry helper
  when a class is a guest class; archived nested custom classes are
  checked with `supportsSecureCoding` but not restricted to the root
  allowed-class list (the root and `decodeObjectOfClass(es):forKey:`
  calls validate the allowed class/superclass chain).

---

## 9. apply_registration.py requests (T9)

Existing Wave 2 script behavior on main `054dec2` (already applied:
shims.c include/init/lookup, tests/run.sh H hook, manifest comment,
docs blocks) stays idempotent.  Wave 3 additions:

1. `src/main.c`: add `#include "mb_foundation_io.h"` and call
   `mb_foundation_io_set_link_ctx(&ctx);` beside
   `mb_appkit_set_link_ctx(&ctx)`/`mb_dispatch_set_link_ctx(&ctx)`
   (before `mb_shims_init()`/`mb_a64_run`), and
   `mb_foundation_io_set_link_ctx(NULL);` beside the existing clears
   after the run.  Anchors: the exact `mb_appkit_set_link_ctx(&ctx);`
   / `mb_appkit_set_link_ctx(NULL);` lines and the include block
   (`#include "mb_dispatch.h"`).  No other agent's call is changed.
   Needed for guest re-entry (custom NSCoding, URLSession completion
   blocks, NSTimer guest targets); if the hook is absent,
   `mb_foundation_io_call_guest()` returns 0 (documented).
2. `src/shims.c`: no new edit needed — Wave 2 already calls
   `mb_foundation_io_init()` and `mb_foundation_io_lookup_symbol()`;
   the new class accessors are added inside H-owned
   `ns_file_manager.c` (`mb_foundation_io_init`, `class_named`,
   `lookup_symbol`), and `mb_keyed_archiver.h` is included by H's C
   files only.  No shared function table change.
3. `tests/run.sh`: no new edit needed — the Wave 2 H hook already
   turns each new `RESULT` line into one PASS plus one JIT
   differential PASS; new tests only need `check_test` lines in
   `run-agent-h.sh`.
4. `tests/programs.manifest`: comment already present; no new guest
   program.
5. Docs: extend `ARCHITECTURE.md`, `COMPATIBILITY.md`, `CHANGELOG.md`
   and `ROADMAP.md` milestone 5 with the Wave 3 keyed archiving/
   Foundation breadth blocks when the script runs on the integrated
   tree (T9).
6. Wave 2 private-access notes: the bplist parse now tries H's
   bplist00 reader first and keeps D's `CFBinaryPListCreate` path as
   fallback; the single isolated `MB_CF_IMPL` `__CFDictionary` access
   in `ns_plist.c` stays single and used (H's own file edit; no D file
   edited).  The `objc_internal.h` host-class isolation in
   `ns_file_manager.c` remains for new host classes.

The script is composition-safe and idempotent: marker checks guard the
`shims.c` include, the `tests/run.sh` hook and the Wave 2/Wave 3
documentation blocks, and `main.c` is patched only when
`mb_foundation_io_set_link_ctx` is absent.  Verified on the branch tree
and on main 054dec2: `--check` → apply → `--check` (`would patch` 0) →
apply with no `patched ` lines (section 7).

---

## 10. Downstream readiness

- Agent D nib loader: can include `src/mb_keyed_archiver.h` behind
  `__has_include`; `mb_fio_keyed_archive_available()` returns 1 after
  `mb_foundation_io_init()` on H's T4 tree and 0 on main 054dec2.
  `mb_fio_keyed_unarchive_top()` returns the decoded top-level
  Foundation graph with class-dict dictionary fallback + `$classname`;
  D's T9/T11 nib tests stay attributed to H until H T4 merges.  D
  must not expect H to know AppKit classes or call
  `initWithCoder:` on D classes without that method.
- Agent D's public CF: `CFRunLoopTimerCreate`/`CFRunLoopAddTimer`/
  `CFRunLoopRemoveTimer`/`CFRunLoopTimerInvalidate` are used host-side
  by H's NSTimer (no guest FP ABI claim); D's incoming/outgoing
  nib loaders and `mb_appkit_nib_available()` remain D-owned.
- Agent C: guest re-entry uses C's `mb_a64_run`, `mb_objc_lookup_imp`
  and the existing host-class path; no C file edited.  Requests:
  public `mb_objc.h` class/method-add API remains open (Wave 2
  request), no new C request for Wave 3; `NSInvocation`/KVC/KVO/
  `NSNotificationCenter` stay C's.
- Agent E: `mb_dispatch_guest_call` is not used; no E file edited.
- Agent A/B/F/G/I: no files touched; no A-dependent by-value CG or
  B loader changes; no I XPC changes.
- Owner signoff received for all seven recommendations: DH3.1
  (serialization scope incl. custom NSCoding + bplist00 reader +
  plist/JSON options), DH3.2 (ICU-lite formatters/locale/timezone/
  calendar), DH3.3 (plain HTTP sockets), DH3.4 (en.lproj +
  inDirectory:), DH3.5 (NSTimer on D's CFRunLoopTimer + NSRunLoop
  addTimer:forMode:), DH3.6 (NSProcessInfo from _NXArgc/_NXArgv/
  _environ), DH3.7 (D nib contract).  T4-T9 are complete; actual CI
  results and re-validation are recorded in section 7 and the addendum
  below.

D nib contract quote (`src/mb_keyed_archiver.h`):
  "mb_fio_keyed_unarchive_top() decodes a whole keyed archive and
   returns the $top keys (NSString *), decoded values and count.
   Foundation classes decode natively (NSString/NSMutableString,
   NSArray/NSMutableArray, NSDictionary/NSMutableDictionary, NSData,
   NSNumber, NSDate, NSNull, NSValue, NSIndexSet).  A class dict for a
   class without -initWithCoder: (all AppKit template classes) decodes
   as an NSMutableDictionary holding every decoded key plus
   "$classname" (NSString) and no $class entry; D walks that dict and
   builds its AppKit objects.  H does not know AppKit classes."

ProcessInfo symbol quote (`src/shims.c` 533-535):
  if (strcmp(name, "_NXArgc") == 0) return &mb_nxargc;
  if (strcmp(name, "_NXArgv") == 0) return &mb_nxargv;
  if (strcmp(name, "_environ") == 0) return &environ;
  `mb_shims_set_args(guest_argc, guest_argv)` is called in `main.c`
  before `mb_a64_run`; `_environ` falls back to the host `environ`.


---

## 11. Addendum (final record)

- **Status**: T1-T9 complete; owner signoff received for DH3.1..DH3.7.
  PR #32, branch `feat/agent-h-wave-3` -> `main` `054dec2`; changes
  are agent H-owned files, tests, the registration script and this
  document only (no workflow added in the PR; shared `ci.yml`,
  `code-quality.yml`, `build.yml` workflows unchanged).
- **Implementation record**: `ns_keyed_archiver.c` (bplist00 reader/
  writer, NSKeyedArchiver, guest re-entry trampoline),
  `ns_keyed_unarchiver.c` (NSKeyedUnarchiver, custom `initWithCoder:`,
  NSSecureCoding, dictionary fallback), `ns_value.c`/`ns_index_set.c`,
  `ns_locale.c`/`ns_timezone.c`/`ns_calendar.c`/`ns_date_formatter.c`/
  `ns_number_formatter.c`, `ns_process_info.c`, `ns_file_handle.c`,
  `ns_timer.c` + `ns_runloop_additions.c`, `ns_url_session.c` +
  `ns_url.c` extension, `ns_bundle.c` en.lproj pass, `ns_plist.c` (H
  bplist00 reader first, D CF fallback single/used), `ns_json.c`
  options, `ns_file_manager.c` registration/lookup tables;
  `src/mb_foundation_io.h` / `src/mb_keyed_archiver.h` manifests; 12
  tests + `http_fixture.py` + `run-agent-h.sh`;
  `apply_registration.py` main.c hook; this document.  No
  A/B/C/D/E/F/G/I file edited.
- **Keyed archive graph quote** (section 2.4 format):
  "Top level: binary property list (bplist00) whose root is a dict
   with: `$version`: integer 100000.  `$archiver`: string
   `"NSKeyedArchiver"`.  `$top`: dict mapping root/entry keys to UIDs.
   `$objects`: array; index 0 is the string `"$null"`.  Object
   references are bplist UIDs (0x8) indexing into `$objects`; UID 0 is
   nil."  Inline NSString -> bplist string; NSNumber -> bplist bool/
  integer/real; NSDate -> bplist date (CFAbsoluteTime + 978307200);
  NSData -> bplist data; containers use `$class` UID plus `NS.objects`
  / `NS.keys`+`NS.objects` / `NS.string`; class-info dict `$classname`
  + `$classes`; custom classes encode through `encodeWithCoder:`
  (scalars inline, nested objects as UIDs).
- **D nib contract quote**: see section 10
  ("mb_fio_keyed_unarchive_top() decodes a whole keyed archive ...
   H does not know AppKit classes.").
- **ProcessInfo symbol quote**: see section 10 (`_NXArgc`/`_NXArgv`/
  `_environ` via `mb_shim_lookup`, `mb_shims_set_args` in `main.c`
  before `mb_a64_run`; `_environ` falls back to host `environ`).
- **Attribution**:
  - D: `CFRunLoopTimerCreate`/`CFRunLoopAddTimer`/
    `CFRunLoopRemoveTimer`/`CFRunLoopTimerInvalidate` host API (NSTimer;
    no guest FP ABI claim); `mb_appkit_nib_available()` / nib loading
    remain D-owned (H supplies the keyed graph and
    `mb_fio_keyed_archive_available()`); H calls no AppKit class.
  - C: `mb_objc.h` runtime/ARC, `mb_a64_run`, `mb_objc_lookup_imp`,
    `mb_objc_guest_alloc` guest arena and the host-class path; no C
    file edited; no KVC/KVO/NSInvocation/NSNotificationCenter.
  - Loader/shims (shared, via script): `_NXArgc`/`_NXArgv`/`_environ`
    data symbols and `mb_shims_set_args`; `src/main.c` link-ctx hook
    only through `apply_registration.py`.
  - Runner/fixture: Linux host sockets (`getaddrinfo`, `poll`,
    `socket`, `connect`, `send`, `recv`) and `http_fixture.py`
    loopback server - not C/A; no E dispatch, no I XPC, no A
    by-value CG, no B loader change.
- **PR checks**: **15/15 passed** on PR #32, commit `2956af1`
  (10 build-and-test matrix jobs ubuntu 22.04/24.04, debian 12/13,
  archlinux × gcc/clang; ASan+UBSan; Clang + LLVM ARM64 Mach-O
  programs 2m 23s; ShellCheck + Python syntax; cppcheck +
  warnings-as-errors; Build release artifacts).  On the unregistered
  PR tree the Wave 3 tests are gated off by `run-agent-h.sh` (no
  `mb_foundation_io_set_link_ctx` in `main.c` until
  `apply_registration.py` runs), so shared `ci.yml` keeps its strict
  302/107 assertions; registered-tree numbers remain 326/119 as
  recorded in section 7.

