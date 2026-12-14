#include "apps/settings.h"
#include "auth/session.h"
#include "auth/user.h"
#include "core/system_init.h"
#include "core/version.h"
#include "drivers/input/keyboard.h"
#include "gui/compositor.h"
#include "gui/compositor_assets_ids.h"
#include "gui/compositor_v2.h"
#include "internal/settings_internal.h"
#include "net/stack.h"
#include "services/update_agent.h"
#include "util/kstring.h"

#include <stddef.h>
#include <stdint.h>

extern struct system_settings g_shell_settings;

#define SETTINGS_AGUAS_SIDEBAR_W 188

static const uint32_t k_accent_swatches[5] = {
    0x00006B60u, 0x001E6FD9u, 0x006C49BFu, 0x00D95B38u, 0x002E8B57u};

static const uint16_t k_tab_icons[SETTINGS_TAB_COUNT] = {
    CAPY_ICON_MONITOR,  CAPY_ICON_WIFI,    CAPY_ICON_KEYBOARD,
    CAPY_ICON_GLOBE,    CAPY_ICON_GLOBE,   CAPY_ICON_INFO,
    CAPY_ICON_DOWNLOAD, CAPY_ICON_INFO};

static const char *aguas_tab_name(enum settings_tab t) {
  if (t == SETTINGS_TAB_DISPLAY) return "Aparencia";
  return tab_label(t);
}

static void save_and_apply_prefs(void) {
  (void)system_save_settings(&g_shell_settings);
  comp2_set_visual_prefs(
      g_shell_settings.accent_color,
      kstreq(g_shell_settings.wallpaper, "vazante")
          ? CAPY_WALLPAPER_VAZANTE
          : (kstreq(g_shell_settings.wallpaper, "buriti")
                 ? CAPY_WALLPAPER_BURITI
                 : CAPY_WALLPAPER_IGARAPE),
      g_shell_settings.reduce_transparency, g_shell_settings.reduce_motion,
      g_shell_settings.max_performance, g_shell_settings.shell_mode,
      g_shell_settings.brightness_pct ? g_shell_settings.brightness_pct : 100u);
  compositor_invalidate_all();
}

static void paint_theme_preview_card(struct gui_surface *s, int32_t x, int32_t y,
                                     int32_t card_w, const char *label,
                                     const char *theme_key, uint32_t wall_col,
                                     uint32_t win_col, uint32_t accent_col,
                                     int active) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  uint32_t cw = card_w > 96 ? (uint32_t)card_w : 96u;
  struct gui_rect card = {x, y, cw, 88u};
  struct gui_rect wall = {x + 8, y + 8, cw - 16u, 52u};
  struct gui_rect mini = {x + 18, y + 18, cw > 56u ? cw - 56u : 40u, 34u};
  struct gui_rect mini_bar = {mini.x + 6, mini.y + 7, 24u, 5u};
  comp2_fill_rounded_rect(s, NULL, &card, 14u,
                          active ? t2->selection_bg : t2->sidebar_bg, 255u);
  comp2_stroke_rounded_rect(s, NULL, &card, 14u, active ? 2u : 1u,
                            active ? t2->accent : t2->border_subtle, 235u);
  comp2_fill_rounded_rect(s, NULL, &wall, 9u, wall_col, 255u);
  comp2_fill_rounded_rect(s, NULL, &mini, 6u, win_col, 245u);
  comp2_fill_rounded_rect(s, NULL, &mini_bar, 2u, accent_col, 255u);
  comp2_draw_text_ellipsized(s, NULL, x + 8, y + 66, cw - 16u,
                             CAPY_FONT_CAPTION, label,
                             active ? t2->accent : t2->text_primary, 255u);
  (void)theme_key;
}

