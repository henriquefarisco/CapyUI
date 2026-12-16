#include "internal/aguas_shell.h"

#include "gui/taskbar.h"
#include "util/kstring.h"

#include <stddef.h>

#define PREVIEW_CARD_W 192
#define PREVIEW_CARD_H 136
#define PREVIEW_GAP 12

static const char *preview_display_title(const struct gui_window *win) {
  if (!win || !win->title[0]) return "Janela";
  if (win->gfx_owner_pid != 0u || kstreq(win->title, "CapyBrowser")) {
    return "Navegador Capy";
  }
  if (kstreq(win->title, "File Manager")) return "Gerenciador de Arquivos";
  if (kstreq(win->title, "Text Editor")) return "Editor de Texto";
  if (kstreq(win->title, "Media Player")) return "Reprodutor de M\xc3\xad" "dia";
  if (kstreq(win->title, "Task Manager")) return "Gerenciador de Tarefas";
  if (kstreq(win->title, "Settings")) return "Configura\xc3\xa7\xc3\xb5" "es";
  if (kstreq(win->title, "Calculator")) return "Calculadora";
  if (kstreq(win->title, "Software Center")) return "Central de Programas";
  return win->title;
}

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
                                   const struct gui_rect *clip,
                                   const struct gui_rect *box,
                                   const struct gui_window *win) {
  uint32_t dst_stride = dst->pitch / 4u;
  uint32_t src_stride;
  const uint32_t *src;
  int32_t cx0 = 0;
  int32_t cy0 = 0;
  int32_t cx1 = (int32_t)dst->width;
  int32_t cy1 = (int32_t)dst->height;
  if (!win || !win->surface.pixels || win->surface.width == 0u ||
      win->surface.height == 0u || !box || box->width == 0u ||
      box->height == 0u) {
    return;
  }
  if (clip) {
    if (clip->x > cx0) cx0 = clip->x;
    if (clip->y > cy0) cy0 = clip->y;
    if (clip->x + (int32_t)clip->width < cx1) cx1 = clip->x + (int32_t)clip->width;
    if (clip->y + (int32_t)clip->height < cy1) cy1 = clip->y + (int32_t)clip->height;
  }
  if (cx0 >= cx1 || cy0 >= cy1) return;
  src = win->surface.pixels;
  src_stride = win->surface.pitch / 4u;
  for (uint32_t dy = 0u; dy < box->height; ++dy) {
    int32_t py = box->y + (int32_t)dy;
    uint32_t sy = (dy * win->surface.height) / box->height;
    uint32_t *drow;
    const uint32_t *srow;
    if (py < cy0 || py >= cy1) continue;
    drow = dst->pixels + (size_t)py * dst_stride;
    srow = src + (size_t)sy * src_stride;
    for (uint32_t dx = 0u; dx < box->width; ++dx) {
      int32_t px = box->x + (int32_t)dx;
      uint32_t sx = (dx * win->surface.width) / box->width;
      if (px < cx0 || px >= cx1) continue;
      drow[px] = srow[sx];
    }
  }
}

