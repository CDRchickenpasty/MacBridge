/*
 * mb_foundation.h — minimal Foundation class surface for MacBridge.
 *
 * Classes are returned as class_t pointers; guest ObjC code sends messages
 * through objc_msgSend.  Only the DC4 scope is implemented; see the
 * Objective-C section of ARCHITECTURE.md / COMPATIBILITY.md and
 * tests/programs/agent-c/REGISTRATION.md for the API matrix.
 */
#ifndef MB_FOUNDATION_H
#define MB_FOUNDATION_H

#include <stdint.h>
#include <stddef.h>

extern void *NSObject_class(void);
extern void *NSString_class(void);
extern void *NSMutableString_class(void);
extern void *NSArray_class(void);
extern void *NSMutableArray_class(void);
extern void *NSDictionary_class(void);
extern void *NSMutableDictionary_class(void);
extern void *NSNumber_class(void);
extern void *NSData_class(void);
extern void *NSException_class(void);
extern void *NSError_class(void);
extern void *NSRunLoop_class(void);
extern void *NSThread_class(void);

/* NSLog: formatted output to stderr (deterministic, no timestamp). */
void NSLog(void *fmt, ...);

/* Internal lookup used by the loader's combined shim resolver. */
void *mb_foundation_class_named(const char *name);
void *mb_foundation_lookup_symbol(const char *name);
void mb_foundation_init(void);

#endif
