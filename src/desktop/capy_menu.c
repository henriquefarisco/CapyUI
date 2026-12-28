#include "internal/aguas_shell.h"

#include "apps/file_manager.h"
#include "apps/settings.h"
#include "apps/task_manager.h"
#include "arch/x86_64/timebase.h"
#include "core/system_init.h"
#include "drivers/input/keyboard_layout.h"
#include "gui/taskbar.h"
#include "kernel/container.h"
#include "lang/app_language.h"

#include <stddef.h>

#define CAPY_MENU_X 10
#define CAPY_MENU_Y 38
#define CAPY_MENU_W 292
#define CAPY_MENU_H 340

#define APPS_GRID_X 310
#define APPS_GRID_Y 72
#define APPS_GRID_W 356
#define APPS_GRID_H 240

#define POWER_MENU_X (CAPY_MENU_X + CAPY_MENU_W + 8)
#define POWER_MENU_W 248
#define POWER_MENU_H 164
#define POWER_MENU_Y (CAPY_MENU_Y + CAPY_MENU_H - POWER_MENU_H)

enum capy_power_opt_id {
  CM_PWR_LOGOUT = 0,
  CM_PWR_REBOOT = 1,
  CM_PWR_SHUTDOWN = 2,
  CM_PWR_COUNT = 3
};

enum capy_menu_row_id {
  CM_ROW_ABOUT = 0,
  CM_ROW_SEP1 = 1,
  CM_ROW_APPS = 2,
  CM_ROW_SETTINGS = 3,
  CM_ROW_SEARCH = 4,
  CM_ROW_WORKSPACES = 5,
  CM_ROW_SEP2 = 6,
  CM_ROW_FORCE_QUIT = 7,
  CM_ROW_SEP3 = 8,
  CM_ROW_LOCK = 9,
  CM_ROW_LOGOUT = 10,
  CM_ROW_SHUTDOWN = 11,
  CM_ROW_COUNT = 12
};

struct capy_menu_item_def {
  const char *label;
  const char *hint;
  uint16_t icon;
  uint8_t is_sep;
  uint8_t is_danger;
  uint8_t has_sub;
};

static const struct capy_menu_item_def k_capy_rows[CM_ROW_COUNT] = {
    {"Sobre o CapyOS", NULL, CAPY_ICON_INFO, 0u, 0u, 0u},
    {NULL, NULL, 0u, 1u, 0u, 0u},
    {"Aplicativos", NULL, CAPY_ICON_GRID, 0u, 0u, 1u},
    {"Ajustes", NULL, CAPY_ICON_SETTINGS, 0u, 0u, 0u},
    {"Buscar", "Alt+Espa\xc3\xa7" "o", CAPY_ICON_SEARCH, 0u, 0u, 0u},
    {"Espa\xc3\xa7" "os", "Super+Tab", CAPY_ICON_LAYERS, 0u, 0u, 0u},
    {NULL, NULL, 0u, 1u, 0u, 0u},
    {"For\xc3\xa7" "ar encerramento...", "Ctrl+Alt+Esc", CAPY_ICON_WARNING, 0u, 0u, 0u},
    {NULL, NULL, 0u, 1u, 0u, 0u},
    {"Bloquear tela", NULL, CAPY_ICON_LOCK, 0u, 0u, 0u},
    {"Encerrar sess\xc3\xa3" "o", NULL, CAPY_ICON_LOGOUT, 0u, 0u, 0u},
    {"Desligar...", NULL, CAPY_ICON_POWER, 0u, 1u, 1u}};

static const char *capy_row_label(int idx) {
  switch (idx) {
  case CM_ROW_ABOUT:
    return APP_T("Sobre o CapyOS", "About CapyOS", "Acerca de CapyOS");
  case CM_ROW_APPS:
    return APP_T("Aplicativos", "Applications", "Aplicaciones");
  case CM_ROW_SETTINGS:
    return APP_T("Ajustes", "Settings", "Ajustes");
  case CM_ROW_SEARCH:
    return APP_T("Buscar", "Search", "Buscar");
  case CM_ROW_WORKSPACES:
    return APP_T("Espa\xc3\xa7" "os", "Workspaces", "Espacios");
  case CM_ROW_FORCE_QUIT:
    return APP_T("For\xc3\xa7" "ar encerramento...", "Force Quit...",
                 "Forzar cierre...");
  case CM_ROW_LOCK:
    return APP_T("Bloquear tela", "Lock Screen", "Bloquear pantalla");
  case CM_ROW_LOGOUT:
    return APP_T("Encerrar sess\xc3\xa3" "o", "Log Out", "Cerrar sesi\xc3\xb3" "n");
  case CM_ROW_SHUTDOWN:
    return APP_T("Desligar...", "Power...", "Apagar...");
  default:
    return "";
  }
}

