#include "internal/aguas_shell.h"

#include "apps/task_manager.h"
#include "drivers/input/keyboard_layout.h"
#include "gui/taskbar.h"

#include <stddef.h>

static const char *const k_ws_names[4] = {
    "Trabalho", "Pessoal", "Espa\xc3\xa7" "o 3", "Espa\xc3\xa7" "o 4"};

static void ws_topbar_bounds(uint32_t sw, struct gui_rect *out_pill,
                             struct gui_rect *out_cont) {
  int32_t pw = g_aguas.ws_count * 108 + 52;
  int32_t px = ((int32_t)sw - pw) / 2;
  if (px < 16) px = 16;
  if (out_pill) {
    *out_pill = (struct gui_rect){px, 48, (uint32_t)pw, 40u};
  }
  if (out_cont) {
    *out_cont = (struct gui_rect){(int32_t)sw - 178, 48, 162u, 40u};
  }
}

static int ws_collect_windows(uint8_t ws, struct gui_window **out, int max_out) {
  uint32_t max_w = compositor_max_windows();
  int count = 0;
  for (uint32_t i = 0u; i < max_w && count < max_out; ++i) {
    struct gui_window *w = compositor_window_at_index(i);
    if (!w || !w->decorated || w->workspace_id != ws) continue;
    out[count++] = w;
  }
  return count;
}

static void ws_card_rect(uint32_t sw, uint32_t sh, int count, int idx,
                         struct gui_rect *out) {
  int cols = count <= 1 ? 1 : (count == 2 ? 2 : 3);
  int rows = (count + cols - 1) / cols;
  int32_t area_y = 104;
  int32_t area_h = (int32_t)sh - area_y - AGUAS_DOCK_SAFE_BOTTOM - 12;
  int32_t cw = cols == 1 ? 460 : (cols == 2 ? 340 : 280);
  int32_t ch = rows <= 1 ? (area_h > 320 ? 300 : area_h - 16) : (area_h - 32) / 2;
  int col = idx % cols;
  int row = idx / cols;
  int32_t total_w = cols * cw + (cols - 1) * 20;
  int32_t x0 = ((int32_t)sw - total_w) / 2;
  int32_t total_h = rows * ch + (rows - 1) * 18;
  int32_t y0 = area_y + (area_h - total_h) / 2;
  if (ch < 130) ch = 130;
  if (!out) return;
  out->x = x0 + col * (cw + 20);
  out->y = y0 + row * (ch + 18);
  out->width = (uint32_t)cw;
  out->height = (uint32_t)ch;
}

