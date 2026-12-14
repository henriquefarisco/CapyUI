#include "internal/aguas_shell.h"

#include "arch/x86_64/timebase.h"
#include "audio/audio_service.h"
#include "core/system_init.h"
#include "drivers/rtc/rtc.h"
#include "gui/taskbar.h"
#include "net/stack.h"
#include "util/kstring.h"

#include <stddef.h>

extern struct system_settings g_shell_settings;

static const char *const k_menubar_labels[5] = {
    "Arquivo", "Editar", "Exibir", "Janela", "Ajuda"};

static int32_t menubar_item_x(int idx, int32_t *out_w) {
  const char *app = aguas_shell_focused_app_label();
  int32_t x = 44 + (int32_t)comp2_measure_text(CAPY_FONT_HEADING, app) + 20;
  for (int i = 0; i < 5; ++i) {
    int32_t iw = (int32_t)comp2_measure_text(CAPY_FONT_BODY, k_menubar_labels[i]) + 16;
    if (i == idx) {
      if (out_w) *out_w = iw;
      return x;
    }
    x += iw + 2;
  }
  if (out_w) *out_w = 0;
  return x;
}

static void format_date_clock(char *out, size_t cap) {
  static const char *const months[12] = {
      "jan", "fev", "mar", "abr", "mai", "jun",
      "jul", "ago", "set", "out", "nov", "dez"};
  static char g_clock_cache[32];
  static uint64_t g_clock_cache_us = 0u;
  struct rtc_time rtc;
  char tbuf[16];
  size_t p = 0u;
  uint64_t now_us;
  if (!out || cap == 0u) return;
  now_us = x64_timebase_now_us();
  if (g_clock_cache[0] && now_us - g_clock_cache_us < 1000000ULL) {
    kstrcpy(out, cap, g_clock_cache);
    return;
  }
  out[0] = '\0';
  if (rtc_try_read(&rtc)) {
    rtc_format_time(&rtc, tbuf, sizeof(tbuf));
    if (rtc.day >= 1u && rtc.day <= 31u && rtc.month >= 1u && rtc.month <= 12u) {
      const char *mon = months[rtc.month - 1u];
      if (rtc.day >= 10u && p + 1u < cap) out[p++] = (char)('0' + (rtc.day / 10u));
      if (p + 1u < cap) out[p++] = (char)('0' + (rtc.day % 10u));
      if (p + 1u < cap) out[p++] = ' ';
      for (int i = 0; mon[i] && p + 1u < cap; ++i) out[p++] = mon[i];
      if (p + 1u < cap) out[p++] = ' ';
    }
    for (int i = 0; i < 5 && tbuf[i] && p + 1u < cap; ++i) out[p++] = tbuf[i];
    out[p] = '\0';
    kstrcpy(g_clock_cache, sizeof(g_clock_cache), out);
    g_clock_cache_us = now_us;
    return;
  }
  if (g_aguas.ds && g_aguas.ds->taskbar.clock_text[0]) {
    kstrcpy(out, cap, g_aguas.ds->taskbar.clock_text);
  } else {
    kstrcpy(out, cap, "12:00");
  }
  kstrcpy(g_clock_cache, sizeof(g_clock_cache), out);
  g_clock_cache_us = now_us;
}

static void menubar_right_layout(uint32_t screen_w,
                                 struct gui_rect *out_clock,
                                 struct gui_rect *out_cc,
                                 struct gui_rect *out_bat,
                                 struct gui_rect *out_vol,
                                 struct gui_rect *out_net,
                                 struct gui_rect *out_theme,
                                 struct gui_rect *out_ws,
                                 struct gui_rect *out_search) {
  char clk[32];
  format_date_clock(clk, sizeof(clk));
  int32_t clk_w = (int32_t)comp2_measure_text(CAPY_FONT_CAPTION, clk) + 16;
  int32_t x = (int32_t)screen_w - 8 - clk_w;
  if (out_clock) *out_clock = (struct gui_rect){x, 4, (uint32_t)clk_w, 24u};
  x -= 28;
  if (out_cc) *out_cc = (struct gui_rect){x, 4, 24u, 24u};
  if (g_aguas.has_battery) {
    x -= 28;
    if (out_bat) *out_bat = (struct gui_rect){x, 4, 24u, 24u};
  } else if (out_bat) {
    *out_bat = (struct gui_rect){0, 0, 0u, 0u};
  }
  x -= 26;
  if (out_vol) *out_vol = (struct gui_rect){x, 4, 24u, 24u};
  x -= 26;
  if (out_net) *out_net = (struct gui_rect){x, 4, 24u, 24u};
  x -= 26;
  if (out_theme) *out_theme = (struct gui_rect){x, 4, 24u, 24u};
  x -= 26;
  if (out_ws) *out_ws = (struct gui_rect){x, 4, 24u, 24u};
  x -= 26;
  if (out_search) *out_search = (struct gui_rect){x, 4, 24u, 24u};
}

