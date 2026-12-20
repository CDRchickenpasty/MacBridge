/*
 * ns_responder.c — NSResponder responder chain and event delivery.
 *
 * Views chain to superview, then window, then the shared application.
 * NSApplication handles Cmd-Q in keyDown; other events walk the chain and
 * end at the application (no action dispatch, no text input).
 */
#include "ns_appkit_internal.h"

#include <stddef.h>

static uint32_t responder_kind(void *responder) {
    if (!responder) return 0;
    mb_ns_head_t *h = (mb_ns_head_t *)responder;
    if (h->magic != MB_NS_MAGIC) return 0;
    return h->kind;
}

void *NSResponder_nextResponder(void *responder) {
    uint32_t k = responder_kind(responder);
    if (k == MB_NS_KIND_VIEW) {
        struct mb_nsview *v = (struct mb_nsview *)responder;
        if (v->next_responder) return v->next_responder;
        if (v->superview) return v->superview;
        if (v->window) return v->window;
        return NULL;
    }
    if (k == MB_NS_KIND_WINDOW) {
        struct mb_nswindow *w = (struct mb_nswindow *)responder;
        if (w->next_responder) return w->next_responder;
        return (void *)mb_appkit_app_internal();
    }
    if (k == MB_NS_KIND_APPLICATION) {
        struct mb_nsapplication *a = (struct mb_nsapplication *)responder;
        return a->next_responder;
    }
    return NULL;
}

void NSResponder_setNextResponder(void *responder, void *next) {
    uint32_t k = responder_kind(responder);
    if (k == MB_NS_KIND_VIEW)
        ((struct mb_nsview *)responder)->next_responder = next;
    else if (k == MB_NS_KIND_WINDOW)
        ((struct mb_nswindow *)responder)->next_responder = next;
    else if (k == MB_NS_KIND_APPLICATION)
        ((struct mb_nsapplication *)responder)->next_responder = next;
}

static void chain_key(void *responder, void *event, int which) {
    void *next = NSResponder_nextResponder(responder);
    if (!next) return;
    if (which == 0) NSResponder_keyDown(next, event);
    else if (which == 1) NSResponder_keyUp(next, event);
    else if (which == 2) NSResponder_flagsChanged(next, event);
    else NSResponder_mouseDown(next, event);
}

void NSResponder_keyDown(void *responder, void *event) {
    uint32_t k = responder_kind(responder);
    if (k == MB_NS_KIND_APPLICATION) {
        NSApplication_keyDown(responder, event);
        return;
    }
    chain_key(responder, event, 0);
}

void NSResponder_keyUp(void *responder, void *event) {
    chain_key(responder, event, 1);
}

void NSResponder_flagsChanged(void *responder, void *event) {
    chain_key(responder, event, 2);
}

void NSResponder_mouseDown(void *responder, void *event) {
    chain_key(responder, event, 3);
}

void mb_appkit_dispatch_event(struct mb_nsevent *ev) {
    if (!ev) return;
    struct mb_nsapplication *app = mb_appkit_app_internal();
    struct mb_nswindow *w = mb_appkit_app_key_window();
    void *target = NULL;
    if (w)
        target = w->content_view ? (void *)w->content_view : (void *)w;
    else
        target = (void *)app;
    if (!target) return;
    switch (ev->type) {
        case NSEventTypeKeyDown:
            NSResponder_keyDown(target, ev);
            break;
        case NSEventTypeKeyUp:
            NSResponder_keyUp(target, ev);
            break;
        case NSEventTypeFlagsChanged:
            NSResponder_flagsChanged(target, ev);
            break;
        case NSEventTypeLeftMouseDown:
        case NSEventTypeRightMouseDown:
            NSResponder_mouseDown(target, ev);
            break;
        default:
            break;
    }
}