static void ws_blit_card(struct gui_surface *dst, const struct gui_rect *box,
                         struct gui_window *win) {
  uint32_t d_stride = dst->pitch / 4u;
  uint32_t s_stride;
  uint32_t x_step_q16, y_step_q16;
  const uint32_t *src;
  if (!dst || !dst->pixels || !win || !win->surface.pixels ||
      win->surface.width == 0u || win->surface.height == 0u ||
      box->width == 0u || box->height == 0u) {
    return;
  }
  if (win->content_dirty && win->on_paint) {
    win->on_paint(win);
    win->content_dirty = 0u;
  }
  int32_t x0 = box->x < 0 ? 0 : box->x;
  int32_t y0 = box->y < 0 ? 0 : box->y;
  int32_t x1 = box->x + (int32_t)box->width;
  int32_t y1 = box->y + (int32_t)box->height;
  if (x1 > (int32_t)dst->width) x1 = (int32_t)dst->width;
  if (y1 > (int32_t)dst->height) y1 = (int32_t)dst->height;
  if (x0 >= x1 || y0 >= y1) return;

  src = win->surface.pixels;
  s_stride = win->surface.pitch / 4u;
  x_step_q16 = ((uint32_t)win->surface.width << 16) / box->width;
  y_step_q16 = ((uint32_t)win->surface.height << 16) / box->height;
  uint32_t sx0_q16 = (uint32_t)(x0 - box->x) * x_step_q16;
  uint32_t sy_q16 = (uint32_t)(y0 - box->y) * y_step_q16;
  uint32_t cw = (uint32_t)(x1 - x0);
  uint32_t sw = win->surface.width;
  uint32_t sh = win->surface.height;

  for (int32_t py = y0; py < y1; ++py) {
    uint32_t sy = sy_q16 >> 16;
    sy_q16 += y_step_q16;
    if (sy >= sh) sy = sh - 1u;
    uint32_t *drow = dst->pixels + (size_t)py * d_stride + (size_t)x0;
    const uint32_t *srow = src + (size_t)sy * s_stride;
    uint32_t sx_q16 = sx0_q16;
    uint32_t dx = 0u;
    for (; dx + 4u <= cw; dx += 4u) {
      uint32_t i0 = sx_q16 >> 16; sx_q16 += x_step_q16; if (i0 >= sw) i0 = sw - 1u;
      uint32_t i1 = sx_q16 >> 16; sx_q16 += x_step_q16; if (i1 >= sw) i1 = sw - 1u;
      uint32_t i2 = sx_q16 >> 16; sx_q16 += x_step_q16; if (i2 >= sw) i2 = sw - 1u;
      uint32_t i3 = sx_q16 >> 16; sx_q16 += x_step_q16; if (i3 >= sw) i3 = sw - 1u;
      drow[dx] = srow[i0];
      drow[dx + 1u] = srow[i1];
      drow[dx + 2u] = srow[i2];
      drow[dx + 3u] = srow[i3];
    }
    for (; dx < cw; ++dx) {
      uint32_t sx = sx_q16 >> 16;
      sx_q16 += x_step_q16;
      if (sx >= sw) sx = sw - 1u;
      drow[dx] = srow[sx];
    }
  }
}