void aguas_menubar_paint(struct gui_surface *s) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  struct gui_rect bar = {0, 0, s->width, (uint32_t)AGUAS_MENUBAR_H};
  struct gui_rect capy_pill = {8, 4, 30u, 24u};
  struct gui_rect clk_r, cc_r, bat_r, vol_r, net_r, thm_r, ws_r, srch_r;
  struct net_stack_status ns;
  struct audio_service_status audio;
  char clk[32];
  int net_ok = (net_stack_status(&ns) == 0 && ns.ready) ? 1 : 0;
  int muted = (audio_service_get_status(&audio) == 0 && audio.global_volume == 0u) ? 1 : 0;

  if (!t2->reduce_transparency && !t2->max_performance) {
    comp2_backdrop_blur_region(s, NULL, &bar, 10u, t2->glass_tint,
                               t2->dark_mode ? 186u : 168u,
                               t2->border_subtle, 130u, 0u);
  } else {
    comp2_fill_rect_alpha(s, NULL, &bar, t2->panel_bg, 255u);
    struct gui_rect sep = {0, AGUAS_MENUBAR_H - 1, s->width, 1u};
    comp2_fill_rect_alpha(s, NULL, &sep, t2->border_subtle, 210u);
  }

  /* Capybara emblem pill (left). */
  if (g_aguas.overlay == AGUAS_OV_CAPY_MENU || g_aguas.hover_menubar_item == 100) {
    comp2_fill_rounded_rect(s, NULL, &capy_pill, 7u, t2->selection_bg, 220u);
  }
  comp2_draw_icon(s, NULL, 14, 7, 18u, CAPY_ICON_CAPYBARA,
                  (g_aguas.overlay == AGUAS_OV_CAPY_MENU) ? t2->accent : t2->text_primary,
                  255u);

  /* Focused app title (bold feel). */
  {
    const char *app = aguas_shell_focused_app_label();
    uint32_t lh = comp2_text_line_height(CAPY_FONT_HEADING);
    int32_t ty = (AGUAS_MENUBAR_H - (int32_t)lh) / 2;
    comp2_draw_text(s, NULL, 44, ty, CAPY_FONT_HEADING, app, t2->text_primary,
                    255u);
  }

  /* Arquivo / Editar / Exibir / Janela / Ajuda */
  menubar_right_layout(s->width, &clk_r, &cc_r, &bat_r, &vol_r, &net_r,
                       &thm_r, &ws_r, &srch_r);
  for (int i = 0; i < 5; ++i) {
    int32_t iw = 0;
    int32_t ix = menubar_item_x(i, &iw);
    if (ix + iw + 16 >= srch_r.x) break;
    struct gui_rect ir = {ix, 4, (uint32_t)iw, 24u};
    int active = (g_aguas.overlay == AGUAS_OV_MENUBAR_DROP &&
                  g_aguas.active_menubar_menu == i);
    if (active || g_aguas.hover_menubar_item == i) {
      comp2_fill_rounded_rect(s, NULL, &ir, 7u, t2->selection_bg,
                              active ? 235u : 170u);
    }
    comp2_draw_text(s, NULL, ix + 8, 8, CAPY_FONT_BODY, k_menubar_labels[i],
                    active ? t2->accent : t2->text_primary, 255u);
  }

  /* Right utility tray glyphs + Light/Dark toggle + Control Center + Clock. */
  if (g_aguas.overlay == AGUAS_OV_CAPY_SEARCH || g_aguas.hover_menubar_item == 101) {
    comp2_fill_rounded_rect(s, NULL, &srch_r, 6u, t2->selection_bg, 200u);
  }
  comp2_draw_icon(s, NULL, srch_r.x + 4, 8, 16u, CAPY_ICON_SEARCH,
                  t2->text_primary, 240u);

  if (g_aguas.overlay == AGUAS_OV_WORKSPACES || g_aguas.hover_menubar_item == 102) {
    comp2_fill_rounded_rect(s, NULL, &ws_r, 6u, t2->selection_bg, 200u);
  }
  comp2_draw_icon(s, NULL, ws_r.x + 4, 8, 16u, CAPY_ICON_LAYERS,
                  t2->text_primary, 240u);

  if (g_aguas.hover_menubar_item == 103) {
    comp2_fill_rounded_rect(s, NULL, &thm_r, 6u, t2->selection_bg, 200u);
  }
  comp2_draw_icon(s, NULL, thm_r.x + 4, 8, 16u,
                  t2->dark_mode ? CAPY_ICON_SUN : CAPY_ICON_MOON,
                  t2->text_primary, 240u);

  if (g_aguas.hover_menubar_item == 104) {
    comp2_fill_rounded_rect(s, NULL, &net_r, 6u, t2->selection_bg, 200u);
  }
  comp2_draw_icon(s, NULL, net_r.x + 4, 8, 16u,
                  net_ok ? CAPY_ICON_WIFI : CAPY_ICON_WIFI_OFF,
                  net_ok ? t2->text_primary : t2->text_secondary, 240u);

  if (g_aguas.hover_menubar_item == 106) {
    comp2_fill_rounded_rect(s, NULL, &vol_r, 6u, t2->selection_bg, 200u);
  }
  comp2_draw_icon(s, NULL, vol_r.x + 4, 8, 16u,
                  muted ? CAPY_ICON_VOLUME_OFF : CAPY_ICON_VOLUME,
                  t2->text_primary, 240u);

  if (bat_r.width > 0u) {
    if (g_aguas.hover_menubar_item == 108) {
      comp2_fill_rounded_rect(s, NULL, &bat_r, 6u, t2->selection_bg, 200u);
    }
    comp2_draw_icon(s, NULL, bat_r.x + 4, 8, 16u,
                    g_aguas.battery_charging ? CAPY_ICON_BATTERY_CHARGING
                                             : CAPY_ICON_BATTERY,
                    t2->text_primary, 240u);
  }

  if (g_aguas.overlay == AGUAS_OV_CONTROL_CENTER || g_aguas.hover_menubar_item == 105) {
    comp2_fill_rounded_rect(s, NULL, &cc_r, 6u, t2->selection_bg, 220u);
  }
  comp2_draw_icon(s, NULL, cc_r.x + 4, 8, 16u, CAPY_ICON_SLIDERS_HORIZONTAL,
                  (g_aguas.overlay == AGUAS_OV_CONTROL_CENTER)
                      ? t2->accent
                      : t2->text_primary,
                  255u);

  if (g_aguas.hover_menubar_item == 107) {
    comp2_fill_rounded_rect(s, NULL, &clk_r, 6u, t2->selection_bg, 200u);
  }
  format_date_clock(clk, sizeof(clk));
  comp2_draw_text(s, NULL, clk_r.x + 8, 9, CAPY_FONT_CAPTION, clk,
                  t2->text_primary, 255u);
}