static void paint_toggle_row(struct gui_surface *s, int32_t x, int32_t y,
                             int32_t w, const char *title, const char *sub,
                             int on) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  struct gui_rect card = {x, y, (uint32_t)w, 46u};
  struct gui_rect sw = {x + w - 54, y + 12, 40u, 22u};
  int32_t kx = on ? (sw.x + 29) : (sw.x + 11);
  comp2_fill_rounded_rect(s, NULL, &card, 12u, t2->sidebar_bg, 255u);
  comp2_stroke_rounded_rect(s, NULL, &card, 12u, 1u, t2->border_subtle, 160u);
  comp2_draw_text(s, NULL, x + 14, y + 7, CAPY_FONT_BODY, title,
                  t2->text_primary, 255u);
  comp2_draw_text(s, NULL, x + 14, y + 25, CAPY_FONT_CAPTION, sub,
                  t2->text_secondary, 255u);
  comp2_fill_rounded_rect(s, NULL, &sw, 11u, on ? t2->accent : t2->border_strong,
                          255u);
  comp2_draw_circle_aa(s, NULL, kx, sw.y + 11, 8, 0x00FFFFFFu, 255u);
}

static void paint_legacy_tab_cards(struct settings_app *app,
                                   struct gui_surface *s, int32_t cx,
                                   int32_t cy, int32_t cw) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  if (app->active_tab == SETTINGS_TAB_NETWORK) {
    struct net_stack_status ns;
    struct gui_rect card = {cx, cy, (uint32_t)cw, 110u};
    comp2_fill_rounded_rect(s, NULL, &card, 14u, t2->sidebar_bg, 255u);
    comp2_stroke_rounded_rect(s, NULL, &card, 14u, 1u, t2->border_subtle, 180u);
    if (net_stack_status(&ns) == 0) {
      char ip[20];
      ipv4_str(ns.ipv4.addr, ip, sizeof(ip));
      comp2_draw_text(s, NULL, cx + 16, cy + 16, CAPY_FONT_HEADING,
                      ns.ready ? "Rede Conectada" : "Rede Desconectada",
                      ns.ready ? t2->accent : t2->text_primary, 255u);
      comp2_draw_text(s, NULL, cx + 16, cy + 44, CAPY_FONT_BODY, ip,
                      t2->text_secondary, 255u);
      comp2_draw_text(s, NULL, cx + 16, cy + 68, CAPY_FONT_CAPTION,
                      g_shell_settings.network_mode[0]
                          ? g_shell_settings.network_mode
                          : "dhcp",
                      t2->text_secondary, 255u);
    }
  } else if (app->active_tab == SETTINGS_TAB_KEYBOARD) {
    size_t n = keyboard_layout_count();
    const char *cur = keyboard_current_layout();
    for (size_t i = 0; i < n && i < 5u; ++i) {
      const char *name = keyboard_layout_name(i);
      int sel = (cur && kstreq(cur, name));
      struct gui_rect row = {cx, cy + (int32_t)i * 42, (uint32_t)cw, 36u};
      comp2_fill_rounded_rect(s, NULL, &row, 10u,
                              sel ? t2->selection_bg : t2->sidebar_bg, 235u);
      comp2_draw_text(s, NULL, row.x + 14, row.y + 10, CAPY_FONT_BODY, name,
                      sel ? t2->accent : t2->text_primary, 255u);
      rows_add(row.x, row.y, row.x + (int32_t)row.width,
               row.y + (int32_t)row.height, SETTINGS_ROW_KEYBOARD, name);
    }
  } else if (app->active_tab == SETTINGS_TAB_LANGUAGE) {
    static const char *const langs[3] = {"pt-BR", "en", "es"};
    const char *cur = g_shell_settings.language[0] ? g_shell_settings.language : "pt-BR";
    for (int i = 0; i < 3; ++i) {
      int sel = kstreq(cur, langs[i]);
      struct gui_rect row = {cx, cy + i * 42, (uint32_t)cw, 36u};
      comp2_fill_rounded_rect(s, NULL, &row, 10u,
                              sel ? t2->selection_bg : t2->sidebar_bg, 235u);
      comp2_draw_text(s, NULL, row.x + 14, row.y + 10, CAPY_FONT_BODY, langs[i],
                      sel ? t2->accent : t2->text_primary, 255u);
      rows_add(row.x, row.y, row.x + (int32_t)row.width,
               row.y + (int32_t)row.height, SETTINGS_ROW_LANGUAGE, langs[i]);
    }
  } else if (app->active_tab == SETTINGS_TAB_BROWSER) {
    struct gui_rect btn = {cx, cy, 220u, 38u};
    comp2_draw_text(s, NULL, cx, cy, CAPY_FONT_BODY,
                    g_shell_settings.browser_homepage[0]
                        ? g_shell_settings.browser_homepage
                        : "https://wikipedia.org",
                    t2->text_secondary, 255u);
    btn.y += 32;
    comp2_fill_rounded_rect(s, NULL, &btn, 10u, t2->accent, 255u);
    comp2_draw_text(s, NULL, btn.x + 16, btn.y + 10, CAPY_FONT_BODY,
                    "Alterar pagina inicial", 0x00FFFFFFu, 255u);
    rows_add(btn.x, btn.y, btn.x + (int32_t)btn.width,
             btn.y + (int32_t)btn.height, SETTINGS_ROW_HOMEPAGE, NULL);
  } else if (app->active_tab == SETTINGS_TAB_USERS) {
    struct session_context *sess = session_active();
    const struct user_record *user = sess ? session_user(sess) : NULL;
    struct gui_rect btn = {cx, cy + 36, 180u, 38u};
    comp2_draw_text(s, NULL, cx, cy, CAPY_FONT_HEADING,
                    (user && user->username[0]) ? user->username : "admin",
                    t2->text_primary, 255u);
    comp2_fill_rounded_rect(s, NULL, &btn, 10u, t2->accent, 255u);
    comp2_draw_text(s, NULL, btn.x + 18, btn.y + 10, CAPY_FONT_BODY,
                    "Novo usuario...", 0x00FFFFFFu, 255u);
    rows_add(btn.x, btn.y, btn.x + (int32_t)btn.width,
             btn.y + (int32_t)btn.height, SETTINGS_ROW_NEWUSER, NULL);
  } else if (app->active_tab == SETTINGS_TAB_UPDATES) {
    struct system_update_status us;
    struct gui_rect card = {cx, cy, (uint32_t)cw, 84u};
    update_agent_status_get(&us);
    comp2_fill_rounded_rect(s, NULL, &card, 14u, t2->sidebar_bg, 255u);
    comp2_draw_text(s, NULL, cx + 16, cy + 16, CAPY_FONT_BODY,
                    us.channel[0] ? us.channel : "stable", t2->text_primary,
                    255u);
    comp2_draw_text(s, NULL, cx + 16, cy + 44, CAPY_FONT_CAPTION,
                    us.update_available ? "Atualizacao disponivel"
                                        : "Sistema atualizado",
                    t2->text_secondary, 255u);
  } else {
    struct gui_rect card = {cx, cy, (uint32_t)cw, 106u};
    comp2_fill_rounded_rect(s, NULL, &card, 14u, t2->sidebar_bg, 255u);
    comp2_draw_text(s, NULL, cx + 16, cy + 16, CAPY_FONT_HEADING,
                    "CapyOS " CAPYOS_VERSION_FULL, t2->text_primary, 255u);
    comp2_draw_text(s, NULL, cx + 16, cy + 46, CAPY_FONT_BODY,
                    "Motor Grafico: CapyDisplay 2.0", t2->text_secondary, 255u);
    comp2_draw_text(s, NULL, cx + 16, cy + 70, CAPY_FONT_CAPTION,
                    "Nucleo autonomo · Sem dependencias externas",
                    t2->text_secondary, 255u);
  }
}

