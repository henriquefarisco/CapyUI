#include "internal/aguas_shell.h"

#include "apps/calculator.h"
#include "apps/file_manager.h"
#include "apps/media_player.h"
#include "apps/settings.h"
#include "apps/software_center.h"
#include "apps/task_manager.h"
#include "apps/text_editor.h"
#include "arch/x86_64/timebase.h"
#include "../file_interaction.h"
#include "core/version.h"
#include "drivers/acpi/acpi_power_devices.h"
#include "drivers/input/keyboard_layout.h"
#include "gui/context_menu.h"
#include "gui/desktop_runtime.h"
#include "gui/inline_prompt.h"
#include "gui/taskbar.h"
#include "memory/kmem.h"
#include "util/kstring.h"

#include <stddef.h>

struct aguas_shell g_aguas;

static const struct aguas_app_entry k_aguas_apps[CAPY_PLAQUE_COUNT] = {
    {CAPY_PLAQUE_FILES, CAPY_ICON_FOLDER, "Arquivos", "File Manager"},
    {CAPY_PLAQUE_BROWSER, CAPY_ICON_GLOBE, "Navegador", "CapyBrowser"},
    {CAPY_PLAQUE_EDITOR, CAPY_ICON_FILE_TEXT, "Editor", "Text Editor"},
    {CAPY_PLAQUE_CAPYAI, CAPY_ICON_AI_CHAT, "CapyAI", "CapyAI"},
    {CAPY_PLAQUE_MEDIA, CAPY_ICON_MUSIC, "Músicas", "Media Player"},
    {CAPY_PLAQUE_TERMINAL, CAPY_ICON_TERMINAL, "Terminal", "Terminal"},
    {CAPY_PLAQUE_SOFTWARE, CAPY_ICON_PACKAGE, "Programas", "Software Center"},
    {CAPY_PLAQUE_TASKS, CAPY_ICON_CHART_LINE, "Tarefas", "Task Manager"},
    {CAPY_PLAQUE_SETTINGS, CAPY_ICON_SETTINGS, "Ajustes", "Settings"},
    {CAPY_PLAQUE_CALCULATOR, CAPY_ICON_CALCULATOR, "Calculadora", "Calculator"}};

int aguas_pt_in_rect(int32_t x, int32_t y, const struct gui_rect *r) {
  if (!r || r->width == 0u || r->height == 0u) return 0;
  return x >= r->x && y >= r->y &&
         x < r->x + (int32_t)r->width &&
         y < r->y + (int32_t)r->height;
}

void aguas_draw_glass_panel(struct gui_surface *s, const struct gui_rect *rect,
                            uint32_t radius, uint8_t alpha_override) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  const struct gui_rect *clip = comp2_render_clip();
  uint8_t alpha = alpha_override ? alpha_override : t2->glass_alpha;
  if (alpha_override > 210u) {
    alpha = t2->dark_mode ? 204u : 194u;
  }
  if (!s || !rect || rect->width == 0u || rect->height == 0u) return;
  comp2_draw_shadow(s, clip, rect, radius, 8, 16u, t2->shadow_rgb,
                    t2->dark_mode ? 86u : 46u);
  if (!t2->reduce_transparency && !t2->max_performance) {
    uint32_t blur_r = radius > 12u ? 12u : radius;
    comp2_backdrop_blur_region(s, clip, rect, blur_r, t2->glass_tint, alpha,
                               0u, 0u, radius);
    comp2_draw_glass_rim(s, clip, rect, radius,
                         t2->dark_mode ? 0x006CE0DCu : 0x00F2FCFCu,
                         t2->dark_mode ? 155u : 205u,
                         t2->dark_mode ? 54u : 132u);
  } else {
    comp2_fill_rounded_rect(s, clip, rect, radius, t2->panel_bg, 255u);
    comp2_stroke_rounded_rect(s, clip, rect, radius, 1u, t2->border_subtle,
                              220u);
  }
}

const struct aguas_app_entry *aguas_shell_apps(uint32_t *out_count) {
  if (out_count) *out_count = CAPY_PLAQUE_COUNT;
  return k_aguas_apps;
}

static int window_matches_plaque(const struct gui_window *win, uint8_t plaque_id) {
  if (!win || !win->id || !win->decorated) return 0;
  if (plaque_id == CAPY_PLAQUE_BROWSER && win->gfx_owner_pid != 0u) return 1;
  if (plaque_id < CAPY_PLAQUE_COUNT &&
      kstreq(win->title, k_aguas_apps[plaque_id].window_title)) {
    return 1;
  }
  return 0;
}