static const char *power_opt_label(int idx) {
  switch (idx) {
  case CM_PWR_LOGOUT:
    return APP_T("Encerrar sess\xc3\xa3" "o", "Log Out", "Cerrar sesi\xc3\xb3" "n");
  case CM_PWR_REBOOT:
    return APP_T("Reiniciar", "Restart", "Reiniciar");
  case CM_PWR_SHUTDOWN:
    return APP_T("Desligar", "Shut Down", "Apagar");
  default:
    return "";
  }
}

static void power_menu_rect(struct gui_rect *out) {
  uint32_t sw = g_aguas.ds ? g_aguas.ds->screen_w : 1280u;
  int32_t px = POWER_MENU_X;
  if (!out) return;
  if (px + POWER_MENU_W + 8 > (int32_t)sw) {
    px = (int32_t)sw - POWER_MENU_W - 8;
    if (px < 8) px = 8;
  }
  out->x = px;
  out->y = POWER_MENU_Y;
  out->width = POWER_MENU_W;
  out->height = POWER_MENU_H;
}

static void power_row_rect(int idx, struct gui_rect *out) {
  struct gui_rect pr;
  if (!out) return;
  power_menu_rect(&pr);
  out->x = pr.x + 10;
  out->y = pr.y + 42 + idx * 38;
  out->width = pr.width - 20u;
  out->height = 34u;
}

static void draw_restart_icon(struct gui_surface *s, int32_t x, int32_t y,
                              uint32_t color) {
  struct gui_rect ring = {x + 2, y + 2, 12u, 12u};
  comp2_stroke_rounded_rect(s, NULL, &ring, 6u, 2u, color, 255u);
  comp2_draw_line_aa(s, NULL, x + 13, y + 2, x + 13, y + 6, color, 255u);
  comp2_draw_line_aa(s, NULL, x + 9, y + 6, x + 13, y + 6, color, 255u);
  comp2_draw_line_aa(s, NULL, x + 12, y + 2, x + 12, y + 5, color, 255u);
}

static void activate_power_opt(int idx) {
  aguas_shell_close_overlays();
  if (idx == CM_PWR_LOGOUT) {
    aguas_shell_trigger_logout();
  } else if (idx == CM_PWR_REBOOT) {
    aguas_shell_trigger_reboot();
  } else if (idx == CM_PWR_SHUTDOWN) {
    aguas_shell_trigger_shutdown();
  }
}

static const char *const k_drop_items[5][3] = {
    {"Nova janela Arquivos", "Abrir Terminal", "Fechar janela em foco"},
    {"Ajustes do sistema", "Alternar idioma", "Buscar no sistema"},
    {"Vis\xc3\xa3" "o de Espa\xc3\xa7" "os", "Alternar Claro/Escuro",
     "Reduzir transpar\xc3\xaa" "ncia"},
    {"Minimizar janela", "Maximizar / Restaurar", "Pr\xc3\xb3" "ximo espa\xc3\xa7" "o"},
    {"For\xc3\xa7" "ar encerramento", "Monitor de cont\xc3\xaa" "ineres",
     "Sobre o CapyOS"}};

static int32_t capy_row_rect(int idx, struct gui_rect *out) {
  int32_t y = CAPY_MENU_Y + 10;
  for (int i = 0; i < CM_ROW_COUNT; ++i) {
    int32_t h = k_capy_rows[i].is_sep ? 10 : 32;
    if (i == idx) {
      if (out) {
        out->x = CAPY_MENU_X + 8;
        out->y = y;
        out->width = CAPY_MENU_W - 16u;
        out->height = (uint32_t)h;
      }
      return y;
    }
    y += h;
  }
  return y;
}

static void apps_grid_cell_rect(int idx, struct gui_rect *out) {
  int col = idx & 1;
  int row = idx >> 1;
  if (!out) return;
  out->x = APPS_GRID_X + 12 + col * 168;
  out->y = APPS_GRID_Y + 12 + row * 44;
  out->width = 160u;
  out->height = 38u;
}