void aguas_workspaces_paint(struct gui_surface *s) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  struct gui_rect scrim = {0, AGUAS_MENUBAR_H, s->width,
                           s->height > (uint32_t)AGUAS_MENUBAR_H
                               ? s->height - (uint32_t)AGUAS_MENUBAR_H
                               : s->height};
  struct gui_rect pill, cont_btn;
  struct gui_window *wins[6];
  uint8_t cur_ws = compositor_active_workspace();
  int count;

  if (!t2->reduce_transparency && !t2->max_performance) {
    comp2_backdrop_blur_region(s, comp2_render_clip(), &scrim, 10u,
                               t2->desktop_scrim, 148u, 0u, 0u, 0u);
  } else {
    comp2_fill_rect_alpha(s, NULL, &scrim, t2->desktop_scrim, 210u);
  }

  /* Top centered workspace pill + Ver conteineres button (04-espacos.png). */
  ws_topbar_bounds(s->width, &pill, &cont_btn);
  aguas_draw_glass_panel(s, &pill, 18u, 224u);
  for (int i = 0; i < g_aguas.ws_count; ++i) {
    struct gui_rect wr = {pill.x + 6 + i * 108, pill.y + 5, 102u, 30u};
    int active = ((int)cur_ws == i);
    int hov = (g_aguas.ws_hover_pill == i);
    if (active) {
      comp2_fill_rounded_rect(s, NULL, &wr, 13u,
                              hov ? comp2_adjust_brightness(t2->accent, 114u) : t2->accent,
                              240u);
    } else if (hov) {
      comp2_fill_rounded_rect(s, NULL, &wr, 13u, t2->selection_bg, 200u);
    }
    comp2_draw_text(s, NULL, wr.x + 18, wr.y + 7, CAPY_FONT_BODY, k_ws_names[i],
                    active ? 0x00FFFFFFu : t2->text_primary, 255u);
  }
  {
    struct gui_rect plus = {pill.x + (int32_t)pill.width - 42, pill.y + 5, 34u, 30u};
    int hov = (g_aguas.ws_hover_pill == 4);
    comp2_fill_rounded_rect(s, NULL, &plus, 12u,
                            hov ? t2->selection_bg : t2->sidebar_bg, 225u);
    comp2_draw_icon(s, NULL, plus.x + 9, plus.y + 7, 16u, CAPY_ICON_PLUS,
                    hov ? t2->accent : t2->text_primary, 255u);
  }

  aguas_draw_glass_panel(s, &cont_btn, 16u, 228u);
  if (g_aguas.ws_hover_pill == 5) {
    comp2_fill_rounded_rect(s, NULL, &cont_btn, 16u, t2->selection_bg, 190u);
  }
  comp2_draw_icon(s, NULL, cont_btn.x + 12, cont_btn.y + 12, 16u,
                  CAPY_ICON_CHART_LINE, t2->accent, 255u);
  comp2_draw_text(s, NULL, cont_btn.x + 34, cont_btn.y + 11, CAPY_FONT_BODY,
                  "Ver cont\xc3\xaa" "ineres", t2->text_primary, 255u);

  count = ws_collect_windows(cur_ws, wins, 6);
  if (count == 0) {
    int32_t mx = (int32_t)s->width / 2 - 120;
    int32_t my = (int32_t)s->height / 2 - 20;
    comp2_draw_text(s, NULL, mx, my, CAPY_FONT_HEADING,
                    "Nenhuma janela neste espa\xc3\xa7" "o", 0x00FFFFFFu, 235u);
    return;
  }

  for (int i = 0; i < count; ++i) {
    struct gui_rect cr, thumb;
    int hov = (g_aguas.ws_hover_idx == i);
    ws_card_rect(s->width, s->height, count, i, &cr);
    comp2_draw_shadow(s, NULL, &cr, 16u, 8, 16u, t2->shadow_rgb,
                      t2->dark_mode ? 72u : 38u);
    comp2_fill_rounded_rect(s, NULL, &cr, 16u, t2->panel_bg, 255u);
    comp2_stroke_rounded_rect(s, NULL, &cr, 16u, 1u, t2->border_subtle, 180u);
    if (hov) {
      comp2_stroke_rounded_rect(s, NULL, &cr, 16u, 2u, t2->accent, 255u);
    }
    comp2_draw_app_plaque(s, NULL, cr.x + 12, cr.y + 10, 22u,
                          wins[i]->app_plaque_id, 255u);
    comp2_draw_text_ellipsized(s, NULL, cr.x + 42, cr.y + 12, cr.width - 56u,
                               CAPY_FONT_BODY, wins[i]->title,
                               t2->text_primary, 255u);
    thumb = (struct gui_rect){cr.x + 12, cr.y + 40, cr.width - 24u, cr.height - 52u};
    if (wins[i]->is_private) {
      comp2_fill_rounded_rect(s, NULL, &thumb, 10u, t2->sidebar_bg, 255u);
      comp2_draw_icon(s, NULL, thumb.x + (int32_t)thumb.width / 2 - 14,
                      thumb.y + (int32_t)thumb.height / 2 - 22, 28u,
                      CAPY_ICON_LOCK, t2->accent, 255u);
      comp2_draw_text(s, NULL, thumb.x + (int32_t)thumb.width / 2 - 52,
                      thumb.y + (int32_t)thumb.height / 2 + 12,
                      CAPY_FONT_CAPTION, "Conte\xc3\xba" "do privado",
                      t2->text_secondary, 255u);
    } else {
      ws_blit_card(s, &thumb, wins[i]);
      comp2_stroke_rounded_rect(s, NULL, &thumb, 8u, 1u, t2->border_subtle, 180u);
    }
  }
}