struct gui_window *aguas_shell_find_app_window(uint8_t plaque_id) {
  uint32_t max_w = compositor_max_windows();
  struct gui_window *best = NULL;
  for (uint32_t i = 0u; i < max_w; ++i) {
    struct gui_window *w = compositor_window_at_index(i);
    if (!window_matches_plaque(w, plaque_id)) continue;
    if (!best || w->focused || w->z_order >= best->z_order) best = w;
  }
  return best;
}

int aguas_shell_count_app_windows(uint8_t plaque_id, struct gui_window **out,
                                  int max_out) {
  uint32_t max_w = compositor_max_windows();
  int count = 0;
  for (uint32_t i = 0u; i < max_w; ++i) {
    struct gui_window *w = compositor_window_at_index(i);
    if (!window_matches_plaque(w, plaque_id)) continue;
    if (out && count < max_out) out[count] = w;
    count++;
  }
  return count;
}

const char *aguas_shell_focused_app_label(void) {
  struct gui_window *focused = compositor_focused_window();
  if (!focused || !focused->decorated) return "CapyOS";
  if (focused->gfx_owner_pid != 0u) return "Navegador";
  for (uint32_t i = 0u; i < CAPY_PLAQUE_COUNT; ++i) {
    if (kstreq(focused->title, k_aguas_apps[i].window_title)) {
      return k_aguas_apps[i].label;
    }
  }
  return focused->title[0] ? focused->title : "CapyOS";
}

void aguas_shell_launch_app_by_plaque(uint8_t plaque_id) {
  switch (plaque_id) {
  case CAPY_PLAQUE_FILES:
    file_manager_open();
    break;
  case CAPY_PLAQUE_BROWSER:
    (void)kernel_desktop_open_browser_graphical(desktop_pump_foreground_cursor);
    break;
  case CAPY_PLAQUE_EDITOR:
    text_editor_open(NULL);
    break;
  case CAPY_PLAQUE_CAPYAI:
    (void)desktop_launch_capyai();
    break;
  case CAPY_PLAQUE_MEDIA:
    media_player_open();
    break;
  case CAPY_PLAQUE_TERMINAL:
    if (g_aguas.ds) desktop_open_terminal(g_aguas.ds);
    break;
  case CAPY_PLAQUE_SOFTWARE:
    software_center_open();
    break;
  case CAPY_PLAQUE_TASKS:
    task_manager_open();
    break;
  case CAPY_PLAQUE_SETTINGS:
    settings_open();
    break;
  case CAPY_PLAQUE_CALCULATOR:
    calculator_open();
    break;
  default:
    break;
  }
  {
    struct gui_window *w = aguas_shell_find_app_window(plaque_id);
    if (w && g_aguas.ds) {
      w->app_plaque_id = plaque_id;
      taskbar_add_window(&g_aguas.ds->taskbar, w->id, k_aguas_apps[plaque_id].label);
      taskbar_set_focused(&g_aguas.ds->taskbar, w->id);
    }
  }
  compositor_invalidate_all();
}

void aguas_shell_trigger_logout(void) {
  (void)desktop_request_logout();
}

void aguas_shell_trigger_reboot(void) {
  (void)desktop_request_reboot();
}

void aguas_shell_trigger_shutdown(void) {
  (void)desktop_request_shutdown();
}

static void aguas_invalidate_overlay_kind(enum aguas_overlay_kind kind) {
  uint32_t sw = g_aguas.ds ? g_aguas.ds->screen_w : 1280u;
  uint32_t sh = g_aguas.ds ? g_aguas.ds->screen_h : 800u;
  struct gui_rect r;
  if (kind == AGUAS_OV_NONE) return;
  if (kind == AGUAS_OV_CONTROL_CENTER) {
    r = (struct gui_rect){(int32_t)sw > 420 ? (int32_t)sw - 420 : 0, 0,
                          420u, 520u};
    compositor_invalidate_desktop_rect(&r);
    return;
  }
  if (kind == AGUAS_OV_CAPY_SEARCH) {
    int32_t sx = ((int32_t)sw - 640) / 2 - 28;
    if (sx < 0) sx = 0;
    r = (struct gui_rect){sx, 0, 696u, 560u};
    compositor_invalidate_desktop_rect(&r);
    return;
  }
  if (kind == AGUAS_OV_CAPY_MENU || kind == AGUAS_OV_MENUBAR_DROP) {
    uint32_t iw = sw < 700u ? sw : 700u;
    uint32_t ih = sh < 460u ? sh : 460u;
    r = (struct gui_rect){0, 0, iw, ih};
    compositor_invalidate_desktop_rect(&r);
    return;
  }
  if (kind == AGUAS_OV_DOCK_CONTEXT) {
    r = (struct gui_rect){0, (int32_t)sh > 340 ? (int32_t)sh - 340 : 0,
                          sw, 340u};
    compositor_invalidate_desktop_rect(&r);
    return;
  }
  compositor_invalidate_all();
}