static void activate_capy_row(int idx) {
  switch (idx) {
  case CM_ROW_ABOUT:
    aguas_shell_open_overlay(AGUAS_OV_ABOUT);
    break;
  case CM_ROW_APPS:
    g_aguas.power_menu_open = 0;
    g_aguas.power_menu_pinned = 0;
    g_aguas.hover_power_row = -1;
    /* Hover may already have opened the panel before the click. */
    g_aguas.aplicativos_open = 1;
    g_aguas.hover_menu_row = CM_ROW_APPS;
    g_aguas.hover_app_grid_idx = 0;
    g_aguas.aplicativos_leave_us = 0u;
    compositor_invalidate_all();
    break;
  case CM_ROW_SETTINGS:
    aguas_shell_close_overlays();
    settings_open();
    break;
  case CM_ROW_SEARCH:
    aguas_shell_open_overlay(AGUAS_OV_CAPY_SEARCH);
    break;
  case CM_ROW_WORKSPACES:
    aguas_shell_open_overlay(AGUAS_OV_WORKSPACES);
    break;
  case CM_ROW_FORCE_QUIT:
    aguas_shell_close_overlays();
    task_manager_open_view(TASK_MANAGER_VIEW_CONTAINERS);
    break;
  case CM_ROW_LOCK:
    aguas_shell_open_overlay(AGUAS_OV_LOCK_SCREEN);
    break;
  case CM_ROW_LOGOUT:
    aguas_shell_close_overlays();
    aguas_shell_trigger_logout();
    break;
  case CM_ROW_SHUTDOWN:
    g_aguas.aplicativos_open = 0;
    g_aguas.hover_app_grid_idx = -1;
    g_aguas.aplicativos_leave_us = 0u;
    if (g_aguas.power_menu_open && g_aguas.power_menu_pinned) {
      g_aguas.power_menu_open = 0;
      g_aguas.power_menu_pinned = 0;
      g_aguas.hover_power_row = -1;
    } else {
      g_aguas.power_menu_open = 1;
      g_aguas.power_menu_pinned = 1;
    }
    g_aguas.power_menu_leave_us = 0u;
    compositor_invalidate_all();
    break;
  default:
    break;
  }
}

static void activate_menubar_drop_row(int menu_idx, int row) {
  struct gui_window *focused = compositor_focused_window();
  aguas_shell_close_overlays();
  if (menu_idx == 0) {
    if (row == 0) file_manager_open();
    else if (row == 1 && g_aguas.ds) desktop_open_terminal(g_aguas.ds);
    else if (row == 2 && focused) desktop_close_window(g_aguas.ds, focused);
  } else if (menu_idx == 1) {
    if (row == 0) settings_open();
    else if (row == 1) {
      settings_open();
    } else if (row == 2) aguas_shell_open_overlay(AGUAS_OV_CAPY_SEARCH);
  } else if (menu_idx == 2) {
    extern struct system_settings g_shell_settings;
    if (row == 0) {
      aguas_shell_open_overlay(AGUAS_OV_WORKSPACES);
    } else if (row == 1) {
      const struct gui_theme_v2 *t2 = comp2_theme();
      uint8_t next_dark = t2->dark_mode ? 0u : 1u;
      g_shell_settings.dark_mode = next_dark;
      comp2_set_dark_mode(next_dark);
      (void)system_save_settings(&g_shell_settings);
      compositor_invalidate_all();
    } else if (row == 2) {
      const struct gui_theme_v2 *t2 = comp2_theme();
      uint8_t next_rt = t2->reduce_transparency ? 0u : 1u;
      g_shell_settings.reduce_transparency = next_rt;
      comp2_set_visual_prefs(t2->accent, t2->wallpaper_id, next_rt,
                             t2->reduce_motion, t2->max_performance,
                             t2->shell_mode, t2->brightness_pct);
      (void)system_save_settings(&g_shell_settings);
      compositor_invalidate_all();
    }
  } else if (menu_idx == 3 && focused) {
    if (row == 0) compositor_minimize_window(focused->id);
    else if (row == 1 && g_aguas.ds) {
      uint32_t avail = g_aguas.ds->screen_h > (uint32_t)AGUAS_DOCK_SAFE_BOTTOM
                           ? g_aguas.ds->screen_h - (uint32_t)AGUAS_DOCK_SAFE_BOTTOM
                           : g_aguas.ds->screen_h;
      compositor_toggle_maximize_window(focused->id, g_aguas.ds->screen_w, avail);
    } else if (row == 2) {
      uint8_t next_ws = (uint8_t)((compositor_active_workspace() + 1u) %
                                  (uint8_t)g_aguas.ws_count);
      compositor_set_active_workspace(next_ws);
    }
  } else if (menu_idx == 4) {
    if (row == 0 && focused) {
      (void)container_force_kill_unresponsive_or_focused(focused->gfx_owner_pid);
    } else if (row == 1) {
      task_manager_open_view(TASK_MANAGER_VIEW_CONTAINERS);
    } else if (row == 2) {
      aguas_shell_open_overlay(AGUAS_OV_ABOUT);
    }
  }
}

