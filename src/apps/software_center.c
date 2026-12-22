#include "apps/software_center.h"
#include "gui/compositor.h"
#include "gui/compositor_assets_ids.h"
#include "gui/compositor_v2.h"
#include "gui/font.h"
#include "lang/app_language.h"
#include "lang/localization.h"
#include "memory/kmem.h"
#include "util/kstring.h"

#include <stddef.h>
#include <stdint.h>

enum sc_hover_zone {
  SC_HOV_NONE = 0,
  SC_HOV_REFRESH,
  SC_HOV_ACTION,
  SC_HOV_ROW
};

struct software_center_state {
  struct gui_window *window;
  struct software_center_package packages[SOFTWARE_CENTER_PACKAGE_MAX];
  size_t count;
  int selected;
  int hover_zone;
  int hover_row;
  char status[96];
};

static struct software_center_backend g_backend;
static struct software_center_state g_center;

static const char *sc_t(const char *pt, const char *en, const char *es) {
  return localization_select(app_current_language(), pt, en, es);
}

static int sc_is_aguas(void) {
  return comp2_theme()->shell_mode == CAPY_SHELL_AGUAS;
}

static int sc_in_rect(int32_t x, int32_t y, const struct gui_rect *r) {
  return x >= r->x && y >= r->y &&
         x < r->x + (int32_t)r->width &&
         y < r->y + (int32_t)r->height;
}

static void sc_fill(struct gui_surface *s, int32_t x, int32_t y,
                    uint32_t width, uint32_t height, uint32_t color) {
  for (uint32_t by = 0u; by < height; ++by) {
    int32_t py = y + (int32_t)by;
    if (py < 0 || (uint32_t)py >= s->height) continue;
    uint32_t *line = (uint32_t *)((uint8_t *)s->pixels + (uint32_t)py * s->pitch);
    for (uint32_t bx = 0u; bx < width; ++bx) {
      int32_t px = x + (int32_t)bx;
      if (px >= 0 && (uint32_t)px < s->width) line[px] = color;
    }
  }
}

static void sc_aguas_rects(uint32_t sw, uint32_t sh,
                           struct gui_rect *refresh_r,
                           struct gui_rect *notice_r,
                           struct gui_rect *list_r,
                           struct gui_rect *action_r) {
  if (refresh_r) {
    *refresh_r = (struct gui_rect){
        (int32_t)sw > 140 ? (int32_t)sw - 128 : 16, 16, 110u, 32u};
  }
  if (notice_r) {
    *notice_r = (struct gui_rect){
        18, 62, sw > 36u ? sw - 36u : 120u, 64u};
  }
  if (list_r) {
    uint32_t lh = sh > 218u ? sh - 218u : 100u;
    *list_r = (struct gui_rect){18, 138, sw > 36u ? sw - 36u : 120u, lh};
  }
  if (action_r) {
    *action_r = (struct gui_rect){
        (int32_t)sw > 148 ? (int32_t)sw - 134 : 18,
        (int32_t)sh > 64 ? (int32_t)sh - 56 : 160,
        116u, 32u};
  }
}

static void sc_reload(int fetch) {
  g_center.count = 0u;
  g_center.selected = -1;
  if (!g_backend.count || !g_backend.get || (fetch &&
      (!g_backend.refresh || g_backend.refresh() != 0))) {
    kstrcpy(g_center.status, sizeof(g_center.status),
            sc_t("Falha ao sincronizar cat\xc3\xa1logo",
                 "Catalog sync failed",
                 "Fallo al sincronizar el cat\xc3\xa1logo"));
    return;
  }
  size_t total = g_backend.count();
  if (total > SOFTWARE_CENTER_PACKAGE_MAX) total = SOFTWARE_CENTER_PACKAGE_MAX;
  for (size_t i = 0u; i < total; ++i) {
    if (g_backend.get(i, &g_center.packages[g_center.count]) == 0) {
      ++g_center.count;
    }
  }
  if (g_center.count == 0u) {
    kstrcpy(g_center.status, sizeof(g_center.status),
            sc_t("Cat\xc3\xa1" "logo vazio (fase alpha)",
                 "Catalog empty (alpha stage)",
                 "Cat\xc3\xa1" "logo vac\xc3\xad" "o (fase alpha)"));
  } else {
    kstrcpy(g_center.status, sizeof(g_center.status),
            sc_t("Cat\xc3\xa1" "logo verificado (alpha)",
                 "Verified catalog (alpha)",
                 "Cat\xc3\xa1" "logo verificado (alpha)"));
  }
}

