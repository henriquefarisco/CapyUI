#include "window_layout.h"
#include "util/kstring.h"
#include "gui/compositor.h"
#include "gui/compositor_v2.h"
#include <stddef.h>

void wm_init(struct window_manager *wm, uint32_t screen_w, uint32_t screen_h) {
  if (!wm) return;
  wm->drag_mode = WM_DRAG_NONE;
  wm->drag_window_id = 0;
  wm->screen_w = screen_w;
  wm->screen_h = screen_h;
}

/* Frame coordinates describe the client, not the title bar. */
static int32_t clamp(int32_t value, int32_t low, int32_t high) {
  if (value < low) value = low;
  return value > high ? high : value;
}

static int32_t client_top(void) {
  return AGUAS_MENUBAR_H + (int32_t)compositor_window_title_height();
}

void wm_fit_visible_windows(const struct window_manager *wm) {
  if (comp2_theme()->shell_mode != CAPY_SHELL_AGUAS) return;
  int32_t top = client_top(), right = (int32_t)wm->screen_w;
  int32_t bottom = (int32_t)wm->screen_h - AGUAS_DOCK_SAFE_BOTTOM;
  if (right <= 0 || bottom <= top) return;
  for (uint32_t i = 0; i < compositor_max_windows(); ++i) {
    struct gui_window *win = compositor_window_at_index(i);
    if (!win || !win->id || !win->visible || !win->decorated || win->minimized)
      continue;
    struct gui_rect *f = &win->frame;
    uint32_t w = (uint32_t)right, h = (uint32_t)(bottom - top);
    if (!win->maximized) {
      if (w > f->width) w = f->width;
      if (h > f->height) h = f->height;
    }
    if (win->resizable && (w != f->width || h != f->height))
      compositor_resize_window(win->id, w, h);
    int32_t xmax = f->width < (uint32_t)right ? right - (int32_t)f->width : 0;
    int32_t ymax = bottom - (int32_t)f->height;
    if (ymax < top) ymax = top;
    int32_t x = clamp(f->x, 0, xmax);
    int32_t y = clamp(f->y, top, ymax);
    if (x != f->x || y != f->y) compositor_move_window(win->id, x, y);
  }
}

#define CORNER_GRIP 16
enum comp_cursor_kind wm_resize_cursor(const struct gui_window *win,
                                       int32_t x, int32_t y) {
  if (!win || !win->resizable || !win->decorated || win->maximized)
    return COMP_CURSOR_ARROW;
  int32_t left = win->frame.x, right = left + (int32_t)win->frame.width;
  int32_t top = win->frame.y - (int32_t)compositor_window_title_height();
  int32_t bottom = win->frame.y + (int32_t)win->frame.height;
  if (x < left || x >= right || y < top || y >= bottom) return COMP_CURSOR_ARROW;
  int l = x < left + CORNER_GRIP, r = x >= right - CORNER_GRIP;
  int t = y < top + CORNER_GRIP, b = y >= bottom - CORNER_GRIP;
  if ((l && t) || (r && b)) return COMP_CURSOR_RESIZE_DIAG;
  if ((r && t) || (l && b)) return COMP_CURSOR_RESIZE_NESW;
  if (y >= win->frame.y && x >= right - WM_RESIZE_GRIP_WIDTH)
    return COMP_CURSOR_RESIZE_H;
  if (y >= bottom - WM_RESIZE_GRIP_WIDTH) return COMP_CURSOR_RESIZE_V;
  return COMP_CURSOR_ARROW;
}

void wm_handle_mouse_down(struct window_manager *wm, int32_t x, int32_t y,
                           uint8_t buttons) {
  if (!wm || !(buttons & 1)) return;
  struct gui_window *win = compositor_window_at(x, y);
  if (!win || !win->movable) return;
  compositor_focus_window(win->id);

  if (win->maximized) return;
  enum comp_cursor_kind cursor = wm_resize_cursor(win, x, y);
  if (cursor != COMP_CURSOR_ARROW) {
    enum wm_drag_mode resize_zone = cursor == COMP_CURSOR_RESIZE_H
        ? WM_DRAG_RESIZE_RIGHT : cursor == COMP_CURSOR_RESIZE_V
        ? WM_DRAG_RESIZE_BOTTOM : WM_DRAG_RESIZE_CORNER;
    wm->drag_win_x = win->frame.x;
    wm->drag_win_y = win->frame.y;
    wm->drag_mode = resize_zone;
    wm->drag_window_id = win->id;
    wm->drag_start_x = x;
    wm->drag_start_y = y;
    wm->drag_win_w = win->frame.width;
    wm->drag_win_h = win->frame.height;
    return;
  }

  if (win->decorated &&
      y >= win->frame.y - (int32_t)compositor_window_title_height() &&
      y < win->frame.y) {
    wm->drag_mode = WM_DRAG_MOVE;
    wm->drag_window_id = win->id;
    wm->drag_start_x = x;
    wm->drag_start_y = y;
    wm->drag_win_x = win->frame.x;
    wm->drag_win_y = win->frame.y;
    return;
  }
}