void aguas_shell_close_overlays(void) {
  enum aguas_overlay_kind prev = g_aguas.overlay;
  int had_preview = g_aguas.dock_preview_open;
  int had_mb = (g_aguas.active_menubar_menu >= 0);
  g_aguas.overlay = AGUAS_OV_NONE;
  g_aguas.active_menubar_menu = -1;
  g_aguas.aplicativos_open = 0;
  g_aguas.hover_menu_row = -1;
  g_aguas.hover_app_grid_idx = -1;
  g_aguas.aplicativos_leave_us = 0u;
  g_aguas.power_menu_open = 0;
  g_aguas.power_menu_pinned = 0;
  g_aguas.hover_power_row = -1;
  g_aguas.power_menu_leave_us = 0u;
  g_aguas.dock_preview_open = 0;
  g_aguas.dock_preview_idx = -1;
  g_aguas.dock_context_idx = -1;
  g_aguas.cc_power_open = 0;
  g_aguas.cc_drag_slider = 0;
  comp2_set_suppress_windows(0);
  if (had_preview) {
    compositor_invalidate_all();
  } else if (prev != AGUAS_OV_NONE) {
    aguas_invalidate_overlay_kind(prev);
  } else if (had_mb) {
    aguas_invalidate_overlay_kind(AGUAS_OV_MENUBAR_DROP);
  }
}

void aguas_shell_open_overlay(enum aguas_overlay_kind kind) {
  if (kind == AGUAS_OV_NONE) {
    aguas_shell_close_overlays();
    return;
  }
  if (g_aguas.overlay == kind && kind != AGUAS_OV_MENUBAR_DROP &&
      kind != AGUAS_OV_DOCK_CONTEXT) {
    aguas_shell_close_overlays();
    return;
  }
  enum aguas_overlay_kind prev = g_aguas.overlay;
  int had_preview = g_aguas.dock_preview_open;
  g_aguas.dock_preview_open = 0;
  g_aguas.dock_preview_idx = -1;
  g_aguas.aplicativos_open = 0;
  g_aguas.hover_menu_row = -1;
  g_aguas.hover_app_grid_idx = -1;
  g_aguas.aplicativos_leave_us = 0u;
  g_aguas.power_menu_open = 0;
  g_aguas.power_menu_pinned = 0;
  g_aguas.hover_power_row = -1;
  g_aguas.power_menu_leave_us = 0u;
  g_aguas.cc_power_open = 0;
  if (kind != AGUAS_OV_MENUBAR_DROP) g_aguas.active_menubar_menu = -1;
  g_aguas.overlay = kind;
  comp2_set_suppress_windows(kind == AGUAS_OV_WORKSPACES ? 1 : 0);
  if (kind == AGUAS_OV_CAPY_SEARCH) {
    aguas_capy_search_open();
  }
  if (had_preview || prev == AGUAS_OV_WORKSPACES ||
      kind == AGUAS_OV_WORKSPACES || kind == AGUAS_OV_LOCK_SCREEN ||
      kind == AGUAS_OV_ABOUT) {
    compositor_invalidate_all();
  } else {
    aguas_invalidate_overlay_kind(prev);
    aguas_invalidate_overlay_kind(kind);
  }
}

static uint8_t wallpaper_id_from_name(const char *name, const char *theme) {
  if (name && name[0] == '/') {
    if (comp2_wallpaper_set_custom_file(name) == 0) return CAPY_WALLPAPER_CUSTOM;
    return CAPY_WALLPAPER_IGARAPE;
  }
  if (name && kstreq(name, "vazante")) return CAPY_WALLPAPER_VAZANTE;
  if (name && kstreq(name, "buriti")) return CAPY_WALLPAPER_BURITI;
  if (name && kstreq(name, "igarape")) return CAPY_WALLPAPER_IGARAPE;
  if (theme && kstreq(theme, "aguas-escuro")) return CAPY_WALLPAPER_VAZANTE;
  if (theme && kstreq(theme, "aguas-buriti")) return CAPY_WALLPAPER_BURITI;
  return CAPY_WALLPAPER_IGARAPE;
}