void aguas_dock_preview_paint(struct gui_surface *s) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  const struct gui_rect *clip = comp2_render_clip();
  struct gui_window *wins[4];
  struct gui_rect panel;
  int count;
  int opaque = (t2->reduce_transparency || t2->max_performance) ? 1 : 0;
  int32_t cap_h = (int32_t)comp2_text_line_height(CAPY_FONT_CAPTION);
  if (!g_aguas.dock_preview_open || g_aguas.dock_preview_idx < 0) return;
  count = aguas_shell_count_app_windows((uint8_t)g_aguas.dock_preview_idx, wins, 4);
  if (count <= 0) return;
  if (count > 4) count = 4;

  preview_panel_bounds(count, &panel);
  aguas_draw_glass_panel(s, &panel, 18u, t2->dark_mode ? 204u : 194u);
  if (!opaque) {
    struct gui_rect inner = {panel.x + 1, panel.y + 1,
                             panel.width > 2u ? panel.width - 2u : panel.width,
                             panel.height > 2u ? panel.height - 2u : panel.height};
    comp2_stroke_rounded_rect(s, clip, &inner, 17u, 1u, 0x00FFFFFFu,
                              t2->dark_mode ? 34u : 78u);
  }

  for (int i = 0; i < count; ++i) {
    struct gui_rect cr;
    struct gui_rect thumb;
    struct gui_rect close_r;
    int hov = (g_aguas.dock_preview_hover_card == i);
    int foc = wins[i]->focused ? 1 : 0;
    uint32_t card_bg = hov ? (t2->dark_mode ? 0x001D4245u : 0x00D8F3E7u)
                           : (t2->dark_mode ? 0x00162736u : 0x00F3FAFAu);
    uint8_t card_a = opaque ? 255u : (hov ? 224u : 216u);
    uint32_t rim_rgb;
    uint8_t rim_a;
    uint8_t sheen_a;

    preview_card_rect(count, i, &cr);
    if (hov) {
      rim_rgb = t2->dark_mode ? 0x0064F7D9u : t2->accent;
      rim_a = 228u;
      sheen_a = opaque ? 0u : (t2->dark_mode ? 46u : 112u);
    } else if (foc) {
      rim_rgb = t2->dark_mode ? 0x0064F7D9u : 0x000D8A74u;
      rim_a = 165u;
      sheen_a = opaque ? 0u : (t2->dark_mode ? 36u : 92u);
    } else {
      rim_rgb = t2->dark_mode ? 0x009AF2F5u : 0x00FFFFFFu;
      rim_a = t2->dark_mode ? 64u : 165u;
      sheen_a = opaque ? 0u : (t2->dark_mode ? 28u : 82u);
    }
    comp2_fill_rounded_rect(s, clip, &cr, 13u, card_bg, card_a);
    comp2_draw_glass_rim(s, clip, &cr, 13u, rim_rgb, rim_a, sheen_a);

    comp2_draw_app_plaque(s, clip, cr.x + 8, cr.y + 6, 18u,
                          (uint8_t)g_aguas.dock_preview_idx, 255u);
    comp2_draw_text_ellipsized(s, clip, cr.x + 32, cr.y + 6 + (18 - cap_h) / 2,
                               124u, CAPY_FONT_CAPTION,
                               preview_display_title(wins[i]),
                               t2->text_primary, 255u);

    close_r = (struct gui_rect){cr.x + (int32_t)cr.width - 26, cr.y + 6, 18u, 18u};
    {
      int close_hov = (hov && g_aguas.dock_preview_hover_close);
      uint32_t cbg = close_hov ? 0x00D9424Bu
                               : (t2->dark_mode ? 0x00FFFFFFu : 0x00000000u);
      uint8_t ca = close_hov ? 245u : (opaque ? 255u : 22u);
      uint32_t xcol = close_hov ? 0x00FFFFFFu : t2->text_secondary;
      int32_t xcx = close_r.x + 9;
      int32_t xcy = close_r.y + 9;
      if (opaque && !close_hov) cbg = t2->sidebar_bg;
      comp2_fill_rounded_rect(s, clip, &close_r, 9u, cbg, ca);
      comp2_stroke_rounded_rect(s, clip, &close_r, 9u, 1u,
                                close_hov ? 0x00FF8A92u : t2->border_subtle,
                                close_hov ? 165u : 90u);
      comp2_draw_line_aa(s, clip, xcx - 3, xcy - 3, xcx + 3, xcy + 3, xcol, 255u);
      comp2_draw_line_aa(s, clip, xcx - 3, xcy + 3, xcx + 3, xcy - 3, xcol, 255u);
    }

    thumb = (struct gui_rect){cr.x + 8, cr.y + 30, cr.width - 16u, cr.height - 38u};
    if (wins[i]->is_private) {
      uint32_t pw = comp2_measure_text(CAPY_FONT_CAPTION, "Janela privada");
      int32_t px = thumb.x + ((int32_t)thumb.width - (int32_t)pw) / 2;
      struct gui_rect badge = {thumb.x + (int32_t)thumb.width / 2 - 16,
                               thumb.y + 16, 32u, 32u};
      uint32_t pbg = t2->dark_mode ? 0x000E1B28u : 0x00E4F1EEu;
      uint32_t acc = t2->dark_mode ? 0x0064F7D9u : t2->accent;
      comp2_fill_rounded_rect(s, clip, &thumb, 10u, pbg, opaque ? 255u : 230u);
      comp2_stroke_rounded_rect(s, clip, &thumb, 10u, 1u,
                                t2->dark_mode ? 0x009AF2F5u : t2->border_subtle,
                                t2->dark_mode ? 64u : 135u);
      comp2_fill_rounded_rect(s, clip, &badge, 16u,
                              t2->dark_mode ? 0x001D4245u : 0x00CBEFE0u, 220u);
      comp2_draw_icon(s, clip, badge.x + 8, badge.y + 8, 16u,
                      CAPY_ICON_LOCK, acc, 255u);
      comp2_draw_text(s, clip, px, thumb.y + 56, CAPY_FONT_CAPTION,
                      "Janela privada", t2->text_secondary, 255u);
    } else {
      preview_blit_thumbnail(s, clip, &thumb, wins[i]);
      comp2_stroke_rounded_rect(s, clip, &thumb, 6u, 1u,
                                t2->dark_mode ? 0x009AF2F5u : 0x008BB8B0u,
                                t2->dark_mode ? 78u : 125u);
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