void aguas_capy_menu_paint(struct gui_surface *s) {
  const struct gui_theme_v2 *t2 = comp2_theme();

  if (g_aguas.overlay == AGUAS_OV_MENUBAR_DROP) {
    struct gui_rect dr;
    int m = g_aguas.active_menubar_menu;
    if (m < 0 || m >= 5) return;
    aguas_menubar_dropdown_rect(&dr);
    aguas_draw_glass_panel(s, &dr, 14u, 232u);
    for (int r = 0; r < 3; ++r) {
      struct gui_rect rr = {dr.x + 8, dr.y + 10 + r * 36, dr.width - 16u, 32u};
      int hov = (g_aguas.hover_menu_row == r);
      if (hov) comp2_fill_rounded_rect(s, NULL, &rr, 8u, t2->selection_bg, 235u);
      comp2_draw_text(s, NULL, rr.x + 12, rr.y + 8, CAPY_FONT_BODY,
                      k_drop_items[m][r],
                      hov ? t2->selection_fg : t2->text_primary, 255u);
    }
    return;
  }

  /* Main Capy Menu panel (07-menu.png). */
  struct gui_rect mr = {CAPY_MENU_X, CAPY_MENU_Y, CAPY_MENU_W, CAPY_MENU_H};
  aguas_draw_glass_panel(s, &mr, 18u, 232u);

  for (int i = 0; i < CM_ROW_COUNT; ++i) {
    struct gui_rect rr;
    capy_row_rect(i, &rr);
    if (k_capy_rows[i].is_sep) {
      struct gui_rect line = {rr.x + 8, rr.y + 4, rr.width - 16u, 1u};
      comp2_fill_rect_alpha(s, NULL, &line, t2->border_subtle, 180u);
      continue;
    }
    int active = (g_aguas.hover_menu_row == i) ||
                 (i == CM_ROW_APPS && g_aguas.aplicativos_open) ||
                 (i == CM_ROW_SHUTDOWN && g_aguas.power_menu_open);
    uint32_t danger_text = t2->dark_mode ? 0x00FF7B82u : t2->danger_bg;
    uint32_t fg = t2->text_primary;
    if (k_capy_rows[i].is_danger) fg = active ? t2->danger_fg : danger_text;
    else if (active) fg = t2->selection_fg;
    if (active) {
      comp2_fill_rounded_rect(
          s, NULL, &rr, 9u,
          k_capy_rows[i].is_danger ? t2->danger_bg : t2->selection_bg, 235u);
    }
    comp2_draw_icon(s, NULL, rr.x + 10, rr.y + 7, 18u, k_capy_rows[i].icon, fg,
                    255u);
    comp2_draw_text(s, NULL, rr.x + 36, rr.y + 8, CAPY_FONT_BODY,
                    capy_row_label(i), fg, 255u);
    if (k_capy_rows[i].has_sub) {
      comp2_draw_icon(s, NULL, rr.x + (int32_t)rr.width - 22, rr.y + 9, 14u,
                      CAPY_ICON_CHEVRON_RIGHT,
                      active ? fg : t2->text_secondary, 255u);
    } else if (k_capy_rows[i].hint) {
      uint32_t hw = comp2_measure_text(CAPY_FONT_CAPTION, k_capy_rows[i].hint);
      comp2_draw_text(s, NULL, rr.x + (int32_t)rr.width - (int32_t)hw - 10,
                      rr.y + 9, CAPY_FONT_CAPTION, k_capy_rows[i].hint,
                      active ? fg : t2->text_secondary, 255u);
    }
  }

  /* Cascading 2-column Aplicativos grid (07-menu.png). */
  if (g_aguas.aplicativos_open) {
    uint32_t count = 0u;
    const struct aguas_app_entry *apps = aguas_shell_apps(&count);
    struct gui_rect gr = {APPS_GRID_X, APPS_GRID_Y, APPS_GRID_W, APPS_GRID_H};
    aguas_draw_glass_panel(s, &gr, 18u, 236u);
    for (uint32_t i = 0u; i < count; ++i) {
      struct gui_rect cr;
      int hov = (g_aguas.hover_app_grid_idx == (int)i);
      apps_grid_cell_rect((int)i, &cr);
      if (hov) {
        comp2_fill_rounded_rect(s, NULL, &cr, 10u, t2->selection_bg, 235u);
      }
      comp2_draw_app_plaque(s, NULL, cr.x + 6, cr.y + 5, 28u, apps[i].plaque_id,
                            255u);
      comp2_draw_text_ellipsized(s, NULL, cr.x + 42, cr.y + 11, 112u,
                                 CAPY_FONT_BODY, apps[i].label,
                                 hov ? t2->selection_fg : t2->text_primary,
                                 255u);
    }
  }

  /* Power options popover (Logoff / Reiniciar / Desligar). */
  if (g_aguas.power_menu_open) {
    struct gui_rect pr;
    struct gui_rect hsep;
    const char *hdr = APP_T("Op\xc3\xa7\xc3\xb5" "es de energia", "Power Options",
                            "Opciones de energ\xc3\xad" "a");
    uint32_t danger_text = t2->dark_mode ? 0x00FF7B82u : t2->danger_bg;
    power_menu_rect(&pr);
    aguas_draw_glass_panel(s, &pr, 16u, 236u);
    if (!t2->reduce_transparency && !t2->max_performance) {
      comp2_stroke_rounded_rect(s, NULL, &pr, 16u, 1u,
                                t2->dark_mode ? 0x0066809Au : 0x00FFFFFFu,
                                t2->dark_mode ? 96u : 150u);
    }
    comp2_draw_text(s, NULL, pr.x + 14, pr.y + 11, CAPY_FONT_CAPTION, hdr,
                    t2->text_secondary, 255u);
    hsep = (struct gui_rect){pr.x + 12, pr.y + 33, pr.width - 24u, 1u};
    comp2_fill_rect_alpha(s, NULL, &hsep, t2->border_subtle, 180u);

    for (int i = 0; i < CM_PWR_COUNT; ++i) {
      struct gui_rect rr;
      struct gui_rect badge;
      int hov = (g_aguas.hover_power_row == i);
      int is_danger = (i == CM_PWR_SHUTDOWN);
      uint32_t fg = is_danger ? (hov ? t2->danger_fg : danger_text)
                              : (hov ? t2->selection_fg : t2->text_primary);
      uint32_t badge_bg = is_danger
                              ? (hov ? 0x007E1F25u
                                     : (t2->dark_mode ? 0x003A1E26u : 0x00FBE4E6u))
                              : (hov ? t2->accent : t2->sidebar_bg);
      uint32_t icon_col = is_danger
                              ? (hov ? t2->danger_fg : danger_text)
                              : (hov ? (t2->dark_mode ? 0x000A191Eu : 0x00FFFFFFu)
                                     : t2->text_primary);
      power_row_rect(i, &rr);
      if (hov) {
        comp2_fill_rounded_rect(s, NULL, &rr, 10u,
                                is_danger ? t2->danger_bg : t2->selection_bg,
                                is_danger ? 240u : 235u);
        comp2_stroke_rounded_rect(s, NULL, &rr, 10u, 1u,
                                  is_danger ? 0x00FFFFFFu : t2->accent,
                                  is_danger ? 72u : 165u);
      }
      badge = (struct gui_rect){rr.x + 6, rr.y + 5, 24u, 24u};
      comp2_fill_rounded_rect(s, NULL, &badge, 7u, badge_bg, 235u);
      if (i == CM_PWR_REBOOT) {
        draw_restart_icon(s, badge.x + 4, badge.y + 4, icon_col);
      } else {
        uint16_t ic = (i == CM_PWR_LOGOUT) ? CAPY_ICON_LOGOUT : CAPY_ICON_POWER;
        comp2_draw_icon(s, NULL, badge.x + 4, badge.y + 4, 16u, ic, icon_col,
                        255u);
      }
      comp2_draw_text(s, NULL, rr.x + 38, rr.y + 9, CAPY_FONT_BODY,
                      power_opt_label(i), fg, 255u);
    }
  }
}