void aguas_shell_sync_settings(struct desktop_session *ds) {
  const struct system_settings *s = ds ? ds->settings : NULL;
  if (!s) return;
  uint8_t wp_id = wallpaper_id_from_name(s->wallpaper, s->theme);
  uint8_t br = s->brightness_pct >= 25u && s->brightness_pct <= 100u
                   ? s->brightness_pct
                   : 100u;
  uint8_t dm = s->dark_mode ? 1u : 0u;
  uint8_t dmag = s->dock_magnification ? 1u : 0u;
  if (g_aguas.settings_synced &&
      kstreq(g_aguas.last_wallpaper, s->wallpaper) &&
      g_aguas.last_accent == s->accent_color &&
      g_aguas.last_rt == s->reduce_transparency &&
      g_aguas.last_rm == s->reduce_motion &&
      g_aguas.last_mp == s->max_performance &&
      g_aguas.last_sm == s->shell_mode &&
      g_aguas.last_br == br &&
      g_aguas.last_dark_mode == dm &&
      g_aguas.last_dock_mag == dmag) {
    return;
  }
  g_aguas.settings_synced = 1u;
  kstrcpy(g_aguas.last_wallpaper, sizeof(g_aguas.last_wallpaper), s->wallpaper);
  g_aguas.last_accent = s->accent_color;
  g_aguas.last_rt = s->reduce_transparency;
  g_aguas.last_rm = s->reduce_motion;
  g_aguas.last_mp = s->max_performance;
  g_aguas.last_sm = s->shell_mode;
  g_aguas.last_br = br;
  g_aguas.last_dark_mode = dm;
  g_aguas.last_dock_mag = dmag;

  comp2_set_dark_mode(dm);
  comp2_set_dock_magnification(dmag);
  comp2_set_visual_prefs(s->accent_color, wp_id, s->reduce_transparency,
                         s->reduce_motion, s->max_performance, s->shell_mode,
                         br);
  if (ds->taskbar.window) {
    if (comp2_theme()->shell_mode == CAPY_SHELL_CLASSIC) {
      compositor_show_window(ds->taskbar.window->id);
    } else {
      compositor_hide_window(ds->taskbar.window->id);
    }
  }
  compositor_invalidate_all();
}

void aguas_shell_init(struct desktop_session *ds) {
  kmemzero(&g_aguas, sizeof(g_aguas));
  g_aguas.ds = ds;
  g_aguas.active_menubar_menu = -1;
  g_aguas.hover_menubar_item = -1;
  g_aguas.hover_menu_row = -1;
  g_aguas.hover_app_grid_idx = -1;
  g_aguas.hover_power_row = -1;
  g_aguas.dock_hover_idx = -1;
  g_aguas.dock_hover_slot = -1;
  g_aguas.dock_press_plaque = -1;
  g_aguas.dock_preview_idx = -1;
  g_aguas.dock_preview_hover_card = -1;
  g_aguas.dock_context_idx = -1;
  g_aguas.hover_dock_ctx_row = -1;
  g_aguas.cc_hover_id = -1;
  g_aguas.ws_count = 2;
  g_aguas.ws_hover_idx = -1;
  g_aguas.ws_hover_pill = -1;
  if (ds && ds->taskbar.window && comp2_theme()->shell_mode == CAPY_SHELL_AGUAS) {
    compositor_hide_window(ds->taskbar.window->id);
  }
  aguas_shell_sync_settings(ds);
  compositor_set_shell_overlay_callback(aguas_shell_paint_overlay);
}

void aguas_shell_shutdown(struct desktop_session *ds) {
  (void)ds;
  compositor_set_shell_overlay_callback(NULL);
  kmemzero(&g_aguas, sizeof(g_aguas));
}

void aguas_shell_tick(struct desktop_session *ds) {
  uint64_t now_us;
  if (!ds || comp2_theme()->shell_mode != CAPY_SHELL_AGUAS) return;
  aguas_shell_sync_settings(ds);
  now_us = x64_timebase_now_us();

  /* Refresh ACPI battery presence infrequently so menu bar stays minimal. */
  if (now_us >= g_aguas.next_hw_poll_tick) {
    struct acpi_power_telemetry power;
    g_aguas.next_hw_poll_tick = now_us + 2000000ULL;
    g_aguas.has_battery = 0u;
    if (acpi_power_telemetry_snapshot(&power) == 0 && power.battery_count > 0u &&
        power.batteries[0].present) {
      g_aguas.has_battery = 1u;
      g_aguas.battery_pct = power.batteries[0].percent;
      g_aguas.battery_charging =
          (power.batteries[0].state & ACPI_BAT_STATE_CHARGING) ? 1u : 0u;
    }
  }

  /* Close Aplicativos cascading grid if cursor left outside corridor for 260 ms. */
  if (g_aguas.overlay == AGUAS_OV_CAPY_MENU && g_aguas.aplicativos_open &&
      g_aguas.aplicativos_leave_us != 0u &&
      now_us - g_aguas.aplicativos_leave_us >= 260000ULL) {
    g_aguas.aplicativos_open = 0;
    g_aguas.aplicativos_leave_us = 0u;
    compositor_invalidate_all();
  }

  /* Close hover-opened (unpinned) Power popover if cursor left corridor for 260 ms. */
  if (g_aguas.overlay == AGUAS_OV_CAPY_MENU && g_aguas.power_menu_open &&
      !g_aguas.power_menu_pinned && g_aguas.power_menu_leave_us != 0u &&
      now_us - g_aguas.power_menu_leave_us >= 260000ULL) {
    g_aguas.power_menu_open = 0;
    g_aguas.hover_power_row = -1;
    g_aguas.power_menu_leave_us = 0u;
    compositor_invalidate_all();
  }

  /* Open Dock preview popover after 320 ms dwell on an open app icon. */
  if (g_aguas.overlay == AGUAS_OV_NONE && g_aguas.dock_hover_idx >= 0 &&
      !g_aguas.dock_preview_open && g_aguas.dock_hover_since_us != 0u &&
      now_us - g_aguas.dock_hover_since_us >= 320000ULL) {
    if (aguas_shell_count_app_windows((uint8_t)g_aguas.dock_hover_idx, NULL, 1) >
        0) {
      g_aguas.dock_preview_open = 1;
      g_aguas.dock_preview_idx = g_aguas.dock_hover_idx;
      compositor_invalidate_all();
    }
  }
}