static void sc_paint_aguas(struct gui_window *win) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  struct gui_surface *s = &win->surface;
  struct gui_rect full = {0, 0, s->width, s->height};
  struct gui_rect refresh_r, notice_r, list_r, action_r;
  uint32_t body_h = comp2_text_line_height(CAPY_FONT_BODY);
  uint32_t cap_h = comp2_text_line_height(CAPY_FONT_CAPTION);
  uint32_t win_bg = t2->dark_mode ? 0x00111A28u : 0x00F4F9F8u;
  uint32_t card_bg = t2->dark_mode ? 0x00192639u : 0x00FFFFFFu;
  uint32_t notice_bg = t2->dark_mode ? 0x0024313Fu : 0x00E6F4F0u;
  uint32_t notice_bd = t2->dark_mode ? 0x00467A82u : 0x008AC4B8u;
  uint32_t notice_fg = t2->dark_mode ? 0x0090F2DFu : 0x000A6659u;
  uint32_t row_hov = t2->dark_mode ? 0x0022344Bu : 0x00EAF4F2u;
  uint32_t btn_bg = (g_center.hover_zone == SC_HOV_REFRESH)
                        ? (t2->dark_mode ? 0x002B425Cu : 0x00DFEEECu)
                        : (t2->dark_mode ? 0x001E2E42u : 0x00EBF3F1u);

  win->glass_style = t2->dark_mode ? CAPY_GLASS_DARK : CAPY_GLASS_LIGHT;
  win->bg_color = win_bg;
  sc_aguas_rects(s->width, s->height, &refresh_r, &notice_r, &list_r, &action_r);

  comp2_fill_rect_alpha(s, NULL, &full, win_bg, 255u);
  comp2_draw_app_plaque(s, NULL, 18, 16, 34u, CAPY_PLAQUE_SOFTWARE, 255u);
  comp2_draw_text(s, NULL, 62, 14, CAPY_FONT_HEADING,
                  sc_t("Central de Programas", "Software Center",
                       "Centro de Software"),
                  t2->text_primary, 255u);
  comp2_draw_text(s, NULL, 62, 34, CAPY_FONT_CAPTION,
                  sc_t("Pacotes nativos \xc2\xb7 0.1.0-alpha",
                       "Native packages \xc2\xb7 0.1.0-alpha",
                       "Paquetes nativos \xc2\xb7 0.1.0-alpha"),
                  t2->text_secondary, 255u);

  /* Refresh button */
  comp2_fill_rounded_rect(s, NULL, &refresh_r, 9u, btn_bg, 255u);
  comp2_stroke_rounded_rect(s, NULL, &refresh_r, 9u, 1u,
                            t2->border_strong, 175u);
  comp2_draw_icon(s, NULL, refresh_r.x + 12, refresh_r.y + 9, 14u,
                  CAPY_ICON_SPARKLE, t2->accent, 255u);
  comp2_draw_text(s, NULL, refresh_r.x + 32,
                  refresh_r.y + ((int32_t)refresh_r.height - (int32_t)body_h) / 2,
                  CAPY_FONT_BODY,
                  sc_t("Atualizar", "Refresh", "Actualizar"),
                  t2->text_primary, 255u);

  /* Trusted software lists coming-soon notice card */
  comp2_fill_rounded_rect(s, NULL, &notice_r, 12u, notice_bg, 255u);
  comp2_stroke_rounded_rect(s, NULL, &notice_r, 12u, 1u, notice_bd, 210u);
  {
    struct gui_rect badge = {notice_r.x + 14, notice_r.y + 15, 34u, 34u};
    comp2_fill_rounded_rect(s, NULL, &badge, 10u, t2->accent, 42u);
    comp2_draw_icon(s, NULL, badge.x + 8, badge.y + 8, 18u,
                    CAPY_ICON_SHIELD, notice_fg, 255u);
  }
  comp2_draw_text_ellipsized(
      s, NULL, notice_r.x + 60, notice_r.y + 12,
      notice_r.width > 74u ? notice_r.width - 74u : 80u,
      CAPY_FONT_BODY,
      sc_t("Aviso: em breve ser\xc3\xa3" "o adicionadas listas de softwares confi\xc3\xa1" "veis.",
           "Notice: trusted software lists will be added soon.",
           "Aviso: pronto se a\xc3\xb1" "adir\xc3\xa1" "n listas de software confiable."),
      notice_fg, 255u);
  comp2_draw_text_ellipsized(
      s, NULL, notice_r.x + 60, notice_r.y + 34,
      notice_r.width > 74u ? notice_r.width - 74u : 80u,
      CAPY_FONT_CAPTION,
      sc_t("Todos os aplicativos e pacotes do CapyOS ainda est\xc3\xa3" "o em fase alpha (abaixo da 1.0).",
           "All CapyOS apps and packages are still in alpha stage (below 1.0).",
           "Todas las aplicaciones y paquetes de CapyOS siguen en fase alpha (por debajo de 1.0)."),
      t2->text_secondary, 255u);

  /* Package list card */
  comp2_fill_rounded_rect(s, NULL, &list_r, 12u, card_bg, 255u);
  comp2_stroke_rounded_rect(s, NULL, &list_r, 12u, 1u, t2->border_subtle, 210u);
  if (g_center.count == 0u) {
    int32_t cy = list_r.y + (int32_t)(list_r.height / 2u) - 24;
    comp2_draw_icon(s, NULL, list_r.x + (int32_t)(list_r.width / 2u) - 12, cy,
                    24u, CAPY_ICON_PACKAGE, t2->text_secondary, 180u);
    {
      const char *empty_msg = sc_t("Nenhum pacote listado no momento",
                                   "No packages listed yet",
                                   "A\xc3\xba" "n no hay paquetes en la lista");
      int32_t tw = (int32_t)comp2_measure_text(CAPY_FONT_BODY, empty_msg);
      int32_t tx = list_r.x + ((int32_t)list_r.width - tw) / 2;
      comp2_draw_text(s, NULL, tx < list_r.x + 12 ? list_r.x + 12 : tx,
                      cy + 32, CAPY_FONT_BODY, empty_msg,
                      t2->text_secondary, 235u);
    }
  } else {
    for (size_t i = 0u; i < g_center.count; ++i) {
      int32_t ry = list_r.y + 8 + (int32_t)i * 42;
      struct gui_rect rr = {list_r.x + 8, ry,
                            list_r.width > 16u ? list_r.width - 16u : 80u, 38u};
      const struct software_center_package *pkg = &g_center.packages[i];
      int sel = ((int)i == g_center.selected);
      int hov = (g_center.hover_zone == SC_HOV_ROW && g_center.hover_row == (int)i);
      if (ry + 38 > list_r.y + (int32_t)list_r.height - 4) break;
      if (sel) {
        comp2_fill_rounded_rect(s, NULL, &rr, 9u, t2->selection_bg, 235u);
        comp2_stroke_rounded_rect(s, NULL, &rr, 9u, 1u, t2->accent, 165u);
      } else if (hov) {
        comp2_fill_rounded_rect(s, NULL, &rr, 9u, row_hov, 255u);
      }
      comp2_draw_icon(s, NULL, rr.x + 12, rr.y + 11, 16u,
                      CAPY_ICON_PACKAGE, sel ? t2->selection_fg : t2->accent, 255u);
      comp2_draw_text_ellipsized(s, NULL, rr.x + 36,
                                 rr.y + ((int32_t)rr.height - (int32_t)body_h) / 2,
                                 rr.width > 150u ? rr.width - 150u : 60u,
                                 CAPY_FONT_BODY, pkg->name,
                                 sel ? t2->selection_fg : t2->text_primary, 255u);
      {
        const char *tag = pkg->installed
                              ? sc_t("Instalado", "Installed", "Instalado")
                              : pkg->version;
        uint32_t tw = comp2_measure_text(CAPY_FONT_CAPTION, tag);
        int32_t tx = rr.x + (int32_t)rr.width - (int32_t)tw - 14;
        comp2_draw_text(s, NULL, tx,
                        rr.y + ((int32_t)rr.height - (int32_t)cap_h) / 2,
                        CAPY_FONT_CAPTION, tag,
                        pkg->installed ? t2->accent : t2->text_secondary, 255u);
      }
    }
  }

  /* Footer status + install/remove action */
  {
    struct gui_rect sep = {18, (int32_t)s->height - 68,
                           s->width > 36u ? s->width - 36u : 80u, 1u};
    comp2_fill_rect_alpha(s, NULL, &sep, t2->border_subtle, 175u);
  }
  comp2_draw_text_ellipsized(
      s, NULL, 20, (int32_t)s->height - 46,
      s->width > 180u ? s->width - 180u : 120u,
      CAPY_FONT_CAPTION, g_center.status, t2->text_secondary, 255u);
  if (g_center.selected >= 0 && (size_t)g_center.selected < g_center.count) {
    int inst = g_center.packages[g_center.selected].installed;
    uint32_t abg = inst ? t2->danger_bg
                        : ((g_center.hover_zone == SC_HOV_ACTION)
                               ? comp2_adjust_brightness(t2->accent, 114u)
                               : t2->accent);
    const char *lbl = inst ? sc_t("Remover", "Remove", "Eliminar")
                           : sc_t("Instalar", "Install", "Instalar");
    int32_t lw = (int32_t)comp2_measure_text(CAPY_FONT_BODY, lbl);
    comp2_fill_rounded_rect(s, NULL, &action_r, 9u, abg, 255u);
    comp2_draw_text(s, NULL,
                    action_r.x + ((int32_t)action_r.width - lw) / 2,
                    action_r.y + ((int32_t)action_r.height - (int32_t)body_h) / 2,
                    CAPY_FONT_BODY, lbl, 0x00FFFFFFu, 255u);
  }
}