int aguas_capy_menu_handle_mouse_down(int32_t x, int32_t y) {
  if (g_aguas.overlay == AGUAS_OV_MENUBAR_DROP) {
    struct gui_rect dr;
    aguas_menubar_dropdown_rect(&dr);
    if (!aguas_pt_in_rect(x, y, &dr)) return 0;
    for (int r = 0; r < 3; ++r) {
      struct gui_rect rr = {dr.x + 8, dr.y + 10 + r * 36, dr.width - 16u, 32u};
      if (aguas_pt_in_rect(x, y, &rr)) {
        activate_menubar_drop_row(g_aguas.active_menubar_menu, r);
        return 1;
      }
    }
    return 1;
  }

  if (g_aguas.power_menu_open) {
    struct gui_rect pr;
    power_menu_rect(&pr);
    if (aguas_pt_in_rect(x, y, &pr)) {
      for (int i = 0; i < CM_PWR_COUNT; ++i) {
        struct gui_rect rr;
        power_row_rect(i, &rr);
        if (aguas_pt_in_rect(x, y, &rr)) {
          activate_power_opt(i);
          return 1;
        }
      }
      return 1;
    }
  }

  if (g_aguas.aplicativos_open) {
    struct gui_rect gr = {APPS_GRID_X, APPS_GRID_Y, APPS_GRID_W, APPS_GRID_H};
    if (aguas_pt_in_rect(x, y, &gr)) {
      for (int i = 0; i < (int)CAPY_PLAQUE_COUNT; ++i) {
        struct gui_rect cr;
        apps_grid_cell_rect(i, &cr);
        if (aguas_pt_in_rect(x, y, &cr)) {
          aguas_shell_close_overlays();
          aguas_shell_launch_app_by_plaque((uint8_t)i);
          return 1;
        }
      }
      return 1;
    }
  }

  struct gui_rect mr = {CAPY_MENU_X, CAPY_MENU_Y, CAPY_MENU_W, CAPY_MENU_H};
  if (!aguas_pt_in_rect(x, y, &mr)) return 0;
  for (int i = 0; i < CM_ROW_COUNT; ++i) {
    struct gui_rect rr;
    if (k_capy_rows[i].is_sep) continue;
    capy_row_rect(i, &rr);
    if (aguas_pt_in_rect(x, y, &rr)) {
      activate_capy_row(i);
      return 1;
    }
  }
  return 1;
}