int aguas_shell_is_overlay_active(void) {
  if (comp2_theme()->shell_mode != CAPY_SHELL_AGUAS) return 0;
  return g_aguas.overlay != AGUAS_OV_NONE || g_aguas.dock_preview_open;
}

static void paint_about_modal(struct gui_surface *s) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  int32_t mw = 360;
  int32_t mh = 228;
  struct gui_rect r = {(int32_t)(s->width - (uint32_t)mw) / 2,
                       (int32_t)(s->height - (uint32_t)mh) / 2,
                       (uint32_t)mw, (uint32_t)mh};
  struct gui_rect close_r = {r.x + mw - 108, r.y + mh - 46, 90, 30};
  aguas_draw_glass_panel(s, &r, 20u, 240u);
  comp2_draw_app_plaque(s, NULL, r.x + 22, r.y + 22, 48u, CAPY_PLAQUE_SETTINGS,
                        255u);
  comp2_draw_icon(s, NULL, r.x + 34, r.y + 34, 24u, CAPY_ICON_CAPYBARA,
                  0x00FFFFFFu, 255u);
  comp2_draw_text(s, NULL, r.x + 84, r.y + 24, CAPY_FONT_TITLE, "CapyOS",
                  t2->text_primary, 255u);
  comp2_draw_text(s, NULL, r.x + 84, r.y + 52, CAPY_FONT_BODY,
                  "Vers\xc3\xa3" "o " CAPYOS_VERSION_FULL " (alpha) \xc2\xb7 CapyDisplay alpha",
                  t2->text_secondary, 255u);
  comp2_draw_text(s, NULL, r.x + 22, r.y + 92, CAPY_FONT_BODY,
                  "Tema: \xc3\x81guas do Brasil (100% nativo)", t2->text_primary,
                  255u);
  comp2_draw_text(s, NULL, r.x + 22, r.y + 116, CAPY_FONT_CAPTION,
                  "\xc3\x8d" "cones CC0 (Line 01 & Kenney) \xc2\xb7 Noto Sans (SIL OFL)",
                  t2->text_secondary, 255u);
  comp2_draw_text(s, NULL, r.x + 22, r.y + 138, CAPY_FONT_CAPTION,
                  "Atalhos: Super \xc2\xb7 Alt+Espa\xc3\xa7" "o \xc2\xb7 Super+Tab \xc2\xb7 Ctrl+Alt+Esc",
                  t2->text_secondary, 255u);
  comp2_fill_rounded_rect(s, NULL, &close_r, 10u, t2->accent, 255u);
  comp2_draw_text(s, NULL, close_r.x + 22, close_r.y + 7, CAPY_FONT_BODY,
                  "Fechar", 0x00FFFFFFu, 255u);
}

static void paint_lock_screen(struct gui_surface *s) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  struct gui_rect full = {0, 0, s->width, s->height};
  int32_t bw = 260;
  struct gui_rect card = {(int32_t)(s->width - (uint32_t)bw) / 2,
                          (int32_t)s->height / 2 - 76, (uint32_t)bw, 152u};
  struct gui_rect btn = {card.x + 40, card.y + 96, 180u, 36u};
  comp2_backdrop_blur_region(s, NULL, &full, 12u, t2->desktop_scrim, 180u,
                             0u, 0u, 0u);
  aguas_draw_glass_panel(s, &card, 22u, 236u);
  comp2_draw_icon(s, NULL, card.x + bw / 2 - 12, card.y + 20, 24u,
                  CAPY_ICON_LOCK, t2->accent, 255u);
  comp2_draw_text(s, NULL, card.x + 68, card.y + 56, CAPY_FONT_HEADING,
                  "Sess\xc3\xa3" "o bloqueada", t2->text_primary, 255u);
  comp2_fill_rounded_rect(s, NULL, &btn, 12u, t2->accent, 255u);
  comp2_draw_text(s, NULL, btn.x + 44, btn.y + 9, CAPY_FONT_HEADING,
                  "Desbloquear", 0x00FFFFFFu, 255u);
}

