#include "internal/aguas_shell.h"

#include "gui/taskbar.h"

#include <stddef.h>

#define PREVIEW_CARD_W 192
#define PREVIEW_CARD_H 136
#define PREVIEW_GAP 12

static void preview_panel_bounds(int count, struct gui_rect *out) {
  struct gui_rect dock;
  uint32_t sw = g_aguas.ds ? g_aguas.ds->screen_w : 1280u;
  int32_t w;
  int32_t x;
  if (!out) return;
  if (count <= 0) {
    *out = (struct gui_rect){0, 0, 0u, 0u};
    return;
  }
  if (count > 4) count = 4;
  aguas_dock_bounds(&dock);
  w = count * PREVIEW_CARD_W + (count - 1) * PREVIEW_GAP + 24;
  x = aguas_dock_slot_center_x((uint8_t)g_aguas.dock_preview_idx) - w / 2;
  if (x < 12) x = 12;
  if (x + w > (int32_t)sw - 12) x = (int32_t)sw - w - 12;
  out->x = x;
  out->y = dock.y - PREVIEW_CARD_H - 36;
  out->width = (uint32_t)w;
  out->height = PREVIEW_CARD_H + 22u;
}

int aguas_dock_preview_bounds(struct gui_rect *out) {
  struct gui_window *wins[4];
  int count;
  if (!g_aguas.dock_preview_open || g_aguas.dock_preview_idx < 0) return 0;
  count = aguas_shell_count_app_windows((uint8_t)g_aguas.dock_preview_idx, wins, 4);
  if (count <= 0) return 0;
  preview_panel_bounds(count, out);
  return 1;
}

static void preview_card_rect(int count, int card_idx, struct gui_rect *out) {
  struct gui_rect panel;
  preview_panel_bounds(count, &panel);
  if (!out) return;
  out->x = panel.x + 12 + card_idx * (PREVIEW_CARD_W + PREVIEW_GAP);
  out->y = panel.y + 11;
  out->width = PREVIEW_CARD_W;
  out->height = PREVIEW_CARD_H;
}

static void preview_blit_thumbnail(struct gui_surface *dst,
                                   const struct gui_rect *box,
                                   const struct gui_window *win) {
  uint32_t dst_stride = dst->pitch / 4u;
  uint32_t src_stride;
  const uint32_t *src;
  if (!win || !win->surface.pixels || win->surface.width == 0u ||
      win->surface.height == 0u) {
    return;
  }
  src = win->surface.pixels;
  src_stride = win->surface.pitch / 4u;
  for (uint32_t dy = 0u; dy < box->height; ++dy) {
    int32_t py = box->y + (int32_t)dy;
    uint32_t sy = (dy * win->surface.height) / box->height;
    uint32_t *drow;
    const uint32_t *srow;
    if (py < 0 || (uint32_t)py >= dst->height) continue;
    drow = dst->pixels + (size_t)py * dst_stride;
    srow = src + (size_t)sy * src_stride;
    for (uint32_t dx = 0u; dx < box->width; ++dx) {
      int32_t px = box->x + (int32_t)dx;
      uint32_t sx = (dx * win->surface.width) / box->width;
      if (px < 0 || (uint32_t)px >= dst->width) continue;
      drow[px] = srow[sx];
    }
  }
}

void aguas_dock_preview_paint(struct gui_surface *s) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  struct gui_window *wins[4];
  struct gui_rect panel;
  int count;
  if (!g_aguas.dock_preview_open || g_aguas.dock_preview_idx < 0) return;
  count = aguas_shell_count_app_windows((uint8_t)g_aguas.dock_preview_idx, wins, 4);
  if (count <= 0) return;
  if (count > 4) count = 4;

  preview_panel_bounds(count, &panel);
  aguas_draw_glass_panel(s, &panel, 18u, 236u);

  for (int i = 0; i < count; ++i) {
    struct gui_rect cr;
    struct gui_rect thumb;
    struct gui_rect close_r;
    int hov = (g_aguas.dock_preview_hover_card == i);
    preview_card_rect(count, i, &cr);
    comp2_fill_rounded_rect(s, NULL, &cr, 12u,
                            hov ? t2->selection_bg : t2->card_bg, 245u);
    comp2_stroke_rounded_rect(s, NULL, &cr, 12u, 1u,
                              hov ? t2->accent : t2->border_subtle, 220u);

    comp2_draw_app_plaque(s, NULL, cr.x + 8, cr.y + 7, 18u,
                          (uint8_t)g_aguas.dock_preview_idx, 255u);
    comp2_draw_text_ellipsized(s, NULL, cr.x + 32, cr.y + 8, 126u,
                               CAPY_FONT_CAPTION, wins[i]->title,
                               t2->text_primary, 255u);

    close_r = (struct gui_rect){cr.x + (int32_t)cr.width - 26, cr.y + 6, 18u, 18u};
    comp2_fill_rounded_rect(s, NULL, &close_r, 9u,
                            (hov && g_aguas.dock_preview_hover_close)
                                ? t2->danger_bg
                                : t2->sidebar_bg,
                            235u);
    {
      uint32_t xcol = (hov && g_aguas.dock_preview_hover_close)
                          ? t2->danger_fg
                          : t2->text_secondary;
      int32_t xcx = close_r.x + 9;
      int32_t xcy = close_r.y + 9;
      comp2_draw_line_aa(s, NULL, xcx - 3, xcy - 3, xcx + 3, xcy + 3, xcol, 255u);
      comp2_draw_line_aa(s, NULL, xcx - 3, xcy + 3, xcx + 3, xcy - 3, xcol, 255u);
    }

    thumb = (struct gui_rect){cr.x + 8, cr.y + 30, cr.width - 16u, cr.height - 38u};
    if (wins[i]->is_private) {
      uint32_t pw = comp2_measure_text(CAPY_FONT_CAPTION, "Janela privada");
      int32_t px = thumb.x + ((int32_t)thumb.width - (int32_t)pw) / 2;
      comp2_fill_rounded_rect(s, NULL, &thumb, 10u, t2->sidebar_bg, 255u);
      comp2_draw_icon(s, NULL, thumb.x + (int32_t)thumb.width / 2 - 12,
                      thumb.y + 18, 24u, CAPY_ICON_LOCK, t2->accent, 255u);
      comp2_draw_text(s, NULL, px, thumb.y + 52, CAPY_FONT_CAPTION,
                      "Janela privada", t2->text_secondary, 255u);
    } else {
      preview_blit_thumbnail(s, &thumb, wins[i]);
      comp2_stroke_rounded_rect(s, NULL, &thumb, 6u, 1u, t2->border_subtle, 180u);
    }
  }
}