static void sc_paint(struct gui_window *win) {
  if (!win) return;
  if (sc_is_aguas()) {
    sc_paint_aguas(win);
    return;
  }
  const struct gui_theme_palette *theme = compositor_theme();
  const struct font *font = font_default();
  struct gui_surface *s;
  if (!font) return;
  s = &win->surface;
  sc_fill(s, 0, 0, s->width, s->height, theme->window_bg);
  sc_fill(s, 8, 8, 104, 26, theme->accent_alt);
  font_draw_string(s, font, 18, 14,
                   sc_t("Atualizar", "Refresh", "Actualizar"), theme->text);
  font_draw_string(s, font, 120, 14,
                   sc_t("Em breve: listas confiaveis (alpha)",
                        "Soon: trusted lists (alpha)",
                        "Pronto: listas confiables (alpha)"),
                   theme->text_muted);
  for (size_t i = 0u; i < g_center.count; ++i) {
    int32_t y = 46 + (int32_t)i * 34;
    const struct software_center_package *pkg = &g_center.packages[i];
    if ((int)i == g_center.selected) {
      sc_fill(s, 8, y - 3, s->width - 16u, 31, theme->accent_alt);
    }
    font_draw_string(s, font, 14, y, pkg->name, theme->text);
    font_draw_string(s, font, (int32_t)s->width - 92, y,
                     pkg->installed ? sc_t("Instalado", "Installed", "Instalado")
                                    : pkg->version,
                     pkg->installed ? theme->accent : theme->text_muted);
  }
  if (g_center.selected >= 0) {
    sc_fill(s, 8, (int32_t)s->height - 58, 120, 26, theme->accent_alt);
    font_draw_string(s, font, 16, (int32_t)s->height - 52,
      g_center.packages[g_center.selected].installed
        ? sc_t("Remover", "Remove", "Eliminar")
        : sc_t("Instalar", "Install", "Instalar"), theme->text);
  }
  font_draw_string(s, font, 8, (int32_t)s->height - 22,
                   g_center.status, theme->text_muted);
}

