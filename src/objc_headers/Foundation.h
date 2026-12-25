/*
 * Foundation.h — minimal Foundation umbrella for MacBridge (DD-E3 a).
 *
 * Flat include path: compile ObjC guest code with -Isrc/objc_headers and
 * #import "Foundation.h".  No Apple SDK headers are included or copied.
 */
#ifndef MB_OBJC_FOUNDATION_H
#define MB_OBJC_FOUNDATION_H

#import "NSObject.h"
#import "NSString.h"
#import "NSArray.h"
#import "NSMutableArray.h"
#import "NSDictionary.h"
#import "NSMutableDictionary.h"
#import "NSNumber.h"
#import "NSData.h"
#import "NSException.h"
#import "NSError.h"
#import "NSThread.h"
#import "NSRunLoop.h"
#import "NSTimer.h"

/* Geometry: Apple's NSRect is four doubles (HFA in the ARM64 ABI). */
#ifndef MB_OBJC_NSGEOMETRY
#define MB_OBJC_NSGEOMETRY
typedef double CGFloat;
typedef struct { CGFloat x; CGFloat y; } NSPoint;
typedef struct { CGFloat width; CGFloat height; } NSSize;
typedef struct { NSPoint origin; NSSize size; } NSRect;
static inline NSPoint NSMakePoint(CGFloat x, CGFloat y) {
    NSPoint p = { x, y }; return p;
}
static inline NSSize NSMakeSize(CGFloat w, CGFloat h) {
    NSSize s = { w, h }; return s;
}
static inline NSRect NSMakeRect(CGFloat x, CGFloat y, CGFloat w, CGFloat h) {
    NSRect r = { { x, y }, { w, h } }; return r;
}
#endif

extern void NSLog(NSString *format, ...);

#endif /* MB_OBJC_FOUNDATION_H */