void aguas_menubar_dropdown_rect(struct gui_rect *out) {
  int32_t iw = 0;
  int32_t ix = 8;
  if (!out) return;
  if (g_aguas.active_menubar_menu >= 0 && g_aguas.active_menubar_menu < 5) {
    ix = menubar_item_x(g_aguas.active_menubar_menu, &iw);
  }
  out->x = ix;
  out->y = AGUAS_MENUBAR_H + 6;
  out->width = 228u;
  out->height = 128u;
}

int aguas_menubar_handle_mouse_down(int32_t x, int32_t y) {
  struct gui_rect capy_pill = {8, 4, 30u, 24u};
  struct gui_rect clk_r, cc_r, bat_r, vol_r, net_r, thm_r, ws_r, srch_r;
  uint32_t sw = g_aguas.ds ? g_aguas.ds->screen_w : 1280u;
  if (y < 0 || y >= AGUAS_MENUBAR_H) return 0;

  if (aguas_pt_in_rect(x, y, &capy_pill)) {
    aguas_shell_open_overlay(AGUAS_OV_CAPY_MENU);
    return 1;
  }

  menubar_right_layout(sw, &clk_r, &cc_r, &bat_r, &vol_r, &net_r,
                       &thm_r, &ws_r, &srch_r);
  if (aguas_pt_in_rect(x, y, &srch_r)) {
    aguas_shell_open_overlay(AGUAS_OV_CAPY_SEARCH);
    return 1;
  }
  if (aguas_pt_in_rect(x, y, &ws_r)) {
    aguas_shell_open_overlay(AGUAS_OV_WORKSPACES);
    return 1;
  }
  if (aguas_pt_in_rect(x, y, &thm_r)) {
    uint8_t next_dark = comp2_theme()->dark_mode ? 0u : 1u;
    g_shell_settings.dark_mode = next_dark;
    comp2_set_dark_mode(next_dark);
    (void)system_save_settings(&g_shell_settings);
    compositor_invalidate_all();
    return 1;
  }
  if (aguas_pt_in_rect(x, y, &cc_r) || aguas_pt_in_rect(x, y, &vol_r) ||
      aguas_pt_in_rect(x, y, &net_r) || aguas_pt_in_rect(x, y, &clk_r) ||
      (bat_r.width > 0u && aguas_pt_in_rect(x, y, &bat_r))) {
    aguas_shell_open_overlay(AGUAS_OV_CONTROL_CENTER);
    return 1;
  }

  for (int i = 0; i < 5; ++i) {
    int32_t iw = 0;
    int32_t ix = menubar_item_x(i, &iw);
    struct gui_rect ir = {ix, 4, (uint32_t)iw, 24u};
    if (aguas_pt_in_rect(x, y, &ir)) {
      if (g_aguas.overlay == AGUAS_OV_MENUBAR_DROP &&
          g_aguas.active_menubar_menu == i) {
        aguas_shell_close_overlays();
      } else {
        g_aguas.active_menubar_menu = i;
        aguas_shell_open_overlay(AGUAS_OV_MENUBAR_DROP);
      }
      return 1;
    }
  }
  return 1;
}

