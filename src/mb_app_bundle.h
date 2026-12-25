/*
 * mb_app_bundle.h — .app bundle loader contract (DD4 proposal).
 *
 * Contract owner: agent D (src/app_bundle.c). Status (T3): published interface;
 * implementation lands in T10 after owner signoff on DD1-DD4. The coordinator
 * integrates it with src/main.c (see wiring request in DESIGN.md section 16).
 *
 * Launch sequence implemented by mb_app_bundle_launch:
 *   1. app_path must name an .app directory containing Contents/Info.plist
 *      (a path to Contents itself is also accepted). Missing directory/plist is
 *      MB_ERR_FORMAT.
 *   2. Read Info.plist.  bplist00 is parsed by D's CFBinaryPList parser;
 *      XML is parsed through agent H's public NSPropertyListSerialization
 *      API and converted to a CFDictionary (explicit error when H is not
 *      compiled in).  The root must be a CFDictionary.
 *   3. Resolve CFBundleExecutable (required string) -> Contents/MacOS/<name>.
 *      Reject empty, absolute, or path-escaping values. The executable must
 *      be a regular, executable file; otherwise MB_ERR_ENTRY.
 *   4. Open, map and link the main ARM64 Mach-O exactly as mb-loader does
 *      (mb_macho_open -> mb_macho_map -> mb_link_image). Open before linking
 *      so a wrong-architecture bundle reports MB_ERR_ARCH, and map before
 *      linking so a mapping failure is MB_ERR_MAP.
 *   5. The main image's LC_LOAD_DYLIB entries are resolved *before* linking
 *      the main image (mb_link_image fails the link when a bind is unresolved
 *      and mb_link_lookup_loaded only sees already-registered dylibs):
 *        - libSystem.B.dylib / /usr/lib/libSystem.B.dylib -> built-in shims,
 *          skipped here (resolved by mb_shim_lookup during bind);
 *        - @executable_path/<rest> -> <app>/Contents/MacOS/<rest>;
 *        - @loader_path/<rest>     -> same for the main executable (a loaded
 *          dylib's own @loader_path is agent B's resolver's job);
 *        - @rpath/<name>           -> try <app>/Contents/Frameworks/<basename>;
 *          general LC_RPATH walking is agent B's post-merge resolver;
 *        - absolute or bare names -> try <app>/Contents/Frameworks/<basename>
 *          (absolute /System/Library and /usr/lib entries that are not present
 *          there are left to shims/agent B; a missing non-system framework is
 *          reported as MB_ERR_SYMBOL);
 *        - agent B's mb_dyld.h contract is used when present: mb_dyld_dlopen()
 *          is called with the realpath()-resolved absolute dylib path and its
 *          returned image is registered for the main bind pass; mb_dyld_dlclose
 *          is a documented no-op (not called; images live to process exit);
 *          when mb_dyld.h is absent, the fallback maps the dylib from
 *          Contents/Frameworks directly, tolerates a true MH_DYLIB (no entry
 *          point) and slides a zero-base image above mmap_min_addr. Stub sites
 *          are the documented fallback when mb_dyld.h is absent.
 *      A framework that exists in Contents/Frameworks but is not required by
 *      the main image is not loaded (Apple loads lazily via dlopen).
 *   6. mb_shims_init() + mb_shims_set_args(1, {exec_path}) (guarded against
 *      a second initialisation), then mb_a64_run() with argc=1, argv[0]=exec
 *      path and the inherited environ. The guest's exit code is returned.
 *   7. stdout/stderr are flushed around the run so host diagnostics and guest
 *      output are ordered in CI logs.
 *
 * Return value / exit path:
 *   - On a successful launch, returns the guest exit status (0..255),
 *     including a non-zero guest status, unchanged. The coordinator's main
 *     returns that value directly so `tests/run.sh` can assert exit 0.
 *   - On a loader failure before guest entry, returns a negative MB_ERR_* code
 *     from macho.h: MB_ERR_FORMAT/PLIST (-1, exit 126), MB_ERR_ARCH (-2,
 *     exit 125), MB_ERR_ENTRY (-3, exit 124), MB_ERR_MAP (-4, exit 126),
 *     MB_ERR_SYMBOL (-6, exit 123), MB_ERR_IO (-7, exit 126). The caller
 *     should use `rc >= 0 ? rc : exit_for_rc(rc)` from main.c.
 *   - mb_app_bundle_last_error() holds the diagnostic text for the most
 *     recent failure in this process (never NULL; "" when none).
 *
 * Agent C (ObjC runtime/Foundation) and agent B (dyld) are consumed through
 * optional interfaces only; this module compiles and runs without either via
 * the fallback notes in DESIGN.md section 15.
 */
#ifndef MB_APP_BUNDLE_H
#define MB_APP_BUNDLE_H

#include <stddef.h>

#include "macho.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Launch the .app bundle at app_path and return the guest exit status
 * (0..255) or a negative MB_ERR_* code when launching failed before guest
 * entry. See the contract above for the exact error mapping and ordering. */
int mb_app_bundle_launch(const char *app_path);

/* Extended form used by tests and (optionally) a verbose mb-loader: explicit
 * guest argv (NULL -> {exec_path}), environ (NULL -> environ), and verbose
 * diagnostics level (0 silent, 1 phase summaries, 2 details). The plain
 * mb_app_bundle_launch is exactly argc=1, argv={exec_path}, envp=environ,
 * verbose=0. mb_* extension; does not change the required export. */
int mb_app_bundle_launch_ex(const char *app_path, int argc, char **argv,
                            char **envp, int verbose);

/* True when app_path looks like an .app directory (ends in .app or contains
 * Contents/Info.plist); does not check readability/validity of the plist. */
int mb_app_bundle_is_app(const char *app_path);

/* Last error text for this module (process-global, valid until the next
 * launch attempt). Never returns NULL. */
const char *mb_app_bundle_last_error(void);

#ifdef __cplusplus
}
#endif

#endif /* MB_APP_BUNDLE_H */