void wm_handle_mouse_move(struct window_manager *wm, int32_t x, int32_t y) {
  if (!wm || wm->drag_mode == WM_DRAG_NONE) return;
  int32_t dx = x - wm->drag_start_x;
  int32_t dy = y - wm->drag_start_y;
  if (wm->drag_mode == WM_DRAG_MOVE) {
    int32_t nx = wm->drag_win_x + dx;
    int32_t ny = wm->drag_win_y + dy;
    int32_t min_ny = comp2_theme()->shell_mode == CAPY_SHELL_AGUAS
                         ? client_top() : (int32_t)compositor_window_title_height();
    if (nx < WM_SNAP_THRESHOLD && nx > -WM_SNAP_THRESHOLD) nx = 0;
    if (ny < min_ny) ny = min_ny;
    compositor_move_window(wm->drag_window_id, nx, ny);
    return;
  }

  struct gui_window *win = compositor_get_window(wm->drag_window_id);
  if (!win) return;
  int corner = wm->drag_mode == WM_DRAG_RESIZE_CORNER;
  int left = corner && wm->drag_start_x < wm->drag_win_x + CORNER_GRIP;
  int upper = corner && wm->drag_start_y < wm->drag_win_y;
  int32_t x0 = wm->drag_win_x, y0 = wm->drag_win_y;
  int32_t w = (int32_t)wm->drag_win_w, h = (int32_t)wm->drag_win_h;
  int32_t x1 = x0 + w, y1 = y0 + h;
  int aguas = comp2_theme()->shell_mode == CAPY_SHELL_AGUAS;
  int32_t top = aguas ? client_top() : (int32_t)compositor_window_title_height();
  int32_t bottom = (int32_t)wm->screen_h - (aguas ? AGUAS_DOCK_SAFE_BOTTOM : 0);
  int32_t min_w = WM_MIN_WINDOW_W, min_h = WM_MIN_WINDOW_H;
  if (aguas && !win->gfx_owner_pid) {
    /* Reserve space for the smallest usable layout of each native client. */
    if (kstreq(win->title, "File Manager")) { min_w = 660; min_h = 300; }
    if (kstreq(win->title, "Settings")) { min_w = 600; min_h = 420; }
    if (kstreq(win->title, "CapyAI")) { min_w = 380; min_h = 300; }
    if (kstreq(win->title, "Text Editor")) { min_w = 580; min_h = 300; }
  }
  if (wm->drag_mode != WM_DRAG_RESIZE_BOTTOM) {
    int32_t limit = left ? x1 : (int32_t)wm->screen_w - x0;
    w = clamp(w + (left ? -dx : dx), min_w, limit);
  }
  if (wm->drag_mode != WM_DRAG_RESIZE_RIGHT) {
    int32_t limit = upper ? y1 - top : bottom - y0;
    h = clamp(h + (upper ? -dy : dy), min_h, limit);
  }
  if (w <= 0 || h <= 0) return;
  compositor_resize_window(win->id, (uint32_t)w, (uint32_t)h);
  /* Anchor the opposite corner even if allocation failed. */
  if (left || upper)
    compositor_move_window(win->id, left ? x1 - (int32_t)win->frame.width : x0,
                            upper ? y1 - (int32_t)win->frame.height : y0);
}

void wm_handle_mouse_up(struct window_manager *wm) {
  if (!wm) return;
  wm->drag_mode = WM_DRAG_NONE;
  wm->drag_window_id = 0;
}

void wm_snap_window(struct window_manager *wm, uint32_t window_id, int32_t x) {
  if (!wm) return;
  int right = x >= (int32_t)wm->screen_w - WM_SNAP_THRESHOLD;
  if (!right && x > WM_SNAP_THRESHOLD) return;
  int aguas = comp2_theme()->shell_mode == CAPY_SHELL_AGUAS;
  uint32_t top = aguas ? (uint32_t)client_top() : 0u;
  uint32_t reserved = top + (aguas ? AGUAS_DOCK_SAFE_BOTTOM : 32u);
  if (wm->screen_h <= reserved) return;
  uint32_t width = wm->screen_w / 2u;
  compositor_resize_window(window_id, width, wm->screen_h - reserved);
  compositor_move_window(window_id, right ? (int32_t)(wm->screen_w - width) : 0,
                         (int32_t)top);
}