void aguas_shell_paint_overlay(struct gui_surface *surf) {
  const struct gui_rect *clip = comp2_render_clip();
  int draw_bar = 1;
  int draw_dock = 1;
  if (!surf || !surf->pixels || comp2_theme()->shell_mode != CAPY_SHELL_AGUAS) {
    return;
  }
  if (g_aguas.overlay == AGUAS_OV_LOCK_SCREEN) {
    paint_lock_screen(surf);
    return;
  }
  if (g_aguas.overlay == AGUAS_OV_WORKSPACES) {
    aguas_menubar_paint(surf);
    aguas_workspaces_paint(surf);
    aguas_dock_paint(surf);
    return;
  }

  if (clip && !g_aguas.dock_preview_open) {
    struct gui_rect dr;
    aguas_dock_bounds(&dr);
    if (clip->y >= AGUAS_MENUBAR_H) draw_bar = 0;
    if (clip->x >= dr.x + (int32_t)dr.width + 48 ||
        clip->x + (int32_t)clip->width <= dr.x - 48 ||
        clip->y >= dr.y + (int32_t)dr.height + 24 ||
        clip->y + (int32_t)clip->height <= dr.y - 68) {
      draw_dock = 0;
    }
  }
  if (draw_bar) aguas_menubar_paint(surf);
  if (draw_dock) aguas_dock_paint(surf);

  if (g_aguas.dock_preview_open && g_aguas.overlay == AGUAS_OV_NONE) {
    aguas_dock_preview_paint(surf);
  }
  if (g_aguas.overlay == AGUAS_OV_CAPY_MENU ||
      g_aguas.overlay == AGUAS_OV_MENUBAR_DROP) {
    aguas_capy_menu_paint(surf);
  } else if (g_aguas.overlay == AGUAS_OV_CONTROL_CENTER) {
    aguas_control_center_paint(surf);
  } else if (g_aguas.overlay == AGUAS_OV_CAPY_SEARCH) {
    aguas_capy_search_paint(surf);
  } else if (g_aguas.overlay == AGUAS_OV_DOCK_CONTEXT) {
    aguas_dock_context_paint(surf);
  } else if (g_aguas.overlay == AGUAS_OV_ABOUT) {
    paint_about_modal(surf);
  }
  if (g_aguas.overlay == AGUAS_OV_NONE) file_drag_paint(surf, clip);
}

int aguas_shell_handle_mouse_move(struct desktop_session *ds, int32_t x,
                                  int32_t y, uint8_t buttons) {
  if (!ds || comp2_theme()->shell_mode != CAPY_SHELL_AGUAS) return 0;
  g_aguas.last_mouse_x = x;
  g_aguas.last_mouse_y = y;

  if (g_aguas.overlay == AGUAS_OV_CONTROL_CENTER) {
    if (aguas_control_center_handle_mouse_move(x, y, buttons)) return 1;
  } else if (g_aguas.overlay == AGUAS_OV_CAPY_MENU ||
             g_aguas.overlay == AGUAS_OV_MENUBAR_DROP) {
    (void)aguas_menubar_handle_mouse_move(x, y);
    if (aguas_capy_menu_handle_mouse_move(x, y)) return 1;
  } else if (g_aguas.overlay == AGUAS_OV_CAPY_SEARCH) {
    if (aguas_capy_search_handle_mouse_move(x, y)) return 1;
  } else if (g_aguas.overlay == AGUAS_OV_WORKSPACES) {
    if (aguas_workspaces_handle_mouse_move(x, y)) return 1;
  } else if (g_aguas.overlay == AGUAS_OV_DOCK_CONTEXT) {
    if (aguas_dock_context_handle_mouse_move(x, y)) return 1;
  }

  (void)aguas_menubar_handle_mouse_move(x, y);
  if (g_aguas.dock_preview_open) {
    if (aguas_dock_preview_handle_mouse_move(x, y)) return 1;
  }
  (void)aguas_dock_handle_mouse_move(x, y);
  return aguas_shell_is_overlay_active();
}