int settings_aguas_paint(struct settings_app *app) {
  struct gui_surface *s;
  const struct gui_theme_v2 *t2 = comp2_theme();
  int32_t cx, cw;
  if (!app || !app->window || t2->shell_mode != CAPY_SHELL_AGUAS ||
      app->window->surface.width < 360u) {
    return -1;
  }
  s = &app->window->surface;
  rows_reset();

  {
    struct gui_rect bg = {0, 0, s->width, s->height};
    struct gui_rect sb = {0, 0, SETTINGS_AGUAS_SIDEBAR_W, s->height};
    struct gui_rect div_r = {SETTINGS_AGUAS_SIDEBAR_W, 0, 1u, s->height};
    comp2_fill_rect_alpha(s, NULL, &bg, t2->card_bg, 255u);
    comp2_fill_rect_alpha(s, NULL, &sb, t2->sidebar_bg, 255u);
    comp2_fill_rect_alpha(s, NULL, &div_r, t2->border_subtle, 220u);
  }

  for (int i = 0; i < SETTINGS_TAB_COUNT; ++i) {
    struct gui_rect tr = {12, 16 + i * 38, SETTINGS_AGUAS_SIDEBAR_W - 24u, 32u};
    int active = ((int)app->active_tab == i);
    if (active) comp2_fill_rounded_rect(s, NULL, &tr, 10u, t2->selection_bg, 255u);
    comp2_draw_icon(s, NULL, tr.x + 10, tr.y + 8, 16u, k_tab_icons[i],
                    active ? t2->accent : t2->text_secondary, 255u);
    comp2_draw_text_ellipsized(s, NULL, tr.x + 34, tr.y + 8, tr.width - 42u,
                               CAPY_FONT_BODY,
                               aguas_tab_name((enum settings_tab)i),
                               active ? t2->selection_fg : t2->text_primary,
                               255u);
  }

  cx = SETTINGS_AGUAS_SIDEBAR_W + 20;
  cw = (int32_t)s->width - cx - 20;
  if (cw < 160) cw = 160;

  comp2_draw_text(s, NULL, cx, 16, CAPY_FONT_TITLE,
                  aguas_tab_name(app->active_tab), t2->text_primary, 255u);

  if (app->active_tab == SETTINGS_TAB_DISPLAY) {
    const char *cur = g_shell_settings.theme[0] ? g_shell_settings.theme
                                                : "aguas-claro";
    int32_t card_w = (cw - 20) / 3;
    if (card_w < 104) card_w = 104;
    if (card_w > 136) card_w = 136;
    comp2_draw_text(s, NULL, cx, 50, CAPY_FONT_BODY, "Tema e Papel de Parede",
                    t2->text_secondary, 255u);
    paint_theme_preview_card(s, cx, 74, card_w, "Claro - Igarape", "aguas-claro",
                             0x0007565Bu, 0x00FFFFFFu, 0x00006B60u,
                             kstreq(cur, "aguas-claro"));
    paint_theme_preview_card(s, cx + card_w + 10, 74, card_w,
                             "Escuro - Vazante", "aguas-escuro",
                             0x000B183Bu, 0x00151F30u, 0x0066EDD2u,
                             kstreq(cur, "aguas-escuro"));
    paint_theme_preview_card(s, cx + (card_w + 10) * 2, 74, card_w,
                             "Buriti - Brasil", "aguas-buriti",
                             0x00743C52u, 0x00FAF6F4u, 0x00006B60u,
                             kstreq(cur, "aguas-buriti"));

    comp2_draw_text(s, NULL, cx, 176, CAPY_FONT_BODY, "Cor de destaque",
                    t2->text_secondary, 255u);
    for (int i = 0; i < 5; ++i) {
      int32_t sx = cx + 16 + i * 42;
      int32_t sy = 212;
      int sel = (g_shell_settings.accent_color == k_accent_swatches[i]) ||
                (t2->accent == k_accent_swatches[i]);
      if (sel) {
        comp2_draw_circle_aa(s, NULL, sx, sy, 15, t2->text_primary, 255u);
        comp2_draw_circle_aa(s, NULL, sx, sy, 13, t2->card_bg, 255u);
      }
      comp2_draw_circle_aa(s, NULL, sx, sy, 11, k_accent_swatches[i], 255u);
    }

    paint_toggle_row(s, cx, 244, cw, "Reduzir transparencia",
                     "Substitui vidro e blur por superficies solidas",
                     g_shell_settings.reduce_transparency);
    paint_toggle_row(s, cx, 298, cw, "Reduzir movimento",
                     "Desativa animacoes de menus e visualizadores",
                     g_shell_settings.reduce_motion);
    paint_toggle_row(s, cx, 352, cw, "Modo de desempenho maximo",
                     "Prioriza latencia minima de quadros em todo o sistema",
                     g_shell_settings.max_performance);
  } else {
    paint_legacy_tab_cards(app, s, cx, 56, cw);
  }

  if (app->status_text[0] && s->height > 26u) {
    comp2_draw_text_ellipsized(s, NULL, cx, (int32_t)s->height - 22,
                               (uint32_t)cw, CAPY_FONT_CAPTION,
                               app->status_text, t2->accent, 255u);
  }
  return 0;
}