static void sc_close(struct gui_window *win) {
  (void)win;
  g_center.window = NULL;
  g_center.count = 0u;
  g_center.selected = -1;
  g_center.hover_zone = SC_HOV_NONE;
  g_center.hover_row = -1;
}

static void sc_hover(struct gui_window *win, int32_t x, int32_t y) {
  struct gui_rect refresh_r, notice_r, list_r, action_r;
  int nz = SC_HOV_NONE;
  int nr = -1;
  if (!win || !sc_is_aguas()) return;
  sc_aguas_rects(win->surface.width, win->surface.height,
                 &refresh_r, &notice_r, &list_r, &action_r);
  if (sc_in_rect(x, y, &refresh_r)) {
    nz = SC_HOV_REFRESH;
  } else if (g_center.selected >= 0 && sc_in_rect(x, y, &action_r)) {
    nz = SC_HOV_ACTION;
  } else if (sc_in_rect(x, y, &list_r) && y >= list_r.y + 8) {
    int idx = (y - (list_r.y + 8)) / 42;
    if (idx >= 0 && (size_t)idx < g_center.count) {
      nz = SC_HOV_ROW;
      nr = idx;
    }
  }
  if (nz != g_center.hover_zone || nr != g_center.hover_row) {
    g_center.hover_zone = nz;
    g_center.hover_row = nr;
    compositor_invalidate(win->id);
  }
}

