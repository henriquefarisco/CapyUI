#ifndef CAPYUI_WINDOW_LAYOUT_H
#define CAPYUI_WINDOW_LAYOUT_H

#include "gui/window_manager.h"

#define AGUAS_MENUBAR_H 32
#define AGUAS_DOCK_H 68
#define AGUAS_DOCK_BOTTOM_MARGIN 10
#define AGUAS_DOCK_SAFE_BOTTOM (AGUAS_DOCK_H + AGUAS_DOCK_BOTTOM_MARGIN + 6)

void wm_fit_visible_windows(const struct window_manager *wm);
enum comp_cursor_kind wm_resize_cursor(const struct gui_window *win,
                                       int32_t x, int32_t y);

#endif