int aguas_capy_menu_handle_right_click(int32_t x, int32_t y) {
  if (!g_aguas.aplicativos_open) return 0;
  struct gui_rect gr = {APPS_GRID_X, APPS_GRID_Y, APPS_GRID_W, APPS_GRID_H};
  if (!aguas_pt_in_rect(x, y, &gr)) return 0;
  for (int i = 0; i < (int)CAPY_PLAQUE_COUNT; ++i) {
    struct gui_rect cr;
    apps_grid_cell_rect(i, &cr);
    if (aguas_pt_in_rect(x, y, &cr)) {
      aguas_dock_toggle_pin((uint8_t)i);
      return 1;
    }
  }
  return 1;
}

int aguas_capy_menu_handle_mouse_move(int32_t x, int32_t y) {
  int changed = 0;
  if (g_aguas.overlay == AGUAS_OV_MENUBAR_DROP) {
    struct gui_rect dr;
    int next = -1;
    aguas_menubar_dropdown_rect(&dr);
    if (aguas_pt_in_rect(x, y, &dr)) {
      for (int r = 0; r < 3; ++r) {
        struct gui_rect rr = {dr.x + 8, dr.y + 10 + r * 36, dr.width - 16u, 32u};
        if (aguas_pt_in_rect(x, y, &rr)) { next = r; break; }
      }
    }
    if (next != g_aguas.hover_menu_row) {
      g_aguas.hover_menu_row = next;
      compositor_invalidate_all();
    }
    return next >= 0;
  }

  struct gui_rect mr = {CAPY_MENU_X, CAPY_MENU_Y, CAPY_MENU_W, CAPY_MENU_H};
  struct gui_rect gr = {APPS_GRID_X, APPS_GRID_Y, APPS_GRID_W, APPS_GRID_H};
  struct gui_rect pr;
  struct gui_rect corridor = {CAPY_MENU_X + CAPY_MENU_W - 12, 64,
                              APPS_GRID_X - (CAPY_MENU_X + CAPY_MENU_W) + 28,
                              APPS_GRID_H + 16};
  struct gui_rect power_corridor;
  int next_row = -1;
  int next_grid = -1;
  int next_power = -1;

  power_menu_rect(&pr);
  {
    int32_t cor_x0 = CAPY_MENU_X + CAPY_MENU_W - 12;
    int32_t cor_w = pr.x - (CAPY_MENU_X + CAPY_MENU_W) + 28;
    if (cor_w < 16) cor_w = 16;
    power_corridor = (struct gui_rect){
        cor_x0, pr.y - 12, (uint32_t)cor_w, pr.height + 24u};
  }

  if (aguas_pt_in_rect(x, y, &mr)) {
    for (int i = 0; i < CM_ROW_COUNT; ++i) {
      struct gui_rect rr;
      if (k_capy_rows[i].is_sep) continue;
      capy_row_rect(i, &rr);
      if (aguas_pt_in_rect(x, y, &rr)) { next_row = i; break; }
    }
    if (next_row == CM_ROW_APPS) {
      if (g_aguas.power_menu_open) {
        g_aguas.power_menu_open = 0;
        g_aguas.power_menu_pinned = 0;
        g_aguas.hover_power_row = -1;
        g_aguas.power_menu_leave_us = 0u;
        changed = 1;
      }
      if (!g_aguas.aplicativos_open) {
        g_aguas.aplicativos_open = 1;
        changed = 1;
      }
      g_aguas.aplicativos_leave_us = 0u;
    } else if (next_row == CM_ROW_SHUTDOWN) {
      if (g_aguas.aplicativos_open) {
        g_aguas.aplicativos_open = 0;
        g_aguas.hover_app_grid_idx = -1;
        g_aguas.aplicativos_leave_us = 0u;
        changed = 1;
      }
      if (!g_aguas.power_menu_open) {
        g_aguas.power_menu_open = 1;
        changed = 1;
      }
      g_aguas.power_menu_leave_us = 0u;
    } else {
      if (g_aguas.aplicativos_open && g_aguas.aplicativos_leave_us == 0u) {
        g_aguas.aplicativos_leave_us = x64_timebase_now_us();
      }
      if (g_aguas.power_menu_open && !g_aguas.power_menu_pinned &&
          g_aguas.power_menu_leave_us == 0u) {
        g_aguas.power_menu_leave_us = x64_timebase_now_us();
      }
    }
  } else if (g_aguas.power_menu_open && aguas_pt_in_rect(x, y, &pr)) {
    g_aguas.power_menu_leave_us = 0u;
    next_row = CM_ROW_SHUTDOWN;
    for (int i = 0; i < CM_PWR_COUNT; ++i) {
      struct gui_rect rr;
      power_row_rect(i, &rr);
      if (aguas_pt_in_rect(x, y, &rr)) { next_power = i; break; }
    }
  } else if (g_aguas.power_menu_open &&
             aguas_pt_in_rect(x, y, &power_corridor)) {
    g_aguas.power_menu_leave_us = 0u;
    next_row = CM_ROW_SHUTDOWN;
  } else if (g_aguas.aplicativos_open && aguas_pt_in_rect(x, y, &gr)) {
    g_aguas.aplicativos_leave_us = 0u;
    for (int i = 0; i < (int)CAPY_PLAQUE_COUNT; ++i) {
      struct gui_rect cr;
      apps_grid_cell_rect(i, &cr);
      if (aguas_pt_in_rect(x, y, &cr)) { next_grid = i; break; }
    }
  } else if (g_aguas.aplicativos_open && aguas_pt_in_rect(x, y, &corridor)) {
    g_aguas.aplicativos_leave_us = 0u;
  } else {
    if (g_aguas.aplicativos_open && g_aguas.aplicativos_leave_us == 0u) {
      g_aguas.aplicativos_leave_us = x64_timebase_now_us();
    }
    if (g_aguas.power_menu_open && !g_aguas.power_menu_pinned &&
        g_aguas.power_menu_leave_us == 0u) {
      g_aguas.power_menu_leave_us = x64_timebase_now_us();
    }
  }

  if (next_row != g_aguas.hover_menu_row ||
      next_grid != g_aguas.hover_app_grid_idx ||
      next_power != g_aguas.hover_power_row) {
    g_aguas.hover_menu_row = next_row;
    g_aguas.hover_app_grid_idx = next_grid;
    g_aguas.hover_power_row = next_power;
    changed = 1;
  }
  if (changed) compositor_invalidate_all();
  return 1;
}

