#include "internal/aguas_shell.h"

#include "arch/x86_64/timebase.h"
#include "gui/taskbar.h"

#include <stddef.h>

#define DOCK_PLAQUE_SIZE 48
#define DOCK_STEP 54
#define DOCK_DIVIDER_GAP 12
#define DOCK_PAD_X 14

void aguas_dock_bounds(struct gui_rect *out) {
  uint32_t sw = g_aguas.ds ? g_aguas.ds->screen_w : 1280u;
  uint32_t sh = g_aguas.ds ? g_aguas.ds->screen_h : 720u;
  uint32_t w = (uint32_t)(CAPY_PLAQUE_COUNT * DOCK_STEP + DOCK_DIVIDER_GAP +
                          DOCK_PAD_X * 2 - (DOCK_STEP - DOCK_PLAQUE_SIZE));
  if (w + 24u > sw) w = sw - 24u;
  if (!out) return;
  out->x = (int32_t)(sw - w) / 2;
  out->y = (int32_t)sh - AGUAS_DOCK_H - AGUAS_DOCK_BOTTOM_MARGIN;
  out->width = w;
  out->height = AGUAS_DOCK_H;
}

static void dock_slot_rect(int idx, struct gui_rect *out) {
  struct gui_rect dock;
  int32_t x;
  aguas_dock_bounds(&dock);
  x = dock.x + DOCK_PAD_X + idx * DOCK_STEP;
  if (idx >= (int)CAPY_PLAQUE_SETTINGS) x += DOCK_DIVIDER_GAP;
  if (out) {
    out->x = x;
    out->y = dock.y + 8;
    out->width = DOCK_PLAQUE_SIZE;
    out->height = DOCK_PLAQUE_SIZE;
  }
}

int aguas_dock_icon_at(int32_t x, int32_t y) {
  struct gui_rect dock;
  aguas_dock_bounds(&dock);
  if (!aguas_pt_in_rect(x, y, &dock)) return -1;
  for (int i = 0; i < (int)CAPY_PLAQUE_COUNT; ++i) {
    struct gui_rect sr;
    dock_slot_rect(i, &sr);
    sr.x -= 2;
    sr.width += 4u;
    sr.y -= 6;
    sr.height += 12u;
    if (aguas_pt_in_rect(x, y, &sr)) return i;
  }
  return -1;
}

void aguas_dock_paint(struct gui_surface *s) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  uint32_t count = 0u;
  const struct aguas_app_entry *apps = aguas_shell_apps(&count);
  struct gui_rect dock;
  aguas_dock_bounds(&dock);
  aguas_draw_glass_panel(s, &dock, 22u, t2->dark_mode ? 222u : 210u);

  for (int i = 0; i < (int)count; ++i) {
    struct gui_rect sr;
    struct gui_window *wins[4];
    int nwin = aguas_shell_count_app_windows((uint8_t)i, wins, 4);
    int is_focused = 0;
    for (int k = 0; k < nwin; ++k) {
      if (wins[k]->focused) { is_focused = 1; break; }
    }
    dock_slot_rect(i, &sr);

    if (i == (int)CAPY_PLAQUE_SETTINGS) {
      struct gui_rect div_r = {sr.x - 8, dock.y + 14, 1u, (uint32_t)AGUAS_DOCK_H - 28u};
      comp2_fill_rect_alpha(s, NULL, &div_r, t2->border_strong, 180u);
    }

    if (g_aguas.dock_hover_idx == i) {
      struct gui_rect halo = {sr.x - 3, sr.y - 3, sr.width + 6u, sr.height + 6u};
      comp2_fill_rounded_rect(s, NULL, &halo, 14u, t2->selection_bg, 190u);
    }

    comp2_draw_app_plaque(s, NULL, sr.x, sr.y, DOCK_PLAQUE_SIZE, apps[i].plaque_id,
                          255u);

    /* Running / focused indicator dot or pill directly below icon. */
    if (is_focused) {
      struct gui_rect dash = {sr.x + (DOCK_PLAQUE_SIZE - 16) / 2,
                              sr.y + DOCK_PLAQUE_SIZE + 4, 16u, 4u};
      comp2_fill_rounded_rect(s, NULL, &dash, 2u, t2->accent, 255u);
    } else if (nwin > 0) {
      comp2_draw_circle_aa(s, NULL, sr.x + DOCK_PLAQUE_SIZE / 2,
                           sr.y + DOCK_PLAQUE_SIZE + 6, 3, t2->text_secondary,
                           235u);
    }

    /* Tooltip pill when hovered and preview popover is not open yet. */
    if (g_aguas.dock_hover_idx == i && !g_aguas.dock_preview_open &&
        g_aguas.overlay == AGUAS_OV_NONE) {
      uint32_t tw = comp2_measure_text(CAPY_FONT_CAPTION, apps[i].label) + 18u;
      struct gui_rect tip = {sr.x + (int32_t)(DOCK_PLAQUE_SIZE - (int32_t)tw) / 2,
                             dock.y - 30, tw, 24u};
      if (tip.x < 8) tip.x = 8;
      if (tip.x + (int32_t)tip.width > (int32_t)s->width - 8) {
        tip.x = (int32_t)s->width - (int32_t)tip.width - 8;
      }
      aguas_draw_glass_panel(s, &tip, 8u, 236u);
      comp2_draw_text(s, NULL, tip.x + 9, tip.y + 5, CAPY_FONT_CAPTION,
                      apps[i].label, t2->text_primary, 255u);
    }
  }
}

