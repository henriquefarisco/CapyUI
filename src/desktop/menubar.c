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

static int mb_starts_with(const char *s, const char *prefix) {
  if (!s || !prefix) return 0;
  while (*prefix) {
    if (*s++ != *prefix++) return 0;
  }
  return 1;
}

static void menubar_brand_pill_rect(struct gui_rect *out) {
  uint32_t tw = comp2_measure_text(CAPY_FONT_HEADING, "CapyOS");
  if (!out) return;
  out->x = 8;
  out->y = 4;
  out->width = 6u + 18u + 6u + tw + 8u;
  out->height = 24u;
}

static const char *menubar_focused_app_display(void) {
  struct gui_window *focused = compositor_focused_window();
  const char *raw;
  if (!focused || !focused->decorated) return NULL;
  if (focused->gfx_owner_pid != 0u) return "Navegador";
  raw = focused->title[0] ? focused->title : aguas_shell_focused_app_label();
  if (!raw || !raw[0] || kstreq(raw, "CapyOS")) return NULL;
  if (kstreq(raw, "File Manager") || mb_starts_with(raw, "File Manager") ||
      kstreq(raw, "Arquivos") || mb_starts_with(raw, "Gerenciador de Arquivos")) {
    return "Arquivos";
  }
  if (kstreq(raw, "CapyBrowser") || mb_starts_with(raw, "CapyBrowser") ||
      mb_starts_with(raw, "Navegador")) {
    return "Navegador";
  }
  if (kstreq(raw, "Text Editor") || mb_starts_with(raw, "Text Editor") ||
      kstreq(raw, "Editor") || mb_starts_with(raw, "Editor de Texto")) {
    return "Editor";
  }
  if (kstreq(raw, "Media Player") || mb_starts_with(raw, "Media Player") ||
      kstreq(raw, "M\xc3\xba" "sicas") || mb_starts_with(raw, "Reprodutor de M")) {
    return "M\xc3\xba" "sicas";
  }
  if (kstreq(raw, "Task Manager") || mb_starts_with(raw, "Task Manager") ||
      kstreq(raw, "Tarefas") || mb_starts_with(raw, "Gerenciador de Tarefas")) {
    return "Tarefas";
  }
  if (kstreq(raw, "Settings") || mb_starts_with(raw, "Settings") ||
      kstreq(raw, "Ajustes") || mb_starts_with(raw, "Configura")) {
    return "Ajustes";
  }
  if (kstreq(raw, "Calculator") || mb_starts_with(raw, "Calculator") ||
      kstreq(raw, "Calculadora")) {
    return "Calculadora";
  }
  if (kstreq(raw, "Software Center") || mb_starts_with(raw, "Software Center") ||
      kstreq(raw, "Programas") || mb_starts_with(raw, "Central de Programas")) {
    return "Programas";
  }
  if (kstreq(raw, "Terminal") || mb_starts_with(raw, "Terminal")) {
    return "Terminal";
  }
  if (kstreq(raw, "CapyAI") || mb_starts_with(raw, "CapyAI")) {
    return "CapyAI";
  }
  raw = aguas_shell_focused_app_label();
  if (!raw || !raw[0] || kstreq(raw, "CapyOS")) return NULL;
  return raw;
}

static int menubar_app_pill_rect(struct gui_rect *out, const char **out_label) {
  struct gui_rect brand;
  const char *app = menubar_focused_app_display();
  uint32_t tw;
  if (out_label) *out_label = app;
  if (!app || !app[0]) {
    if (out) *out = (struct gui_rect){0, 0, 0u, 0u};
    return 0;
  }
  menubar_brand_pill_rect(&brand);
  tw = comp2_measure_text(CAPY_FONT_HEADING, app);
  if (tw > 140u) tw = 140u;
  if (out) {
    out->x = brand.x + (int32_t)brand.width + 8;
    out->y = 4;
    out->width = tw + 20u;
    out->height = 24u;
  }
  return 1;
}