int aguas_menubar_handle_mouse_move(int32_t x, int32_t y) {
  int prev = g_aguas.hover_menubar_item;
  int next = -1;
  struct gui_rect capy_pill = {8, 4, 30u, 24u};
  struct gui_rect clk_r, cc_r, bat_r, vol_r, net_r, thm_r, ws_r, srch_r;
  uint32_t sw = g_aguas.ds ? g_aguas.ds->screen_w : 1280u;
  if (y >= 0 && y < AGUAS_MENUBAR_H) {
    menubar_right_layout(sw, &clk_r, &cc_r, &bat_r, &vol_r, &net_r,
                         &thm_r, &ws_r, &srch_r);
    if (aguas_pt_in_rect(x, y, &capy_pill)) next = 100;
    else if (aguas_pt_in_rect(x, y, &srch_r)) next = 101;
    else if (aguas_pt_in_rect(x, y, &ws_r)) next = 102;
    else if (aguas_pt_in_rect(x, y, &thm_r)) next = 103;
    else if (aguas_pt_in_rect(x, y, &net_r)) next = 104;
    else if (aguas_pt_in_rect(x, y, &cc_r)) next = 105;
    else if (aguas_pt_in_rect(x, y, &vol_r)) next = 106;
    else if (aguas_pt_in_rect(x, y, &clk_r)) next = 107;
    else if (bat_r.width > 0u && aguas_pt_in_rect(x, y, &bat_r)) next = 108;
    else {
      for (int i = 0; i < 5; ++i) {
        int32_t iw = 0;
        int32_t ix = menubar_item_x(i, &iw);
        struct gui_rect ir = {ix, 4, (uint32_t)iw, 24u};
        if (aguas_pt_in_rect(x, y, &ir)) {
          next = i;
          if (g_aguas.overlay == AGUAS_OV_MENUBAR_DROP &&
              g_aguas.active_menubar_menu != i) {
            g_aguas.active_menubar_menu = i;
            g_aguas.hover_menu_row = -1;
            compositor_invalidate_all();
          }
          break;
        }
      }
    }
  }
  if (next != prev) {
    g_aguas.hover_menubar_item = next;
    compositor_invalidate_all();
  }
  return next >= 0;
}