int aguas_shell_handle_mouse_down(struct desktop_session *ds, int32_t x,
                                  int32_t y, uint8_t buttons) {
  if (!ds || !(buttons & 1u) || comp2_theme()->shell_mode != CAPY_SHELL_AGUAS) {
    return 0;
  }
  if (g_aguas.overlay == AGUAS_OV_LOCK_SCREEN) {
    int32_t bw = 260;
    struct gui_rect btn = {(int32_t)(ds->screen_w - (uint32_t)bw) / 2 + 40,
                           (int32_t)ds->screen_h / 2 - 76 + 96, 180u, 36u};
    if (aguas_pt_in_rect(x, y, &btn)) aguas_shell_close_overlays();
    return 1;
  }
  if (g_aguas.overlay == AGUAS_OV_ABOUT) {
    aguas_shell_close_overlays();
    return 1;
  }
  if (g_aguas.overlay == AGUAS_OV_CAPY_SEARCH) {
    if (aguas_capy_search_handle_mouse_down(x, y)) return 1;
    aguas_shell_close_overlays();
    return 1;
  }
  if (g_aguas.overlay == AGUAS_OV_CONTROL_CENTER) {
    if (aguas_control_center_handle_mouse_down(x, y)) return 1;
    if (aguas_menubar_handle_mouse_down(x, y)) return 1;
    aguas_shell_close_overlays();
    return 1;
  }
  if (g_aguas.overlay == AGUAS_OV_WORKSPACES) {
    if (aguas_workspaces_handle_mouse_down(x, y)) return 1;
    if (aguas_dock_handle_mouse_down(x, y)) return 1;
    if (aguas_menubar_handle_mouse_down(x, y)) return 1;
    aguas_shell_close_overlays();
    return 1;
  }
  if (g_aguas.overlay == AGUAS_OV_DOCK_CONTEXT) {
    if (aguas_dock_context_handle_mouse_down(x, y)) return 1;
    aguas_shell_close_overlays();
    return 1;
  }
  if (g_aguas.overlay == AGUAS_OV_CAPY_MENU ||
      g_aguas.overlay == AGUAS_OV_MENUBAR_DROP) {
    if (aguas_capy_menu_handle_mouse_down(x, y)) return 1;
    if (aguas_menubar_handle_mouse_down(x, y)) return 1;
    aguas_shell_close_overlays();
    return 1;
  }
  if (g_aguas.dock_preview_open) {
    if (aguas_dock_preview_handle_mouse_down(x, y)) return 1;
  }
  if (aguas_menubar_handle_mouse_down(x, y)) return 1;
  if (aguas_dock_handle_mouse_down(x, y)) return 1;
  return 0;
}

int aguas_shell_handle_mouse_up(struct desktop_session *ds, int32_t x,
                                int32_t y) {
  (void)x;
  (void)y;
  if (!ds || comp2_theme()->shell_mode != CAPY_SHELL_AGUAS) return 0;
  if (g_aguas.dock_press_plaque >= 0) {
    g_aguas.dock_press_plaque = -1;
    compositor_invalidate_all();
  }
  aguas_control_center_handle_mouse_up();
  return aguas_shell_is_overlay_active();
}

int aguas_shell_handle_right_click(struct desktop_session *ds, int32_t x,
                                   int32_t y) {
  if (!ds || comp2_theme()->shell_mode != CAPY_SHELL_AGUAS) return 0;
  if (y < AGUAS_MENUBAR_H) return 1;
  if (g_aguas.overlay == AGUAS_OV_CAPY_MENU &&
      aguas_capy_menu_handle_right_click(x, y)) {
    return 1;
  }
  if (aguas_dock_handle_right_click(x, y)) return 1;
  if (g_aguas.overlay != AGUAS_OV_NONE) {
    aguas_shell_close_overlays();
    return 1;
  }
  return 0;
}

int aguas_shell_handle_scroll(struct desktop_session *ds, int32_t x, int32_t y,
                              int32_t dz) {
  (void)x;
  (void)y;
  (void)dz;
  if (!ds || comp2_theme()->shell_mode != CAPY_SHELL_AGUAS) return 0;
  return aguas_shell_is_overlay_active();
}

void desktop_close_window(struct desktop_session *ds, struct gui_window *win) {
  uint32_t id = win->id;
  int restore_focus = win->focused && comp2_theme()->shell_mode == CAPY_SHELL_AGUAS;
  if (ds) taskbar_remove_window(&ds->taskbar, id);
  compositor_destroy_window(id);

  /* Respect focus assigned by an app's close callback. */
  if (!restore_focus || compositor_focused_window()) return;
  struct gui_window *top = NULL;
  for (uint32_t i = 0; i < compositor_max_windows(); ++i) {
    struct gui_window *w = compositor_window_at_index(i);
    if (!w || !w->id || !w->decorated || !w->visible || w->minimized) continue;
    if (!top || w->z_order > top->z_order) top = w;
  }
  if (top) {
    compositor_focus_window(top->id);
    if (ds) taskbar_set_focused(&ds->taskbar, top->id);
  }
}

