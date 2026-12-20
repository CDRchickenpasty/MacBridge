/*
 * ns_event.c — minimal NSEvent accessors for the MacBridge AppKit subset.
 * Events are stack objects produced by the X11 backend; accessors are read-only.
 */
#include "ns_appkit_internal.h"

NSEventType NSEvent_getType(NSEvent *event) {
    return event ? event->type : (NSEventType)0;
}

unsigned short NSEvent_getKeyCode(NSEvent *event) {
    return event ? event->keycode : 0;
}

NSEventModifierFlags NSEvent_getModifierFlags(NSEvent *event) {
    return event ? event->flags : 0;
}

const char *NSEvent_getCharactersUTF8(NSEvent *event) {
    if (!event || event->chars_len == 0) return "";
    return event->chars;
}

void NSEvent_getLocationInWindow(NSEvent *event, NSPoint *out) {
    if (!out) return;
    if (!event) { *out = NSMakePoint(0, 0); return; }
    *out = event->loc;
}
