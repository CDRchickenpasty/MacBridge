/*
 * x11_backend.h — X11 window-server backend for the MacBridge AppKit subset.
 * Agent D; not part of the guest contract.
 */
#ifndef MB_X11_BACKEND_H
#define MB_X11_BACKEND_H

struct mb_nswindow;

int mb_x11_init(void);
void mb_x11_shutdown(void);
int mb_x11_is_open(void);
int mb_x11_fd(void);
int mb_x11_create_window(struct mb_nswindow *w);
void mb_x11_destroy_window(struct mb_nswindow *w);
void mb_x11_map_window(struct mb_nswindow *w);
void mb_x11_unmap_window(struct mb_nswindow *w);
void mb_x11_set_title(struct mb_nswindow *w);
void mb_x11_redraw_window(struct mb_nswindow *w);
void mb_x11_pump(void);

#endif /* MB_X11_BACKEND_H */
