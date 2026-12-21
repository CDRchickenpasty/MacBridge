/*
 * NSEvent.h — minimal NSEvent declaration (DD-E3 a).
 *
 * NSEvent objects are produced by the C/X11 backend as mb_nsevent records.
 * The C accessors (NSEvent_getType, NSEvent_getKeyCode, ...) remain the
 * supported interface in this milestone; ObjC message dispatch to NSEvent
 * is not claimed (documented gap in OBJC_COCOA_DESIGN.md).
 */
#ifndef MB_OBJC_NSEVENT_H
#define MB_OBJC_NSEVENT_H

#import "Foundation.h"

@interface NSEvent : NSObject
@end

#endif /* MB_OBJC_NSEVENT_H */