int aguas_capy_menu_handle_key(uint32_t keycode) {
  if (g_aguas.power_menu_open &&
      (g_aguas.hover_power_row >= 0 || g_aguas.power_menu_pinned)) {
    if (keycode == KEY_DOWN) {
      g_aguas.hover_power_row =
          g_aguas.hover_power_row < 0
              ? 0
              : (g_aguas.hover_power_row + 1) % CM_PWR_COUNT;
      compositor_invalidate_all();
      return 1;
    }
    if (keycode == KEY_UP) {
      g_aguas.hover_power_row =
          g_aguas.hover_power_row < 0
              ? (CM_PWR_COUNT - 1)
              : (g_aguas.hover_power_row + CM_PWR_COUNT - 1) % CM_PWR_COUNT;
      compositor_invalidate_all();
      return 1;
    }
    if (keycode == KEY_LEFT) {
      g_aguas.power_menu_open = 0;
      g_aguas.power_menu_pinned = 0;
      g_aguas.hover_power_row = -1;
      g_aguas.hover_menu_row = CM_ROW_SHUTDOWN;
      compositor_invalidate_all();
      return 1;
    }
    if (keycode == '\n' || keycode == '\r') {
      if (g_aguas.hover_power_row >= 0) {
        activate_power_opt(g_aguas.hover_power_row);
      } else {
        g_aguas.hover_power_row = CM_PWR_LOGOUT;
        compositor_invalidate_all();
      }
      return 1;
    }
    return 1;
  }
  /* A visible grid is only a preview until a cell has focus. */
  if (g_aguas.aplicativos_open && g_aguas.hover_app_grid_idx >= 0) {
    int idx = g_aguas.hover_app_grid_idx;
    g_aguas.aplicativos_leave_us = 0u;
    g_aguas.hover_menu_row = CM_ROW_APPS;
    if (keycode == '\n' || keycode == '\r') {
      aguas_shell_close_overlays();
      aguas_shell_launch_app_by_plaque((uint8_t)idx);
      return 1;
    }
    if (keycode == KEY_LEFT && !(idx & 1)) {
      g_aguas.aplicativos_open = 0;
      idx = -1;
    } else if (keycode == KEY_LEFT) {
      idx--;
    } else if (keycode == KEY_RIGHT && !(idx & 1) && idx + 1 < CAPY_PLAQUE_COUNT) {
      idx++;
    } else if (keycode == KEY_DOWN && idx + 2 < CAPY_PLAQUE_COUNT) {
      idx += 2;
    } else if (keycode == KEY_UP && idx >= 2) {
      idx -= 2;
    } else {
      return 1;
    }
    g_aguas.hover_app_grid_idx = idx;
    compositor_invalidate_all();
    return 1;
  }
  if (keycode == KEY_DOWN) {
    int cur = g_aguas.hover_menu_row < 0 ? 0 : g_aguas.hover_menu_row + 1;
    while (cur < CM_ROW_COUNT && k_capy_rows[cur].is_sep) cur++;
    if (cur >= CM_ROW_COUNT) cur = 0;
    g_aguas.hover_menu_row = cur;
    g_aguas.aplicativos_open = (cur == CM_ROW_APPS);
    g_aguas.aplicativos_leave_us = 0u;
    if (cur != CM_ROW_SHUTDOWN) {
      g_aguas.power_menu_open = 0;
      g_aguas.power_menu_pinned = 0;
      g_aguas.hover_power_row = -1;
    }
    compositor_invalidate_all();
    return 1;
  }
  if (keycode == KEY_UP) {
    int cur = g_aguas.hover_menu_row <= 0 ? CM_ROW_COUNT - 1 : g_aguas.hover_menu_row - 1;
    while (cur >= 0 && k_capy_rows[cur].is_sep) cur--;
    if (cur < 0) cur = CM_ROW_COUNT - 1;
    g_aguas.hover_menu_row = cur;
    g_aguas.aplicativos_open = (cur == CM_ROW_APPS);
    g_aguas.aplicativos_leave_us = 0u;
    if (cur != CM_ROW_SHUTDOWN) {
      g_aguas.power_menu_open = 0;
      g_aguas.power_menu_pinned = 0;
      g_aguas.hover_power_row = -1;
    }
    compositor_invalidate_all();
    return 1;
  }
  if (keycode == KEY_RIGHT && g_aguas.hover_menu_row == CM_ROW_APPS) {
    activate_capy_row(CM_ROW_APPS);
    return 1;
  }
  if (keycode == KEY_RIGHT && g_aguas.hover_menu_row == CM_ROW_SHUTDOWN) {
    g_aguas.aplicativos_open = 0;
    g_aguas.hover_app_grid_idx = -1;
    g_aguas.power_menu_open = 1;
    g_aguas.power_menu_pinned = 1;
    g_aguas.hover_power_row = CM_PWR_LOGOUT;
    compositor_invalidate_all();
    return 1;
  }
  if (keycode == KEY_LEFT) {
    if (g_aguas.aplicativos_open || g_aguas.power_menu_open) {
      g_aguas.aplicativos_open = 0;
      g_aguas.hover_app_grid_idx = -1;
      g_aguas.power_menu_open = 0;
      g_aguas.power_menu_pinned = 0;
      g_aguas.hover_power_row = -1;
      compositor_invalidate_all();
      return 1;
    }
  }
  if ((keycode == '\n' || keycode == '\r') && g_aguas.hover_menu_row >= 0) {
    if (g_aguas.hover_menu_row == CM_ROW_SHUTDOWN) {
      g_aguas.aplicativos_open = 0;
      g_aguas.hover_app_grid_idx = -1;
      g_aguas.power_menu_open = 1;
      g_aguas.power_menu_pinned = 1;
      g_aguas.hover_power_row = CM_PWR_LOGOUT;
      compositor_invalidate_all();
      return 1;
    }
    activate_capy_row(g_aguas.hover_menu_row);
    return 1;
  }
  /* The open launcher owns keyboard input, including unused keys. */
  return 1;
}
