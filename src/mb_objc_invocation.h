/*
 * mb_objc_invocation.h — NSMethodSignature and NSInvocation for the
 * MacBridge ObjC runtime.
 *
 * DC3.2 (b) supported-argument-type subset: NSMethodSignature parses
 * clang method type encodings ("v24@0:8i16i20"); NSInvocation invokes a
 * method on a target with up to four integer/pointer arguments
 * (NSInvocation argument indices 2..5, i.e. 0 = self, 1 = _cmd) and
 * captures the integer/pointer return in x0.  The target may be a guest
 * object (its method is entered through the ARM64 guest-call bridge) or a
 * host object (host IMP called directly); a class object invokes the class
 * method on its metaclass.
 *
 * Documented gaps (not silent): struct/float/double arguments, struct
 * returns (>16 bytes / HFA), NSInvocation return-value retention of
 * objects, methodSignatureForSelector: for properties without an explicit
 * method, and forwarding of selectors with more than four user arguments.
 */
#ifndef MB_OBJC_INVOCATION_H
#define MB_OBJC_INVOCATION_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Create an autoreleased NSMethodSignature for a clang type encoding. */
void *mb_objc_method_signature_with_types(const char *types);
/* Create a retained NSInvocation for a signature. */
void *mb_objc_invocation_with_signature(void *signature);
/* methodSignatureForSelector: for an object or class object; returns an
 * autoreleased signature or nil when the selector has no method. */
void *mb_objc_method_signature_for_object(void *obj, void *sel);
/* Perform a selector on a target (self/selector/2..4 integer or pointer
 * arguments); returns the x0 result and 1 on success. */
int mb_objc_perform_selector(void *target, void *sel, uint64_t a2,
                             uint64_t a3, uint64_t *ret);
/* Argument-type parsing: index 0 = return type, 1 = self, 2 = _cmd,
 * 3 = first user argument, ...  Returns 0 on success and -1 when out of
 * range or the buffer is too small (the encoding is NUL-terminated). */
int mb_objc_type_encoding_at(const char *types, int index, char *dst,
                             size_t cap);
/* First non-qualifier character of the index-th encoding (0 when out of
 * range).  mb_objc_type_size returns the ABI size of a basic encoding
 * (8 for object/pointer types, 0 for unknown/aggregate types). */
char mb_objc_type_char_at(const char *types, int index);
size_t mb_objc_type_size(char t);
/* Called from the object destroy path: releases retained arguments. */
void mb_objc_invocation_object_cleanup(void *obj);

#ifdef __cplusplus
}
#endif

#endif /* MB_OBJC_INVOCATION_H */