int settings_aguas_handle_mouse(struct settings_app *app, int32_t x,
                                int32_t y) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  int32_t cx, cw;
  if (!app || !app->window || t2->shell_mode != CAPY_SHELL_AGUAS ||
      app->window->surface.width < 360u) {
    return -1;
  }

  /* Sidebar tabs */
  if (x < SETTINGS_AGUAS_SIDEBAR_W) {
    for (int i = 0; i < SETTINGS_TAB_COUNT; ++i) {
      if (x >= 12 && x < SETTINGS_AGUAS_SIDEBAR_W - 12 &&
          y >= 16 + i * 38 && y < 48 + i * 38) {
        settings_switch_tab(app, (enum settings_tab)i);
        compositor_invalidate(app->window->id);
        return 0;
      }
    }
    return 0;
  }

  cx = SETTINGS_AGUAS_SIDEBAR_W + 20;
  cw = (int32_t)app->window->surface.width - cx - 20;
  if (cw < 160) cw = 160;

  if (app->active_tab == SETTINGS_TAB_DISPLAY) {
    if (y >= 74 && y < 162) {
      int32_t card_w = (cw - 20) / 3;
      if (card_w < 104) card_w = 104;
      if (card_w > 136) card_w = 136;
      static const char *const themes[3] = {
          "aguas-claro", "aguas-escuro", "aguas-buriti"};
      static const char *const walls[3] = {"igarape", "vazante", "buriti"};
      static const uint32_t def_acc[3] = {
          0x00006B60u, 0x0066EDD2u, 0x00006B60u};
      for (int i = 0; i < 3; ++i) {
        int32_t tx = cx + i * (card_w + 10);
        if (x >= tx && x < tx + card_w) {
          kstrcpy(g_shell_settings.wallpaper,
                  sizeof(g_shell_settings.wallpaper), walls[i]);
          g_shell_settings.accent_color = def_acc[i];
          apply_theme_choice(themes[i]);
          save_and_apply_prefs();
          settings_set_status(app, "Tema aplicado", 0x00006B60u);
          return 0;
        }
      }
    }
    if (y >= 196 && y < 228) {
      for (int i = 0; i < 5; ++i) {
        int32_t sx = cx + 16 + i * 42;
        if (x >= sx - 16 && x <= sx + 16) {
          g_shell_settings.accent_color = k_accent_swatches[i];
          save_and_apply_prefs();
          settings_set_status(app, "Cor de destaque atualizada",
                              k_accent_swatches[i]);
          return 0;
        }
      }
    }
    if (x >= cx && x < cx + cw) {
      if (y >= 244 && y < 290) {
        g_shell_settings.reduce_transparency =
            g_shell_settings.reduce_transparency ? 0u : 1u;
        save_and_apply_prefs();
        return 0;
      }
      if (y >= 298 && y < 344) {
        g_shell_settings.reduce_motion =
            g_shell_settings.reduce_motion ? 0u : 1u;
        save_and_apply_prefs();
        return 0;
      }
      if (y >= 352 && y < 398) {
        g_shell_settings.max_performance =
            g_shell_settings.max_performance ? 0u : 1u;
        save_and_apply_prefs();
        return 0;
      }
    }
    return 0;
  }

  /* Dispatch registered rows on legacy-backed tabs. */
  {
    const struct settings_click_row *r = rows_hit(x, y);
    if (r) {
      switch (r->kind) {
      case SETTINGS_ROW_THEME: apply_theme_choice(r->arg); break;
      case SETTINGS_ROW_KEYBOARD: apply_keyboard_choice(r->arg); break;
      case SETTINGS_ROW_LANGUAGE: apply_language_choice(r->arg); break;
      case SETTINGS_ROW_NEWUSER: start_user_creation(); break;
      case SETTINGS_ROW_HOMEPAGE: start_homepage_edit(); break;
      default: break;
      }
      compositor_invalidate(app->window->id);
    }
  }
  return 0;
}