int aguas_dock_preview_handle_mouse_down(int32_t x, int32_t y) {
  struct gui_window *wins[4];
  struct gui_rect panel;
  int count;
  if (!g_aguas.dock_preview_open || g_aguas.dock_preview_idx < 0) return 0;
  count = aguas_shell_count_app_windows((uint8_t)g_aguas.dock_preview_idx, wins, 4);
  if (count <= 0) return 0;
  if (count > 4) count = 4;
  preview_panel_bounds(count, &panel);
  if (!aguas_pt_in_rect(x, y, &panel)) {
    g_aguas.dock_preview_open = 0;
    g_aguas.dock_preview_idx = -1;
    compositor_invalidate_all();
    return 0;
  }
  for (int i = 0; i < count; ++i) {
    struct gui_rect cr;
    struct gui_rect close_r;
    preview_card_rect(count, i, &cr);
    close_r = (struct gui_rect){cr.x + (int32_t)cr.width - 26, cr.y + 6, 18u, 18u};
    if (aguas_pt_in_rect(x, y, &close_r)) {
      uint32_t wid = wins[i]->id;
      if (g_aguas.ds) taskbar_remove_window(&g_aguas.ds->taskbar, wid);
      compositor_destroy_window(wid);
      if (count <= 1) {
        g_aguas.dock_preview_open = 0;
        g_aguas.dock_preview_idx = -1;
      }
      compositor_invalidate_all();
      return 1;
    }
    if (aguas_pt_in_rect(x, y, &cr)) {
      uint32_t wid = wins[i]->id;
      g_aguas.dock_preview_open = 0;
      g_aguas.dock_preview_idx = -1;
      compositor_set_active_workspace(wins[i]->workspace_id);
      compositor_show_window(wid);
      compositor_focus_window(wid);
      if (g_aguas.ds) taskbar_set_focused(&g_aguas.ds->taskbar, wid);
      compositor_invalidate_all();
      return 1;
    }
  }
  return 1;
}

int aguas_dock_preview_handle_mouse_move(int32_t x, int32_t y) {
  struct gui_window *wins[4];
  struct gui_rect panel;
  struct gui_rect dock;
  int count;
  int next_card = -1;
  int next_close = 0;
  if (!g_aguas.dock_preview_open || g_aguas.dock_preview_idx < 0) return 0;
  count = aguas_shell_count_app_windows((uint8_t)g_aguas.dock_preview_idx, wins, 4);
  if (count <= 0) {
    g_aguas.dock_preview_open = 0;
    return 0;
  }
  if (count > 4) count = 4;
  preview_panel_bounds(count, &panel);
  aguas_dock_bounds(&dock);
  if (aguas_pt_in_rect(x, y, &panel)) {
    for (int i = 0; i < count; ++i) {
      struct gui_rect cr;
      preview_card_rect(count, i, &cr);
      if (aguas_pt_in_rect(x, y, &cr)) {
        struct gui_rect close_r = {cr.x + (int32_t)cr.width - 26, cr.y + 6, 18u, 18u};
        next_card = i;
        next_close = aguas_pt_in_rect(x, y, &close_r);
        break;
      }
    }
    if (next_card != g_aguas.dock_preview_hover_card ||
        next_close != g_aguas.dock_preview_hover_close) {
      g_aguas.dock_preview_hover_card = next_card;
      g_aguas.dock_preview_hover_close = next_close;
      compositor_invalidate_all();
    }
    return 1;
  }
  /* Keep open while pointer is inside the Dock strip or small bridge gap. */
  if (y >= panel.y + (int32_t)panel.height && y <= dock.y + (int32_t)dock.height &&
      x >= panel.x - 16 && x <= panel.x + (int32_t)panel.width + 16) {
    return 0;
  }
  g_aguas.dock_preview_open = 0;
  g_aguas.dock_preview_idx = -1;
  g_aguas.dock_preview_hover_card = -1;
  compositor_invalidate_all();
  return 0;
}
