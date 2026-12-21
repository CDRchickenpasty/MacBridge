# Agent I — XPC + CFMessagePort over cross-process IPC

Branch: `feat/agent-i-xpc` (created at `045fc0d`, the coordinator's main).
Owned files only; shared files are patched by
`tests/programs/agent-i/apply_registration.py` (the branch itself leaves
them untouched). No changes to agent A/B/C/D files, no shared-file edits.

> Verification (measured, not derived): the code commit `45834b8` passed the
> branch-local workflow **Agent I XPC + cross-process IPC** on GitHub Actions
> (run https://github.com/CDRchickenpasty/MacBridge/actions/runs/50715348384,
> job 156495111600): `tests/run.sh` reported **Passed: 169 Failed: 0
> Skipped: 0** and exactly **54** `PASS.*JIT differential` lines, including
> the new `JIT differential agent-i-xpc-no-server-O2 == interpreter` and the
> AppKit/Xvfb baseline checks. The host in-process unit test, the build of the
> four ARM64 guest programs, and all six two-process exchanges passed.
> Two earlier runs of this branch are part of the record: the first exposed the
> `CFMessagePortSendRequest` guest trampoline plus the need for guest-visible
> XPC buffers (fixed with the `__MB_XPC` arena), and the second exposed the
> ObjC bridge host-test link (fixed by adding the XPC sources to that compile).

---

## 1. DI-E1..DI-E6 — proposals, signoff and rationale

The mission directive fixed the scope below; this report records it as the
owner signoff before T4/T5 and documents what each choice means.

### DI-E1 — Transport: **(a) AF_UNIX SOCK_STREAM per service**
- Rendezvous directory: `$MB_XPC_DIR` when non-empty, else
  `/tmp/mb-xpc-<uid>`; sockets are `<dir>/<service>.sock`, mode 0600,
  directory created 0700 by the listener.
- `<service>` is 1..64 bytes of `[A-Za-z0-9._-]` (no `/`); invalid names
  are rejected with an explicit error, never a silent fallback.
- Rationale: independent of agent A's 64-entry local port table, so no A
  file edits and no rights/refcount assumptions. The stream socket is also
  the natural carrier for CFMessagePort request/reply. Future adapter:
  `mb_xpc_transport_*` is the only transport surface; A-E rights/refcounts
  can be layered behind it without changing framing or XPC objects.

### DI-E2 — xpc_* API surface: minimal list, documented object subset
Required symbols (Mach-O names with leading underscore, see §2):
`xpc_connection_create`, `xpc_connection_resume`,
`xpc_connection_send_message`, `xpc_connection_set_event_handler`,
`xpc_dictionary_create`, `xpc_dictionary_set_string`,
`xpc_dictionary_set_int64`, `xpc_dictionary_set_data`,
`xpc_dictionary_set_array`, `xpc_dictionary_get_string`,
`xpc_dictionary_get_int64`, `xpc_dictionary_get_data`,
`xpc_dictionary_get_array`, `xpc_string_create`, `xpc_int64_create`,
`xpc_data_create`, `xpc_array_create`, `xpc_array_append`,
`xpc_object_release`, `xpc_retain`.
- Only string/int64/data/array/dictionary objects. Dictionary values are
  string/int64/data/array; arrays of strings are the tested case.
- No `XPC_TYPE_*`, no `xpc_null_create`, no error objects. A connection
  event handler receives `NULL` when the connection could not be
  established or a send failed (delivered synchronously). An orderly peer
  close ends the receive thread without an extra event; full
  `XPC_ERROR_CONNECTION_INVALID` semantics are out of scope.
- A listener is `xpc_connection_create(NULL, queue)`; the service name is
  `$MB_XPC_SERVICE` (MacBridge convention because
  `xpc_connection_create_mach_service` is out of the minimal surface).
  A named connection is a client. The target queue is accepted and ignored.
- A listener handler receives a new `xpc_connection_t` directly; a
  client/peer handler receives decoded dictionaries. Messages sent with
  `xpc_connection_send_message` on a server-side peer go back to its
  connected client (no `xpc_dictionary_create_reply`).
- T5 extras beyond the minimal list: `xpc_array_get_count`,
  `xpc_array_get_string`, `xpc_array_get_value` (needed to inspect the
  array-of-strings round trip), the `xpc_array_append_value` alias and the
  `xpc_release` alias of `xpc_object_release`.
- Rationale: the subset is enough for a real ping and a nested
  dictionary/array exchange; every unsupported concept is explicit.

### DI-E3 — CFMessagePort: included, minimal over the same transport
- `CFMessagePortCreateLocal`, `CFMessagePortCreateRemote`,
  `CFMessagePortSendRequest`, `CFMessagePortInvalidate`.
- A local port starts accepting as soon as it is created (no run-loop
  source / dispatch queue in this subset). The callout runs on a host
  thread through the guest-call bridge; `context->info` is passed in x3.
- Invalidate marks the port invalid (later `SendRequest` returns
  `kCFMessagePortIsInvalid`) and closes/unlinks the listener or remote
  endpoint within the 100 ms accept poll; the port structure itself stays
  until process exit because `CFRelease` is not in this subset.
- `CFMessagePortSendRequest` has two doubles (d0/d1) and replyMode/
  returnData in x3/x4. The ARM64 engine's generic shim bridge passes only
  x0..x5 (no d registers), so the guest test uses
  `tests/programs/agent-i/cfport_stub.S`, which spills x0..x7 and d0/d1 to
  a 10-slot array and calls the MacBridge-private
  `mb_xpc_cf_send_request7`. Calling the symbol directly still gets
  replyMode/returnData (x3/x4) but with infinite timeouts.
- Rationale: reuses framing, handshake, timeouts and guest-call bridge; no
  second transport and no CF run-loop edits.

### DI-E4 — Security/auth: none, filesystem permissions only
- Rendezvous directory 0700, sockets 0600. No entitlements, code signing,
  bootstrap registration or audit tokens. Any process with access to the
  directory and service name can connect. Documented limitation.

### DI-E5 — NSXPCConnection / ObjC API: deferred
- Only the C `xpc_*` API and the CFMessagePort subset exist. No
  `NSXPCConnection`, `NSXPCInterface`, `NSXPCListener` or ObjC wrappers;
  agent C/Foundation can add them on top of the C surface later.

### DI-E6 — Test orchestration: host script + two processes
- `tests/programs/agent-i/run-xpc-test.sh` launches two `mb-loader`
  invocations (server then client) per test and per JIT mode with
  `MB_XPC_DIR` pointing at a fresh temp directory, waits for the listener
  socket, bounds client/server with timeouts and checks both logs.
- A standalone no-server test (`agent-i-xpc-no-server`) is registered in
  `tests/programs.manifest` at O2; the generic runner executes it in
  interpreter and JIT modes and compares the outputs.

---

## 2. T3 export manifest and transport contract

Published header: `src/mb_xpc.h` (declarations + contract + DI decisions).
No Apple SDK headers are used; guest imports resolve through
`mb_xpc_shim_lookup` / `mb_xpc_shim_call` wired in `src/shims.c` and
`mb_xpc_set_link_ctx` wired in `src/main.c`.

### XPC Mach-O symbols (clang emits the leading underscore)
- `_xpc_connection_create`, `_xpc_connection_resume`,
  `_xpc_connection_send_message`, `_xpc_connection_set_event_handler`
- `_xpc_dictionary_create`, `_xpc_dictionary_set_string`,
  `_xpc_dictionary_set_int64`, `_xpc_dictionary_set_data`,
  `_xpc_dictionary_set_array`, `_xpc_dictionary_get_string`,
  `_xpc_dictionary_get_int64`, `_xpc_dictionary_get_data`,
  `_xpc_dictionary_get_array`
- `_xpc_string_create`, `_xpc_int64_create`, `_xpc_data_create`,
  `_xpc_array_create`, `_xpc_array_append`, `_xpc_array_append_value`
- `_xpc_array_get_count`, `_xpc_array_get_string`, `_xpc_array_get_value`
- `_xpc_object_release`, `_xpc_release`, `_xpc_retain`

### CFMessagePort symbols (Mach-O names)
`_CFMessagePortCreateLocal`, `_CFMessagePortCreateRemote`,
`_CFMessagePortSendRequest`, `_CFMessagePortInvalidate`.
MacBridge-private trampoline target: `_mb_xpc_cf_send_request7`.

### Transport contract
- Handshake (16 bytes each way): client sends `"MBXPC001"` (8 bytes),
  u32be protocol version `0x00010000`, u32be flags 0; server replies
  `"MBXPC001"`, u32be version, u32be status (0 ok, 1 bad version, 2 bad
  magic). Handshake timeout is 5 s. A bad client handshake closes that
  client only; the listener keeps serving.
- Framing: 4-byte big-endian payload length N, `1 <= N <= 1 MiB`
  (`MB_XPC_MAX_MESSAGE`), then N payload bytes. Length 0, > 1 MiB, or a
  short read/EOF mid-frame is a protocol error and closes the connection.
- XPC payload: byte `0x01` then one encoded object (normally a dictionary).
  CFMessagePort request: `0x43`, u32be msgid, u8 wants_reply, data[].
  CF reply: `0x44`, u32be msgid, u8 status (0 data follows, 1 null reply),
  data[].
- Object encoding tags: `0x01` int64 (8-byte big-endian), `0x02` string
  (u32be UTF-8 byte length + bytes), `0x03` data (u32be length + bytes),
  `0x04` array (u32be count + encoded values), `0x05` dictionary
  (u32be count + encoded string key + encoded value pairs).
- Limits: 1 MiB payload, depth 16, 4096 elements/entries per container.
  Violations fail decoding with an explicit error; no partial object is
  returned.
- Process exit codes are the loader contract (`mb-loader`: 0 guest status,
  123 unresolved symbol, 124 entry, 125 arch, 126 format/map); the transport
  uses no extra exit codes.

---

## 3. T1 inventory and mb-loader invocation details

Inventory method: the mission list was reconciled with Apple's `xpc/xpc.h`
and `CFMessagePort.h`; the C symbols above are what clang emits (Mach-O
adds `_`). Only names in the list (+ documented T5 aliases) are exported;
anything else is unresolved (loader error 123) rather than a silent shim.

A representative freestanding XPC guest declares the functions as `extern`
and is linked with `-undefined dynamic_lookup`; clang emits `_xpc_*`
imports, which `dyld.c` eagerly binds through `ctx.lookup_shim` →
`mb_shim_lookup` → `mb_xpc_shim_lookup`. No headers, SDK or libxpc are
needed at compile time beyond our test header.

`mb-loader` invocation used by orchestration:
`mb-loader [--dry-run] [--verbose|-v|-vv] [--] <arm64-macho> [args...]`.
The guest receives `argc`/`argv` in x0/x1 (and `_NXArgc`/`_NXArgv` are set);
our test mode is `argv[1]` = `server` or `client`. Environment is inherited:
`MB_XPC_DIR` (rendezvous directory), `MB_XPC_SERVICE` (listener service
name), `MB_JIT=0|1` (mode), `MB_TRACE` (loader tracing). Exit status is the
guest's status (or the loader diagnostic codes above). The host script
uses `timeout 10` for the client and 5 s bounded waits for the server.

---

## 4. Design summary

- **Transport (`xpc_transport.c`)**: AF_UNIX SOCK_STREAM listener/client
  with non-blocking sockets + `poll` deadlines, handshake, framed writes
  and malloc'd frames. Listener `accept` performs the server handshake and
  skips malformed clients without killing the listener.
- **Object model (`xpc_message.c`)**: distinct opaque structs for string,
  int64, data, array and dictionary with a 12-byte magic/type/refcount
  header; atomic retain/release; containers retain elements, getters
  borrow. Binary encoding/decoding enforces the limits above and rejects
  trailing bytes, unknown tags, bad lengths/counts, non-string dictionary
  keys and over-depth nesting. A 4 MiB arena is mapped by
  `mb_xpc_arena_attach` (called from `mb_xpc_set_link_ctx`) and appended as
  an `__MB_XPC` segment of the main image; strings/data returned to guest
  code are bump-allocated there so guest `load_bytes/store_bytes` pass
  `mem_ok()` (host malloc pointers would not), and are not `free()`d.
  Without an attached image (host unit tests) buffers fall back to malloc.
- **Connections (`xpc_connection.c`)**: named client or `$MB_XPC_SERVICE`
  listener; lazy connect on resume; per-connection host receive thread;
  listener accept thread; peer connections created on accept, passed to
  the listener handler, and resumed by the handler. Handlers run guest
  ARM64 code through a local `__MB_STUB` trampoline (10 instructions, same
  as thread.c) and `__MB_STACK`, capturing the full 64-bit x0 in a slot
  inside the synthetic stack so the interpreter's `mem_ok()` accepts it.
  Callbacks are serialized by one recursive mutex, run interpreter-only
  (`MB_JIT` is turned off before the first callback/worker), and use a
  4-level stack slice. Connect/send failures deliver `NULL` synchronously.
- **CFMessagePort (`cf_message_port.c`)**: local port = listener + accept
  thread + per-connection handler thread + callout through the same guest
  bridge; remote = lazy transport client; SendRequest waits for the reply
  frame with the supplied rcv timeout and creates a CFDataRef reply via
  agent D's CF subset; Invalidate marks invalid and closes endpoints.
- **Tests**: guest tests switch `main` to an image-resident `.bss` stack
  (agent A's thread-test pattern) because nested `mb_a64_run` callbacks
  replace the engine's stack-bounds window; all guest stack loads/stores
  then pass `mem_ok()` through the image. `nanosleep` shim slices are used
  for bounded polling; servers/clients delay briefly after the exchange so
  handler returns finish before main returns and the image unmaps.

---

## 5. Implementation files | lines

| File | Lines | Role |
|---|---:|---|
| `src/mb_xpc.h` | 307 | Public contract, DI-E1..E6, transport/encoding spec |
| `src/xpc/xpc_transport.c` | 513 | AF_UNIX rendezvous, handshake, framing, timeouts |
| `src/xpc/xpc_message.c` | 835 | XPC objects, refcounts, binary encode/decode, guest arena |
| `src/xpc/xpc_connection.c` | 682 | XPC connections, callbacks, shim lookup/dispatch |
| `src/xpc/cf_message_port.c` | 446 | CFMessagePort subset over the same transport |
| `tests/programs/agent-i/agent_i_test.h` | 217 | Freestanding guest helpers/imports + image stack main |
| `tests/programs/agent-i/agent-i-xpc-ping.c` | 105 | Two-process ping/pong test |
| `tests/programs/agent-i/agent-i-xpc-dict-array.c` | 142 | String/int64/data/array-of-strings round trip |
| `tests/programs/agent-i/agent-i-cfport.c` | 110 | Two-process CFMessagePort request/reply test |
| `tests/programs/agent-i/agent-i-xpc-no-server.c` | 43 | Standalone no-server error event test |
| `tests/programs/agent-i/cfport_stub.S` | 22 | Guest trampoline forwarding x0..x7 + d0/d1 |
| `tests/programs/agent-i/xpc_unit_test.c` | ~260 | Host in-process serialization/API unit tests |
| `tests/programs/agent-i/run-xpc-test.sh` | 191 | Build + two-process orchestration for interp/JIT |
| `tests/programs/agent-i/apply_registration.py` | 431 | Idempotent shared-file registration requests |

---

## 6. Tests, measured results and what was checked

Measured on the branch-local GitHub Actions run cited above.

### Host in-process unit tests (`xpc_unit_test.c`)
Covers: dictionary create + string/int64 (negative, zero)/data (embedded
NUL)/array-of-strings; getters (type and missing checks, data length
clearing); overwrite; set_array ignoring non-array and NULL removal;
retain/release; encode→decode round trip with all fields compared; invalid
decodes (NULL/empty payload, unknown tag, truncated string, trailing
bytes, non-string dictionary key, count > 4096, nesting > 16); encode NULL
error; NULL creators; empty data. Exit 0 only when all checks pass.

### Two-process tests (`run-xpc-test.sh`)
Each runs in `MB_JIT=0` and `MB_JIT=1` with a fresh `MB_XPC_DIR`, waiting
for the listener socket and timing out both processes:

| Test | What it checks |
|---|---|
| `agent-i-xpc-ping` | listener from `$MB_XPC_SERVICE`, client connect, resume/set_handler, send, receive `pong` with matching seq in both processes |
| `agent-i-xpc-dict-array` | round trip of string, negative int64, 6-byte data and array of 3 strings; server echoes num+1, data and the array; client re-validates |
| `agent-i-cfport` | CFMessagePortCreateLocal remote in the other process; callout sees local/msgid/CFData/context info; content checked with CFEqual (CFData bytes live in agent D's host heap, not guest-dereferenceable); reply `pong` returned via SendRequest (stub path, real 2 s timeouts); Invalidate |
| `agent-i-xpc-no-server` | standalone, fresh empty dir: handler receives NULL error event, no message; also registered in `tests/programs.manifest` at O2 (run_output + run_diff) |

### Measured counts (main baseline 157/53/0/0)
- Host script: 1 build + 1 unit + 6 two-process (3 tests × 2 modes) +
  2 no-server = **10 PASS** (measured).
- Manifest entry: run_output + run_diff = **+2 PASS**, **+1 JIT
  differential comparison** (measured).
- **Branch-local measured: 169 PASS / 54 comparisons / 0 fail / 0 skip**
  (>= 157+12, >= 53+1).
- Fresh-tree registration expectation: **168 / 54 / 0 / 0** (base 156/53 +
  12/1) — ci.yml anchors updated by the registration script (optional on
  trees without those workflow lines).

Error paths covered: unknown/missing server (NULL event), truncated/unknown
encodings and limit violations (unit tests), bad handshake (listener keeps
serving, client reports error), timeout return codes in the transport
(unit-level design; no separate guest test). No JIT differential is claimed
for the two-process runs; their interp and JIT variants are both asserted
on their own output.

---

## 7. CI status (branch-local) — PASS

Branch-local workflow `.github/workflows/agent-i-xpc.yml` on commit `45834b8`
passed: **Agent I XPC / CFMessagePort tests, 52s, job 156495111600**
(https://github.com/CDRchickenpasty/MacBridge/actions/runs/50715348384).
The gate assertions saw `Passed: 169 Failed: 0 Skipped: 0` and exactly 54
`PASS.*JIT differential` lines. The registration script updates the branch
gate from 157/53 to 169/54 and the pinned fresh-tree gate from 156/53 to
168/54, adds the agent I source copies into the fresh tree, includes `i` in the
registration loop, and adds `run-xpc-test.sh` to ShellCheck/bash -n lists.
The sanitizer job builds the same sources; no skips are introduced by the
agent I block on x86-64 with clang/ld64.lld installed.

---

## 8. Known gaps (explicit, not silent)

- No `NSXPCConnection`/`NSXPCInterface`/ObjC XPC wrappers (DI-E5).
- No `XPC_TYPE_*`, `xpc_null_create`, `xpc_get_type`, bool/double/uuid
  objects, or error objects; `NULL` is the only failure event and only for
  connection-establishment/send failures. Orderly peer close ends the
  receive thread without a callback.
- No listener/peer invalidation, suspend, cancel or target-queue dispatch;
  release is the only close path (CFMessagePortInvalidate for CF ports).
- No authentication/entitlements; filesystem permissions only (DI-E4).
- Agent A's `mb_mach_ipc` rights/refcount API is not consumed; the
  transport is independent (adaptation point is `mb_xpc_transport_*` and
  guarded wiring can be added when the A-E rights API lands). No A file
  edits.
- Callbacks are serialized (one at a time) and interpreter-only; a handler
  must not block waiting for another callback. The first callback sets
  `MB_JIT=0` for workers (main's already-running JIT loop is unaffected).
- `CFMessagePortSendRequest` direct shim calls lose d0/d1 (engine passes
  x0..x5 only); real timeouts require `cfport_stub.S`. CF support requires
  agent D's `mb_cf.h`/CF sources (present on main; not on a D-less tree).
- Agent D's CF `CFDataGetBytePtr`/`CFStringGetCStringPtr` return host-heap
  pointers that the interpreter's `mem_ok()` does not accept for guest
  loads; the CF test therefore compares with `CFEqual` and only checks the
  byte pointer for non-NULL. XPC's own strings/data are arena-backed.
  Likewise `kCFRunLoopDefaultMode` is a host data symbol (the guest load of
  its value is outside guest memory in interpreter mode), so the CF test
  passes its own CFString replyMode (this subset only tests non-NULL).
- `.app` launch path does not call `mb_xpc_set_link_ctx`; XPC callbacks in
  an `.app` guest would need that hook in `app_bundle.c` (registration
  request not included to keep D's file untouched).
- Callback `mb_a64_run` allocates a fresh engine stack per invocation
  (engine behavior); tests are bounded. No `NSXPCConnection` or
  multi-client CF stress tests.
- Array/dictionary capacity beyond 4096 elements is a documented limit;
  array append at capacity is dropped (no error return in the Apple API).
- Guest tests use `nanosleep` slices; no timing assertions.

---

## 9. apply_registration.py requests

`python3 tests/programs/agent-i/apply_registration.py [--check] [repo-root]`
is idempotent and anchors on the A-D-integrated tree:
1. Makefile: append the four `src/xpc/*.c` sources to `SRCS`; ensure
   `$(dir $@)` object directories (idempotent if D already did it).
2. tests/run.sh: add the four sources to `build()` and to the ObjC bridge
   host-test compile (which links `shims.c`); add the agent I suite hook
   before the summary (folds Passed/Failed from the host script and surfaces
   PASS lines).
3. src/shims.c: include `mb_xpc.h`, add `mb_xpc_shim_lookup` before the
   `___stdoutp` data fallback, add `mb_xpc_shim_call` at the top of
   `mb_shim_call`.
4. src/main.c: include `mb_xpc.h` before `arm64.h`; call
   `mb_xpc_set_link_ctx(&ctx)` before `mb_shims_init()`, and clear it
   (`mb_xpc_set_link_ctx(NULL)`) after the guest run when the AppKit clear
   anchor is present.
5. scripts/build-clang-programs.sh: look up agent-i sources before the
   missing-source error (same pattern as agent A's fallback).
6. tests/programs.manifest: append `agent-i-xpc-no-server O2`.
7. .github/workflows/ci.yml (optional anchors for the pinned fresh base):
   copy `tests/programs/agent-i`, `src/xpc` and `src/mb_xpc.h` into the
   fresh tree; include `i` in the registration loop; update branch and
   fresh counts (169/54 and 168/54); add the host script to ShellCheck and
   bash -n lists.
8. Docs: ARCHITECTURE XPC/transport section, COMPATIBILITY XPC/CF tables,
   CHANGELOG 0.3.6 entry.
9. Branch-local CI (owned new workflow `agent-i-xpc.yml`): builds TestApp.app
   and starts Xvfb so the gate matches both main and pinned-base AppKit runs.

The branch also adds the owned workflow `.github/workflows/agent-i-xpc.yml`
(76 lines); it only triggers on `feat/agent-i-xpc` and does not edit the
shared `ci.yml` file.

No edits to `src/mach_ipc.c`, `mb_mach_ipc.h`, `mb_thread*`, `tls*`,
`dyld*`, `objc_*`, `foundation/*`, `cf/*`, `appkit/*`, `cf_core.c` or
`tests/programs/agent-{a,b,c,d}/*`.

---

## 10. Downstream readiness

- Agent D's ObjC/Foundation layer can wrap `CFMessagePortRef`/`CFDataRef`
  and add `NSXPCConnection` by calling the C surface; the CF trampoline
  pattern is reusable for other 7+ argument / floating-point shims.
- Agent A's rights API, when available on the A-E branch, can be adopted
  behind `mb_xpc_transport_listen/connect/accept/send/recv`; the handshake
  and framing stay unchanged, and the shim lookup/dispatch hooks already
  isolate the guest-visible symbols.
- The coordinator can consume the branch by running
  `apply_registration.py` once, then `make test`; the manifest entry and
  host suite then contribute 12 PASS / 1 comparison as tabulated above.