static void sc_mouse(struct gui_window *win, int32_t x, int32_t y,
                     uint8_t buttons) {
  int rc = -1;
  if (!win || !(buttons & 1u)) return;
  if (sc_is_aguas()) {
    struct gui_rect refresh_r, notice_r, list_r, action_r;
    sc_aguas_rects(win->surface.width, win->surface.height,
                   &refresh_r, &notice_r, &list_r, &action_r);
    if (sc_in_rect(x, y, &refresh_r)) {
      sc_reload(1);
    } else if (sc_in_rect(x, y, &list_r) && y >= list_r.y + 8) {
      int idx = (y - (list_r.y + 8)) / 42;
      if (idx >= 0 && (size_t)idx < g_center.count) g_center.selected = idx;
    } else if (g_center.selected >= 0 && sc_in_rect(x, y, &action_r)) {
      struct software_center_package *pkg = &g_center.packages[g_center.selected];
      if (pkg->installed && g_backend.remove) rc = g_backend.remove(pkg->name);
      if (!pkg->installed && g_backend.install) rc = g_backend.install(pkg->name);
      kstrcpy(g_center.status, sizeof(g_center.status), rc == 0
        ? sc_t("Opera\xc3\xa7\xc3\xa3" "o conclu\xc3\xad" "da",
               "Operation completed",
               "Operaci\xc3\xb3" "n completada")
        : sc_t("Opera\xc3\xa7\xc3\xa3" "o recusada",
               "Operation refused",
               "Operaci\xc3\xb3" "n rechazada"));
      sc_reload(0);
    }
    compositor_invalidate(win->id);
    return;
  }
  if (x >= 8 && x < 112 && y >= 8 && y < 34) {
    sc_reload(1);
  } else if (y >= 43 && y < 43 + (int32_t)g_center.count * 34) {
    g_center.selected = (y - 43) / 34;
  } else if (g_center.selected >= 0 && x >= 8 && x < 128 &&
             y >= (int32_t)win->surface.height - 58 &&
             y < (int32_t)win->surface.height - 32) {
    struct software_center_package *pkg = &g_center.packages[g_center.selected];
    if (pkg->installed && g_backend.remove) rc = g_backend.remove(pkg->name);
    if (!pkg->installed && g_backend.install) rc = g_backend.install(pkg->name);
    kstrcpy(g_center.status, sizeof(g_center.status), rc == 0
      ? sc_t("Operacao concluida", "Operation completed", "Operacion completada")
      : sc_t("Operacao recusada", "Operation refused", "Operacion rechazada"));
    sc_reload(0);
  }
  compositor_invalidate(win->id);
}

void software_center_set_backend(const struct software_center_backend *backend) {
  kmemzero(&g_backend, sizeof(g_backend));
  if (backend) g_backend = *backend;
}

void software_center_open(void) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  if (g_center.window) {
    compositor_show_window(g_center.window->id);
    compositor_focus_window(g_center.window->id);
    return;
  }
  kmemzero(&g_center, sizeof(g_center));
  g_center.selected = -1;
  g_center.hover_row = -1;
  g_center.window = compositor_create_window("Software Center", 110, 70, 620, 430);
  if (!g_center.window) return;
  g_center.window->app_plaque_id = CAPY_PLAQUE_SOFTWARE;
  if (sc_is_aguas()) {
    g_center.window->glass_style = t2->dark_mode ? CAPY_GLASS_DARK : CAPY_GLASS_LIGHT;
    g_center.window->bg_color = t2->dark_mode ? 0x00111A28u : 0x00F4F9F8u;
  }
  g_center.window->user_data = &g_center;
  g_center.window->on_paint = sc_paint;
  g_center.window->on_mouse = sc_mouse;
  g_center.window->on_hover = sc_hover;
  g_center.window->on_close = sc_close;
  sc_reload(1);
  compositor_show_window(g_center.window->id);
  compositor_focus_window(g_center.window->id);
}

static int sc_smoke_refresh(void) { return 0; }
static size_t sc_smoke_count(void) { return 1u; }
static int sc_smoke_get(size_t index, struct software_center_package *out) {
  if (index != 0u || !out) return -1;
  kmemzero(out, sizeof(*out));
  kstrcpy(out->name, sizeof(out->name), "org.capyos.test");
  kstrcpy(out->version, sizeof(out->version), "0.1.0-alpha");
  return 0;
}
static int sc_smoke_op(const char *name) {
  return name && name[0] ? 0 : -1;
}

int software_center_smoke_roundtrip(void) {
  struct software_center_backend saved = g_backend;
  struct software_center_backend smoke = {
    sc_smoke_refresh, sc_smoke_count, sc_smoke_get, sc_smoke_op, sc_smoke_op
  };
  software_center_set_backend(&smoke);
  sc_reload(1);
  int ok = g_center.count == 1u &&
           sc_smoke_op(g_center.packages[0].name) == 0;
  software_center_set_backend(&saved);
  return ok ? 0 : 1;
}