static int32_t menubar_item_x(int idx, int32_t *out_w) {
  struct gui_rect brand, app_r;
  int32_t x;
  menubar_brand_pill_rect(&brand);
  if (menubar_app_pill_rect(&app_r, NULL)) {
    x = app_r.x + (int32_t)app_r.width + 8;
  } else {
    x = brand.x + (int32_t)brand.width + 10;
  }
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
  x -= 30;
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

static void mb_paint_pill(struct gui_surface *s, const struct gui_rect *clip,
                          const struct gui_rect *r, int active, int hovered,
                          const struct gui_theme_v2 *t2) {
  uint32_t fill_rgb;
  uint8_t fill_a;
  uint32_t rim_rgb;
  uint8_t rim_a;
  if (!active && !hovered) return;
  if (t2->dark_mode) {
    fill_rgb = active ? 0x001D4245u : 0x00FFFFFFu;
    fill_a = active ? 228u : 30u;
    rim_rgb = active ? 0x0064F7D9u : 0x009AF2F5u;
    rim_a = active ? 135u : 68u;
  } else {
    fill_rgb = active ? 0x00B8E4C8u : t2->selection_bg;
    fill_a = active ? 225u : 168u;
    rim_rgb = active ? t2->accent : 0x00FFFFFFu;
    rim_a = active ? 120u : 135u;
  }
  if (t2->reduce_transparency || t2->max_performance) {
    fill_a = 255u;
    if (!active && t2->dark_mode) fill_rgb = 0x00233447u;
  }
  comp2_fill_rounded_rect(s, clip, r, 7u, fill_rgb, fill_a);
  comp2_stroke_rounded_rect(s, clip, r, 7u, 1u, rim_rgb, rim_a);
}

void aguas_menubar_paint(struct gui_surface *s) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  const struct gui_rect *clip = comp2_render_clip();
  struct gui_rect bar = {0, 0, s->width, (uint32_t)AGUAS_MENUBAR_H};
  struct gui_rect brand_pill, app_pill;
  struct gui_rect clk_r, cc_r, bat_r, vol_r, net_r, thm_r, ws_r, srch_r;
  struct net_stack_status ns;
  struct audio_service_status audio;
  const char *app_label = NULL;
  char clk[32];
  int has_app;
  int opaque = (t2->reduce_transparency || t2->max_performance) ? 1 : 0;
  int net_ok = (net_stack_status(&ns) == 0 && ns.ready) ? 1 : 0;
  int muted = (audio_service_get_status(&audio) == 0 && audio.global_volume == 0u) ? 1 : 0;
  uint32_t accent_fg = t2->dark_mode ? 0x0064F7D9u : t2->accent;
  int32_t ty_head = (AGUAS_MENUBAR_H - (int32_t)comp2_text_line_height(CAPY_FONT_HEADING)) / 2;
  int32_t ty_body = (AGUAS_MENUBAR_H - (int32_t)comp2_text_line_height(CAPY_FONT_BODY)) / 2;
  int32_t ty_cap = (AGUAS_MENUBAR_H - (int32_t)comp2_text_line_height(CAPY_FONT_CAPTION)) / 2;

  if (!opaque) {
    uint32_t bar_tint = t2->dark_mode
                            ? 0x00121E2Eu
                            : (t2->wallpaper_id == CAPY_WALLPAPER_BURITI
                                   ? t2->glass_tint
                                   : 0x00EEF5F1u);
    struct gui_rect top_sheen = {0, 0, s->width, 1u};
    struct gui_rect bot_depth = {0, AGUAS_MENUBAR_H - 2, s->width, 1u};
    struct gui_rect bot_rim = {0, AGUAS_MENUBAR_H - 1, s->width, 1u};
    comp2_backdrop_blur_region(s, clip, &bar, 10u, bar_tint,
                               t2->dark_mode ? 194u : 182u, 0u, 0u, 0u);
    comp2_fill_rect_alpha(s, clip, &top_sheen, 0x00FFFFFFu,
                          t2->dark_mode ? 24u : 68u);
    comp2_fill_rect_alpha(s, clip, &bot_depth,
                          t2->dark_mode ? 0x00FFFFFFu : 0x00C8DDD7u,
                          t2->dark_mode ? 28u : 56u);
    comp2_fill_rect_alpha(s, clip, &bot_rim,
                          t2->dark_mode ? 0x009AF2F5u : 0x00FFFFFFu,
                          t2->dark_mode ? 105u : 165u);
  } else {
    struct gui_rect sep = {0, AGUAS_MENUBAR_H - 1, s->width, 1u};
    comp2_fill_rect_alpha(s, clip, &bar, t2->panel_bg, 255u);
    comp2_fill_rect_alpha(s, clip, &sep, t2->border_subtle, 220u);
  }

  menubar_brand_pill_rect(&brand_pill);
  menubar_right_layout(s->width, &clk_r, &cc_r, &bat_r, &vol_r, &net_r,
                       &thm_r, &ws_r, &srch_r);

  /* Persistent brand pill: [Capybara 18px] CapyOS */
  {
    int brand_active = (g_aguas.overlay == AGUAS_OV_CAPY_MENU);
    int brand_hov = (g_aguas.hover_menubar_item == 100);
    mb_paint_pill(s, clip, &brand_pill, brand_active, brand_hov, t2);
    comp2_draw_icon(s, clip, brand_pill.x + 6, 7, 18u, CAPY_ICON_CAPYBARA,
                    brand_active ? accent_fg : t2->text_primary, 255u);
    comp2_draw_text(s, clip, brand_pill.x + 30, ty_head, CAPY_FONT_HEADING,
                    "CapyOS", brand_active ? accent_fg : t2->text_primary, 255u);
  }

  /* Soft mint rounded pill around localized focused app label. */
  has_app = menubar_app_pill_rect(&app_pill, &app_label);
  if (has_app && app_pill.x + (int32_t)app_pill.width + 10 < srch_r.x) {
    uint32_t top_c = t2->dark_mode ? 0x00224C4Fu : 0x00C6ECD4u;
    uint32_t bot_c = t2->dark_mode ? 0x001A3B3Eu : 0x00B0E0C2u;
    uint32_t rim_c = t2->dark_mode ? 0x0064F7D9u : 0x008ED2AFu;
    uint32_t txt_c = t2->dark_mode ? 0x00D8FCF3u : 0x000D2E2Cu;
    uint8_t fill_a = opaque ? 255u : (t2->dark_mode ? 228u : 220u);
    comp2_fill_rounded_rect_vgrad(s, clip, &app_pill, 8u, top_c, bot_c, fill_a);
    comp2_draw_glass_rim(s, clip, &app_pill, 8u, rim_c,
                         t2->dark_mode ? 120u : 138u,
                         opaque ? 0u : (t2->dark_mode ? 38u : 88u));
    comp2_draw_text_ellipsized(s, clip, app_pill.x + 10, ty_head,
                               app_pill.width - 20u, CAPY_FONT_HEADING,
                               app_label, txt_c, 255u);
  }

  /* Arquivo / Editar / Exibir / Janela / Ajuda */
  for (int i = 0; i < 5; ++i) {
    int32_t iw = 0;
    int32_t ix = menubar_item_x(i, &iw);
    if (ix + iw + 12 >= srch_r.x) break;
    struct gui_rect ir = {ix, 4, (uint32_t)iw, 24u};
    int active = (g_aguas.overlay == AGUAS_OV_MENUBAR_DROP &&
                  g_aguas.active_menubar_menu == i);
    int hovered = (g_aguas.hover_menubar_item == i);
    mb_paint_pill(s, clip, &ir, active, hovered, t2);
    comp2_draw_text(s, clip, ix + 8, ty_body, CAPY_FONT_BODY,
                    k_menubar_labels[i], active ? accent_fg : t2->text_primary,
                    255u);
  }

  /* Right utility tray glyphs + Light/Dark toggle + Control Center + Clock. */
  {
    int srch_act = (g_aguas.overlay == AGUAS_OV_CAPY_SEARCH);
    mb_paint_pill(s, clip, &srch_r, srch_act,
                  g_aguas.hover_menubar_item == 101, t2);
    comp2_draw_icon(s, clip, srch_r.x + 4, 8, 16u, CAPY_ICON_SEARCH,
                    srch_act ? accent_fg : t2->text_primary, 245u);
  }
  {
    int ws_act = (g_aguas.overlay == AGUAS_OV_WORKSPACES);
    mb_paint_pill(s, clip, &ws_r, ws_act,
                  g_aguas.hover_menubar_item == 102, t2);
    comp2_draw_icon(s, clip, ws_r.x + 4, 8, 16u, CAPY_ICON_LAYERS,
                    ws_act ? accent_fg : t2->text_primary, 245u);
  }

  mb_paint_pill(s, clip, &thm_r, 0, g_aguas.hover_menubar_item == 103, t2);
  comp2_draw_icon(s, clip, thm_r.x + 4, 8, 16u,
                  t2->dark_mode ? CAPY_ICON_SUN : CAPY_ICON_MOON,
                  t2->text_primary, 245u);

  mb_paint_pill(s, clip, &net_r, 0, g_aguas.hover_menubar_item == 104, t2);
  comp2_draw_icon(s, clip, net_r.x + 4, 8, 16u,
                  net_ok ? CAPY_ICON_WIFI : CAPY_ICON_WIFI_OFF,
                  net_ok ? t2->text_primary : t2->text_secondary, 245u);

  mb_paint_pill(s, clip, &vol_r, 0, g_aguas.hover_menubar_item == 106, t2);
  comp2_draw_icon(s, clip, vol_r.x + 4, 8, 16u,
                  muted ? CAPY_ICON_VOLUME_OFF : CAPY_ICON_VOLUME,
                  t2->text_primary, 245u);

  if (bat_r.width > 0u) {
    mb_paint_pill(s, clip, &bat_r, 0, g_aguas.hover_menubar_item == 108, t2);
    comp2_draw_icon(s, clip, bat_r.x + 4, 8, 16u,
                    g_aguas.battery_charging ? CAPY_ICON_BATTERY_CHARGING
                                             : CAPY_ICON_BATTERY,
                    t2->text_primary, 245u);
  }

  {
    int cc_act = (g_aguas.overlay == AGUAS_OV_CONTROL_CENTER);
    mb_paint_pill(s, clip, &cc_r, cc_act,
                  g_aguas.hover_menubar_item == 105, t2);
    comp2_draw_icon(s, clip, cc_r.x + 4, 8, 16u, CAPY_ICON_SLIDERS_HORIZONTAL,
                    cc_act ? accent_fg : t2->text_primary, 255u);
  }

  mb_paint_pill(s, clip, &clk_r, 0, g_aguas.hover_menubar_item == 107, t2);
  format_date_clock(clk, sizeof(clk));
  comp2_draw_text(s, clip, clk_r.x + 8, ty_cap, CAPY_FONT_CAPTION, clk,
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
  struct gui_rect brand_pill;
  struct gui_rect clk_r, cc_r, bat_r, vol_r, net_r, thm_r, ws_r, srch_r;
  uint32_t sw = g_aguas.ds ? g_aguas.ds->screen_w : 1280u;
  if (y < 0 || y >= AGUAS_MENUBAR_H) return 0;

  menubar_brand_pill_rect(&brand_pill);
  if (aguas_pt_in_rect(x, y, &brand_pill)) {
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
    if (ix + iw + 12 >= srch_r.x) break;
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
  struct gui_rect brand_pill;
  struct gui_rect clk_r, cc_r, bat_r, vol_r, net_r, thm_r, ws_r, srch_r;
  uint32_t sw = g_aguas.ds ? g_aguas.ds->screen_w : 1280u;
  if (y >= 0 && y < AGUAS_MENUBAR_H) {
    menubar_brand_pill_rect(&brand_pill);
    menubar_right_layout(sw, &clk_r, &cc_r, &bat_r, &vol_r, &net_r,
                         &thm_r, &ws_r, &srch_r);
    if (aguas_pt_in_rect(x, y, &brand_pill)) next = 100;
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
        if (ix + iw + 12 >= srch_r.x) break;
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