int aguas_dock_handle_mouse_down(int32_t x, int32_t y) {
  int idx = aguas_dock_icon_at(x, y);
  if (idx < 0) return 0;
  struct gui_window *win = aguas_shell_find_app_window((uint8_t)idx);
  aguas_shell_close_overlays();
  if (win) {
    if (win->minimized || !win->visible) compositor_show_window(win->id);
    if (win->workspace_id != compositor_active_workspace()) {
      compositor_set_active_workspace(win->workspace_id);
    }
    compositor_focus_window(win->id);
    if (g_aguas.ds) taskbar_set_focused(&g_aguas.ds->taskbar, win->id);
    compositor_invalidate_all();
    return 1;
  }
  aguas_shell_launch_app_by_plaque((uint8_t)idx);
  return 1;
}

int aguas_dock_handle_right_click(int32_t x, int32_t y) {
  int idx = aguas_dock_icon_at(x, y);
  struct gui_rect dock;
  struct gui_rect sr;
  if (idx < 0) return 0;
  aguas_dock_bounds(&dock);
  dock_slot_rect(idx, &sr);
  g_aguas.dock_preview_open = 0;
  g_aguas.dock_context_idx = idx;
  g_aguas.dock_ctx_x = sr.x - 40;
  if (g_aguas.dock_ctx_x < 10) g_aguas.dock_ctx_x = 10;
  if (g_aguas.dock_ctx_x + 190 > (int32_t)(g_aguas.ds ? g_aguas.ds->screen_w : 1280u)) {
    g_aguas.dock_ctx_x = (int32_t)(g_aguas.ds ? g_aguas.ds->screen_w : 1280u) - 196;
  }
  g_aguas.dock_ctx_y = dock.y - 118;
  g_aguas.hover_dock_ctx_row = -1;
  g_aguas.overlay = AGUAS_OV_DOCK_CONTEXT;
  compositor_invalidate_all();
  return 1;
}

int aguas_dock_handle_mouse_move(int32_t x, int32_t y) {
  int idx = aguas_dock_icon_at(x, y);
  int prev = g_aguas.dock_hover_idx;
  if (idx != prev) {
    g_aguas.dock_hover_idx = idx;
    g_aguas.dock_hover_since_us = idx >= 0 ? x64_timebase_now_us() : 0u;
    if (g_aguas.dock_preview_open && idx >= 0 && idx != g_aguas.dock_preview_idx) {
      if (aguas_shell_count_app_windows((uint8_t)idx, NULL, 1) > 0) {
        g_aguas.dock_preview_idx = idx;
      } else {
        g_aguas.dock_preview_open = 0;
        g_aguas.dock_preview_idx = -1;
      }
    }
    compositor_invalidate_all();
  }
  return idx >= 0;
}

void aguas_dock_context_paint(struct gui_surface *s) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  static const char *const opts[3] = {
      "Abrir / Focar", "Minimizar / Restaurar", "Fechar aplicativo"};
  struct gui_rect r = {g_aguas.dock_ctx_x, g_aguas.dock_ctx_y, 186u, 110u};
  aguas_draw_glass_panel(s, &r, 14u, 236u);
  for (int i = 0; i < 3; ++i) {
    struct gui_rect rr = {r.x + 8, r.y + 8 + i * 32, r.width - 16u, 28u};
    int hov = (g_aguas.hover_dock_ctx_row == i);
    uint32_t fg = (i == 2) ? (hov ? t2->danger_fg : t2->danger_bg)
                           : (hov ? t2->selection_fg : t2->text_primary);
    if (hov) {
      comp2_fill_rounded_rect(s, NULL, &rr, 8u,
                              (i == 2) ? t2->danger_bg : t2->selection_bg, 235u);
    }
    comp2_draw_text(s, NULL, rr.x + 10, rr.y + 6, CAPY_FONT_BODY, opts[i], fg,
                    255u);
  }
}

int aguas_dock_context_handle_mouse_down(int32_t x, int32_t y) {
  struct gui_rect r = {g_aguas.dock_ctx_x, g_aguas.dock_ctx_y, 186u, 110u};
  int idx = g_aguas.dock_context_idx;
  if (!aguas_pt_in_rect(x, y, &r)) return 0;
  for (int i = 0; i < 3; ++i) {
    struct gui_rect rr = {r.x + 8, r.y + 8 + i * 32, r.width - 16u, 28u};
    if (aguas_pt_in_rect(x, y, &rr)) {
      struct gui_window *win = aguas_shell_find_app_window((uint8_t)idx);
      aguas_shell_close_overlays();
      if (i == 0) {
        if (win) {
          compositor_show_window(win->id);
          compositor_focus_window(win->id);
        } else {
          aguas_shell_launch_app_by_plaque((uint8_t)idx);
        }
      } else if (i == 1 && win) {
        if (win->minimized || !win->visible) {
          compositor_show_window(win->id);
          compositor_focus_window(win->id);
        } else {
          compositor_minimize_window(win->id);
        }
      } else if (i == 2 && win) {
        compositor_destroy_window(win->id);
      }
      return 1;
    }
  }
  return 1;
}

int aguas_dock_context_handle_mouse_move(int32_t x, int32_t y) {
  struct gui_rect r = {g_aguas.dock_ctx_x, g_aguas.dock_ctx_y, 186u, 110u};
  int next = -1;
  if (aguas_pt_in_rect(x, y, &r)) {
    for (int i = 0; i < 3; ++i) {
      struct gui_rect rr = {r.x + 8, r.y + 8 + i * 32, r.width - 16u, 28u};
      if (aguas_pt_in_rect(x, y, &rr)) { next = i; break; }
    }
  }
  if (next != g_aguas.hover_dock_ctx_row) {
    g_aguas.hover_dock_ctx_row = next;
    compositor_invalidate_all();
  }
  return next >= 0;
}