int aguas_shell_handle_key(struct desktop_session *ds, uint32_t keycode,
                           char ch) {
  if (!ds || comp2_theme()->shell_mode != CAPY_SHELL_AGUAS) return 0;
  if (g_aguas.overlay == AGUAS_OV_LOCK_SCREEN) {
    if (ch == '\n' || keycode == '\n') aguas_shell_close_overlays();
    return 1;
  }
  if (keycode == KEY_SUPER) {
    if (inline_prompt_is_open()) return 1;
    if (context_menu_is_open()) context_menu_close();
    aguas_shell_open_overlay(AGUAS_OV_CAPY_MENU);
    return 1;
  }
  if (keycode == KEY_SEARCH) {
    if (inline_prompt_is_open()) return 1;
    if (context_menu_is_open()) context_menu_close();
    aguas_shell_open_overlay(AGUAS_OV_CAPY_SEARCH);
    return 1;
  }
  if (keycode == KEY_WORKSPACES) {
    if (inline_prompt_is_open()) return 1;
    if (context_menu_is_open()) context_menu_close();
    aguas_shell_open_overlay(AGUAS_OV_WORKSPACES);
    return 1;
  }
  if (keycode == KEY_ALT_TAB) {
    if (inline_prompt_is_open()) return 1;
    if (context_menu_is_open()) context_menu_close();
    if (g_aguas.overlay == AGUAS_OV_CAPY_MENU) aguas_shell_close_overlays();
    {
      uint32_t max_w = compositor_max_windows();
      struct gui_window *focused = compositor_focused_window();
      int found_cur = (focused == NULL);
      struct gui_window *first = NULL;
      struct gui_window *next = NULL;
      for (uint32_t i = 0u; i < max_w; ++i) {
        struct gui_window *w = compositor_window_at_index(i);
        if (!w || !w->id || !w->decorated || !w->visible || w->minimized) {
          continue;
        }
        if (!first) first = w;
        if (found_cur) {
          next = w;
          break;
        }
        if (w == focused) found_cur = 1;
      }
      if (!next) next = first;
      if (next) {
        compositor_focus_window(next->id);
        if (ds) taskbar_set_focused(&ds->taskbar, next->id);
        compositor_invalidate_all();
      }
    }
    return 1;
  }
  if (keycode == KEY_CLOSE_WIN) {
    if (inline_prompt_is_open()) {
      inline_prompt_close();
      compositor_invalidate_all();
      return 1;
    }
    if (context_menu_is_open()) {
      context_menu_close();
      compositor_invalidate_all();
      return 1;
    }
    if (aguas_shell_is_overlay_active()) {
      aguas_shell_close_overlays();
      return 1;
    }
    {
      struct gui_window *focused = compositor_focused_window();
      if (focused && focused->decorated) {
        desktop_close_window(ds, focused);
        compositor_invalidate_all();
      }
    }
    return 1;
  }
  if (keycode == 0x1Bu || ch == 0x1B) {
    if (aguas_shell_is_overlay_active()) {
      aguas_shell_close_overlays();
      return 1;
    }
    return 0;
  }
  if (g_aguas.overlay == AGUAS_OV_CAPY_SEARCH) {
    return aguas_capy_search_handle_key(keycode, ch);
  }
  if (g_aguas.overlay == AGUAS_OV_CAPY_MENU) {
    return aguas_capy_menu_handle_key(keycode);
  }
  if (g_aguas.overlay == AGUAS_OV_WORKSPACES) {
    return aguas_workspaces_handle_key(keycode);
  }
  if (g_aguas.overlay == AGUAS_OV_ABOUT && (ch == '\n' || keycode == '\n')) {
    aguas_shell_close_overlays();
    return 1;
  }
  return 0;
}

enum comp_cursor_kind aguas_shell_cursor_hint(struct desktop_session *ds,
                                              int32_t x, int32_t y) {
  struct gui_rect dock_r;
  if (!ds || comp2_theme()->shell_mode != CAPY_SHELL_AGUAS) {
    return COMP_CURSOR_ARROW;
  }
  if (g_aguas.overlay == AGUAS_OV_CAPY_SEARCH) {
    int32_t sw = ds->screen_w > 680u ? 640 : (int32_t)ds->screen_w - 40;
    int32_t sx = ((int32_t)ds->screen_w - sw) / 2;
    if (x >= sx && x < sx + sw && y >= 108 && y < 164) return COMP_CURSOR_TEXT;
    return COMP_CURSOR_HAND;
  }
  if (y < AGUAS_MENUBAR_H) return COMP_CURSOR_HAND;
  aguas_dock_bounds(&dock_r);
  if (aguas_pt_in_rect(x, y, &dock_r)) return COMP_CURSOR_HAND;
  if (g_aguas.overlay != AGUAS_OV_NONE) return COMP_CURSOR_HAND;
  return COMP_CURSOR_ARROW;
}