int aguas_workspaces_handle_mouse_down(int32_t x, int32_t y) {
  uint32_t sw = g_aguas.ds ? g_aguas.ds->screen_w : 1280u;
  uint32_t sh = g_aguas.ds ? g_aguas.ds->screen_h : 720u;
  struct gui_rect pill, cont_btn, plus;
  struct gui_window *wins[6];
  int count;

  ws_topbar_bounds(sw, &pill, &cont_btn);
  if (aguas_pt_in_rect(x, y, &cont_btn)) {
    aguas_shell_close_overlays();
    task_manager_open_view(TASK_MANAGER_VIEW_CONTAINERS);
    return 1;
  }
  plus = (struct gui_rect){pill.x + (int32_t)pill.width - 42, pill.y + 5, 34u, 30u};
  if (aguas_pt_in_rect(x, y, &plus)) {
    if (g_aguas.ws_count < 4) g_aguas.ws_count++;
    compositor_set_active_workspace((uint8_t)(g_aguas.ws_count - 1));
    compositor_invalidate_all();
    return 1;
  }
  if (aguas_pt_in_rect(x, y, &pill)) {
    for (int i = 0; i < g_aguas.ws_count; ++i) {
      struct gui_rect wr = {pill.x + 6 + i * 108, pill.y + 5, 102u, 30u};
      if (aguas_pt_in_rect(x, y, &wr)) {
        compositor_set_active_workspace((uint8_t)i);
        compositor_invalidate_all();
        return 1;
      }
    }
    return 1;
  }

  count = ws_collect_windows(compositor_active_workspace(), wins, 6);
  for (int i = 0; i < count; ++i) {
    struct gui_rect cr;
    ws_card_rect(sw, sh, count, i, &cr);
    if (aguas_pt_in_rect(x, y, &cr)) {
      uint32_t wid = wins[i]->id;
      aguas_shell_close_overlays();
      compositor_show_window(wid);
      compositor_focus_window(wid);
      if (g_aguas.ds) taskbar_set_focused(&g_aguas.ds->taskbar, wid);
      compositor_invalidate_all();
      return 1;
    }
  }
  return 0;
}

int aguas_workspaces_handle_mouse_move(int32_t x, int32_t y) {
  uint32_t sw = g_aguas.ds ? g_aguas.ds->screen_w : 1280u;
  uint32_t sh = g_aguas.ds ? g_aguas.ds->screen_h : 720u;
  struct gui_rect pill, cont_btn, plus;
  struct gui_window *wins[6];
  int count = ws_collect_windows(compositor_active_workspace(), wins, 6);
  int next = -1;
  int next_pill = -1;

  ws_topbar_bounds(sw, &pill, &cont_btn);
  plus = (struct gui_rect){pill.x + (int32_t)pill.width - 42, pill.y + 5, 34u, 30u};
  if (aguas_pt_in_rect(x, y, &cont_btn)) {
    next_pill = 5;
  } else if (aguas_pt_in_rect(x, y, &plus)) {
    next_pill = 4;
  } else if (aguas_pt_in_rect(x, y, &pill)) {
    for (int i = 0; i < g_aguas.ws_count; ++i) {
      struct gui_rect wr = {pill.x + 6 + i * 108, pill.y + 5, 102u, 30u};
      if (aguas_pt_in_rect(x, y, &wr)) { next_pill = i; break; }
    }
  } else {
    for (int i = 0; i < count; ++i) {
      struct gui_rect cr;
      ws_card_rect(sw, sh, count, i, &cr);
      if (aguas_pt_in_rect(x, y, &cr)) { next = i; break; }
    }
  }
  if (next != g_aguas.ws_hover_idx || next_pill != g_aguas.ws_hover_pill) {
    g_aguas.ws_hover_idx = next;
    g_aguas.ws_hover_pill = next_pill;
    compositor_invalidate_all();
  }
  return 1;
}

int aguas_workspaces_handle_key(uint32_t keycode) {
  uint8_t cur = compositor_active_workspace();
  if (keycode == KEY_RIGHT) {
    compositor_set_active_workspace((uint8_t)((cur + 1u) % (uint8_t)g_aguas.ws_count));
    compositor_invalidate_all();
    return 1;
  }
  if (keycode == KEY_LEFT) {
    compositor_set_active_workspace(
        (uint8_t)((cur + (uint8_t)g_aguas.ws_count - 1u) % (uint8_t)g_aguas.ws_count));
    compositor_invalidate_all();
    return 1;
  }
  if (keycode == '\n') {
    aguas_shell_close_overlays();
    return 1;
  }
  return 0;
}
