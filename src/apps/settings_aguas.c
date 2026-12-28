#include "apps/settings.h"
#include "arch/x86_64/framebuffer_console.h"
#include "auth/session.h"
#include "auth/user.h"
#include "core/system_init.h"
#include "core/version.h"
#include "drivers/input/keyboard.h"
#include "gui/compositor.h"
#include "gui/compositor_assets_ids.h"
#include "gui/compositor_v2.h"
#include "gui/inline_prompt.h"
#include "internal/settings_internal.h"
#include "net/stack.h"
#include "services/update_agent.h"
#include "util/kstring.h"

#include <stddef.h>
#include <stdint.h>

extern struct system_settings g_shell_settings;
extern void aguas_dock_reset_default_pins(void);

#define SETTINGS_AGUAS_SIDEBAR_W 180

static int g_set_display_subtab = 0; /* 0 = Estilo, 1 = Monitor */
static int g_set_hover_id = -1;

static const uint32_t k_accent_swatches[5] = {
    0x000D8A74u, 0x001E7AE0u, 0x007244CCu, 0x00DC5340u, 0x003FA34Du};

static const uint16_t k_tab_icons[SETTINGS_TAB_COUNT] = {
    CAPY_ICON_BRUSH,    CAPY_ICON_WIFI,    CAPY_ICON_KEYBOARD,
    CAPY_ICON_GLOBE,    CAPY_ICON_GLOBE,   CAPY_ICON_USER,
    CAPY_ICON_DOWNLOAD, CAPY_ICON_INFO};

static const char *aguas_tab_name(enum settings_tab t) {
  if (t == SETTINGS_TAB_DISPLAY) return "Apar\xc3\xaa" "ncia";
  if (t == SETTINGS_TAB_USERS) return "Usu\xc3\xa1" "rios";
  if (t == SETTINGS_TAB_UPDATES) return "Atualiza\xc3\xa7\xc3\xb5" "es";
  return tab_label(t);
}

static uint32_t set_hover_bg(uint32_t base, int hov) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  if (!hov) return base;
  return comp2_adjust_brightness(base, t2->dark_mode ? 118u : 104u);
}

static int swatch_is_selected(int idx, const struct gui_theme_v2 *t2) {
  uint32_t cur = g_shell_settings.accent_color ? g_shell_settings.accent_color
                                               : t2->accent;
  if (cur == k_accent_swatches[idx]) return 1;
  if (idx == 0 && (cur == 0u || cur == 0x00006B60u || cur == 0x0066EDD2u)) {
    return 1;
  }
  return 0;
}

static struct settings_app *g_wp_prompt_app = NULL;

static uint8_t settings_wp_id(const char *wp) {
  if (wp && wp[0] == '/') return CAPY_WALLPAPER_CUSTOM;
  if (wp && kstreq(wp, "vazante")) return CAPY_WALLPAPER_VAZANTE;
  if (wp && kstreq(wp, "buriti")) return CAPY_WALLPAPER_BURITI;
  return CAPY_WALLPAPER_IGARAPE;
}

static void save_and_apply_prefs(void) {
  (void)system_save_settings(&g_shell_settings);
  comp2_set_dark_mode(g_shell_settings.dark_mode ? 1 : 0);
  comp2_set_dock_magnification(g_shell_settings.dock_magnification ? 1 : 0);
  comp2_set_visual_prefs(
      g_shell_settings.accent_color,
      settings_wp_id(g_shell_settings.wallpaper),
      g_shell_settings.reduce_transparency, g_shell_settings.reduce_motion,
      g_shell_settings.max_performance, g_shell_settings.shell_mode,
      g_shell_settings.brightness_pct ? g_shell_settings.brightness_pct : 100u);
  compositor_invalidate_all();
}

static void settings_wp_submit(const char *path, void *ctx) {
  struct settings_app *app = (struct settings_app *)ctx;
  const struct gui_theme_v2 *t2 = comp2_theme();
  if (!app) app = g_wp_prompt_app;
  if (!path || !path[0]) return;
  if (comp2_wallpaper_set_custom_file(path) == 0) {
    kstrcpy(g_shell_settings.wallpaper, sizeof(g_shell_settings.wallpaper), path);
    save_and_apply_prefs();
    if (app) settings_set_status(app, "Papel de parede atualizado", t2->accent);
  } else if (app) {
    settings_set_status(app, "Imagem inv\xc3\xa1lida ou n\xc3\xa3o encontrada", 0x00D95B38u);
  }
  if (app && app->window) compositor_invalidate(app->window->id);
}

static void paint_wallpaper_card(struct gui_surface *s, int32_t x, int32_t y,
                                 int32_t card_w, const char *label,
                                 uint32_t top_col, uint32_t bot_col,
                                 int active, int hovered) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  uint32_t cw = card_w > 96 ? (uint32_t)card_w : 96u;
  struct gui_rect card = {x, y, cw, 78u};
  struct gui_rect wall = {x + 8, y + 7, cw - 16u, 44u};
  struct gui_rect mini = {x + 18, y + 15, cw > 60u ? cw - 60u : 38u, 26u};
  struct gui_rect mini_bar = {mini.x + 5, mini.y + 5, 22u, 4u};
  uint32_t base_bg = t2->dark_mode ? 0x001D2C3Du : 0x00EFF6F6u;
  uint32_t act_bg = t2->dark_mode ? 0x001B4942u : 0x00B6E5D4u;
  uint32_t act_bd = t2->dark_mode ? 0x004FE2C2u : 0x000D876Eu;
  uint32_t bg = active ? act_bg : set_hover_bg(base_bg, hovered);
  uint32_t rim = active ? act_bd
                        : (hovered ? act_bd
                                   : (t2->dark_mode ? 0x00344A61u : 0x00FFFFFFu));

  comp2_fill_rounded_rect(s, NULL, &card, 13u, bg, 245u);
  comp2_stroke_rounded_rect(s, NULL, &card, 13u, 1u, rim, active ? 105u : 200u);
  comp2_fill_rounded_rect_vgrad(s, NULL, &wall, 8u, top_col, bot_col, 255u);
  comp2_fill_rounded_rect(s, NULL, &mini, 5u,
                          t2->dark_mode ? 0x00D8EAE8u : 0x00F6FAF8u, 235u);
  comp2_fill_rounded_rect(s, NULL, &mini_bar, 2u, 0x000D8A74u, 255u);

  /* Top-right circular checkmark badge on active wallpaper card */
  if (active) {
    int32_t bx = wall.x + (int32_t)wall.width - 12;
    int32_t by = wall.y + 12;
    comp2_draw_circle_aa(s, NULL, bx, by, 8, 0x00FFFFFFu, 255u);
    comp2_draw_icon(s, NULL, bx - 6, by - 6, 12u, CAPY_ICON_CHECK,
                    0x000A7B68u, 255u);
  }

  comp2_draw_text_ellipsized(
      s, NULL, x + 9, y + 56, cw - 18u, CAPY_FONT_CAPTION, label,
      active ? (t2->dark_mode ? 0x00ECFFF9u : 0x000A3530u) : t2->text_primary,
      255u);
}

/* Keep a footer for status even in the 800x600 work area. */
static int compact_rows(const struct gui_surface *s) {
  return s->height < 476u;
}

static int toggle_y(const struct gui_surface *s, int index) {
  return 274 + index * (compact_rows(s) ? 31 : 45);
}

static void paint_toggle_row(struct gui_surface *s, int32_t x, int32_t y,
                             int32_t w, const char *title, const char *sub,
                             int on, int hovered) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  int small = compact_rows(s);
  struct gui_rect card = {x, y, (uint32_t)w, small ? 28u : 39u};
  /* Sleek 42x24, r=12 pill toggle switch */
  struct gui_rect sw = {x + w - 54, y + (small ? 2 : 7), 42u, 24u};
  int32_t kx = on ? (sw.x + 30) : (sw.x + 12);
  uint32_t base_bg = t2->dark_mode ? 0x001D2C3Du : 0x00EFF6F6u;
  uint32_t rim = hovered ? (t2->dark_mode ? 0x004FE2C2u : 0x000D876Eu)
                         : (t2->dark_mode ? 0x00344A61u : 0x00FFFFFFu);
  uint32_t sw_bg = on ? (t2->dark_mode ? 0x0015B590u : 0x000CA17Fu)
                      : (t2->dark_mode ? 0x003A4D60u : 0x00C4D2D6u);

  comp2_fill_rounded_rect(s, NULL, &card, 11u, set_hover_bg(base_bg, hovered),
                          242u);
  comp2_stroke_rounded_rect(s, NULL, &card, 11u, 1u, rim,
                            hovered ? 220u : 195u);
  comp2_draw_text_ellipsized(s, NULL, x + 12, y + 5, (uint32_t)w - 76u, CAPY_FONT_BODY, title,
                  t2->text_primary, 255u);
  if (!small) comp2_draw_text_ellipsized(s, NULL, x + 12, y + 22, (uint32_t)w - 76u,
                             CAPY_FONT_CAPTION, sub, t2->text_secondary, 255u);
  comp2_fill_rounded_rect(s, NULL, &sw, 12u, sw_bg, 255u);
  comp2_draw_circle_aa(s, NULL, kx, sw.y + 12, 10,
                       on ? 0x00097F65u : 0x0099ABB0u, 85u);
  comp2_draw_circle_aa(s, NULL, kx, sw.y + 12, 9, 0x00FFFFFFu, 255u);
}

static void settings_fmt_mode(uint32_t w, uint32_t h, char *out, size_t cap) {
  out[0] = '\0';
  kbuf_append_u64(out, cap, w);
  kbuf_append(out, cap, " x ");
  kbuf_append_u64(out, cap, h);
}

static void paint_legacy_tab_cards(struct settings_app *app,
                                   struct gui_surface *s, int32_t cx,
                                   int32_t cy, int32_t cw) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  uint32_t card_bg = t2->dark_mode ? 0x001D2C3Du : 0x00EFF6F6u;
  uint32_t rim_col = t2->dark_mode ? 0x00344A61u : 0x00FFFFFFu;
  uint32_t act_bg = t2->dark_mode ? 0x001B4942u : 0x00B6E5D4u;
  uint32_t act_bd = t2->dark_mode ? 0x004FE2C2u : 0x000D876Eu;

  if (app->active_tab == SETTINGS_TAB_NETWORK) {
    struct net_stack_status ns;
    struct gui_rect card = {cx, cy, (uint32_t)cw, 110u};
    comp2_fill_rounded_rect(s, NULL, &card, 14u, card_bg, 242u);
    comp2_stroke_rounded_rect(s, NULL, &card, 14u, 1u, rim_col, 200u);
    if (net_stack_status(&ns) == 0) {
      char ip[20];
      ipv4_str(ns.ipv4.addr, ip, sizeof(ip));
      comp2_draw_text(s, NULL, cx + 16, cy + 16, CAPY_FONT_HEADING,
                      ns.ready ? "Rede Conectada" : "Rede Desconectada",
                      ns.ready ? act_bd : t2->text_primary, 255u);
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
      comp2_fill_rounded_rect(s, NULL, &row, 11u, sel ? act_bg : card_bg, 245u);
      comp2_stroke_rounded_rect(s, NULL, &row, 11u, 1u,
                                sel ? act_bd : rim_col, sel ? 98u : 190u);
      comp2_draw_text(s, NULL, row.x + 14, row.y + 10, CAPY_FONT_BODY, name,
                      t2->text_primary, 255u);
      if (sel) {
        comp2_draw_icon(s, NULL, row.x + cw - 28, row.y + 10, 16u,
                        CAPY_ICON_CHECK, act_bd, 255u);
      }
      rows_add(row.x, row.y, row.x + (int32_t)row.width,
               row.y + (int32_t)row.height, SETTINGS_ROW_KEYBOARD, name);
    }
  } else if (app->active_tab == SETTINGS_TAB_LANGUAGE) {
    static const char *const langs[3] = {"pt-BR", "en", "es"};
    const char *cur = g_shell_settings.language[0] ? g_shell_settings.language
                                                   : "pt-BR";
    for (int i = 0; i < 3; ++i) {
      int sel = kstreq(cur, langs[i]);
      struct gui_rect row = {cx, cy + i * 42, (uint32_t)cw, 36u};
      comp2_fill_rounded_rect(s, NULL, &row, 11u, sel ? act_bg : card_bg, 245u);
      comp2_stroke_rounded_rect(s, NULL, &row, 11u, 1u,
                                sel ? act_bd : rim_col, sel ? 98u : 190u);
      comp2_draw_text(s, NULL, row.x + 14, row.y + 10, CAPY_FONT_BODY, langs[i],
                      t2->text_primary, 255u);
      if (sel) {
        comp2_draw_icon(s, NULL, row.x + cw - 28, row.y + 10, 16u,
                        CAPY_ICON_CHECK, act_bd, 255u);
      }
      rows_add(row.x, row.y, row.x + (int32_t)row.width,
               row.y + (int32_t)row.height, SETTINGS_ROW_LANGUAGE, langs[i]);
    }
  } else if (app->active_tab == SETTINGS_TAB_BROWSER) {
    struct gui_rect btn = {cx, cy + 32, 224u, 38u};
    comp2_draw_text(s, NULL, cx, cy, CAPY_FONT_BODY,
                    g_shell_settings.browser_homepage[0]
                        ? g_shell_settings.browser_homepage
                        : "https://wikipedia.org",
                    t2->text_secondary, 255u);
    comp2_fill_rounded_rect_vgrad(s, NULL, &btn, 11u,
                                  0x0011947Bu, 0x000A7B68u, 255u);
    comp2_draw_text(s, NULL, btn.x + 16, btn.y + 10, CAPY_FONT_BODY,
                    "Alterar p\xc3\xa1" "gina inicial", 0x00FFFFFFu, 255u);
    rows_add(btn.x, btn.y, btn.x + (int32_t)btn.width,
             btn.y + (int32_t)btn.height, SETTINGS_ROW_HOMEPAGE, NULL);
  } else if (app->active_tab == SETTINGS_TAB_USERS) {
    struct session_context *sess = session_active();
    const struct user_record *user = sess ? session_user(sess) : NULL;
    struct gui_rect btn = {cx, cy + 36, 184u, 38u};
    comp2_draw_text(s, NULL, cx, cy, CAPY_FONT_HEADING,
                    (user && user->username[0]) ? user->username : "admin",
                    t2->text_primary, 255u);
    comp2_fill_rounded_rect_vgrad(s, NULL, &btn, 11u,
                                  0x0011947Bu, 0x000A7B68u, 255u);
    comp2_draw_text(s, NULL, btn.x + 18, btn.y + 10, CAPY_FONT_BODY,
                    "Novo usu\xc3\xa1" "rio...", 0x00FFFFFFu, 255u);
    rows_add(btn.x, btn.y, btn.x + (int32_t)btn.width,
             btn.y + (int32_t)btn.height, SETTINGS_ROW_NEWUSER, NULL);
  } else if (app->active_tab == SETTINGS_TAB_UPDATES) {
    struct system_update_status us;
    struct gui_rect card = {cx, cy, (uint32_t)cw, 84u};
    update_agent_status_get(&us);
    comp2_fill_rounded_rect(s, NULL, &card, 14u, card_bg, 242u);
    comp2_stroke_rounded_rect(s, NULL, &card, 14u, 1u, rim_col, 200u);
    comp2_draw_text(s, NULL, cx + 16, cy + 16, CAPY_FONT_BODY,
                    us.channel[0] ? us.channel : "stable", t2->text_primary,
                    255u);
    comp2_draw_text(s, NULL, cx + 16, cy + 44, CAPY_FONT_CAPTION,
                    us.update_available ? "Atualiza\xc3\xa7\xc3\xa3" "o dispon\xc3\xad" "vel"
                                        : "Sistema atualizado",
                    t2->text_secondary, 255u);
  } else {
    struct gui_rect card = {cx, cy, (uint32_t)cw, 108u};
    comp2_fill_rounded_rect(s, NULL, &card, 14u, card_bg, 242u);
    comp2_stroke_rounded_rect(s, NULL, &card, 14u, 1u, rim_col, 200u);
    comp2_draw_text(s, NULL, cx + 16, cy + 16, CAPY_FONT_HEADING,
                    "CapyOS " CAPYOS_VERSION_FULL " (alpha)", t2->text_primary, 255u);
    comp2_draw_text(s, NULL, cx + 16, cy + 46, CAPY_FONT_BODY,
                    "Motor Gr\xc3\xa1" "fico: CapyDisplay (0.2.0-alpha)", t2->text_secondary, 255u);
    comp2_draw_text(s, NULL, cx + 16, cy + 72, CAPY_FONT_CAPTION,
                    "N\xc3\xba" "cleo aut\xc3\xb4" "nomo \xc2\xb7 Sem depend\xc3\xaa" "ncias externas",
                    t2->text_secondary, 255u);
  }
}

static void paint_display_monitor_subtab(struct settings_app *app,
                                         struct gui_surface *s, int32_t cx,
                                         int32_t cw) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  struct kernel_display_mode modes[8];
  uint32_t nmodes = kernel_desktop_list_resolutions(modes, 8u);
  uint32_t cur_w = kernel_desktop_get_width();
  uint32_t cur_h = kernel_desktop_get_height();
  struct gui_rect info_card = {cx, 54, (uint32_t)cw, 54u};
  char sub_line[96];
  uint32_t card_bg = t2->dark_mode ? 0x001D2C3Du : 0x00EFF6F6u;
  uint32_t rim_col = t2->dark_mode ? 0x00344A61u : 0x00FFFFFFu;
  uint32_t act_bg = t2->dark_mode ? 0x001B4942u : 0x00B6E5D4u;
  uint32_t act_bd = t2->dark_mode ? 0x004FE2C2u : 0x000D876Eu;
  (void)app;

  comp2_fill_rounded_rect(s, NULL, &info_card, 12u, card_bg, 242u);
  comp2_stroke_rounded_rect(s, NULL, &info_card, 12u, 1u, rim_col, 200u);
  comp2_draw_icon(s, NULL, cx + 14, 69, 22u, CAPY_ICON_MONITOR, act_bd, 255u);
  kstrcpy(sub_line, sizeof(sub_line), "Adaptador: ");
  kbuf_append(sub_line, sizeof(sub_line), kernel_desktop_gpu_backend_name());
  kbuf_append(sub_line, sizeof(sub_line), " \xc2\xb7 Atual: ");
  kbuf_append_u64(sub_line, sizeof(sub_line), cur_w);
  kbuf_append(sub_line, sizeof(sub_line), " x ");
  kbuf_append_u64(sub_line, sizeof(sub_line), cur_h);
  comp2_draw_text(s, NULL, cx + 46, 62, CAPY_FONT_BODY, "Monitor Principal",
                  t2->text_primary, 255u);
  comp2_draw_text_ellipsized(s, NULL, cx + 46, 82, (uint32_t)cw - 60u,
                             CAPY_FONT_CAPTION, sub_line, t2->text_secondary,
                             255u);

  comp2_draw_text(s, NULL, cx, 118, CAPY_FONT_BODY,
                  "Resolu\xc3\xa7\xc3\xa3" "o da tela", t2->text_secondary, 255u);
  {
    int32_t col_w = (cw - 10) / 2;
    for (uint32_t i = 0u; i < nmodes && i < 8u; ++i) {
      int col = (int)(i & 1u);
      int row = (int)(i >> 1u);
      int32_t mx = cx + col * (col_w + 10);
      int32_t my = 140 + row * 42;
      int active = (modes[i].width == cur_w && modes[i].height == cur_h);
      int hov = (g_set_hover_id == 400 + (int)i);
      struct gui_rect mr = {mx, my, (uint32_t)col_w, 36u};
      char mbuf[28];
      settings_fmt_mode(modes[i].width, modes[i].height, mbuf, sizeof(mbuf));
      comp2_fill_rounded_rect(s, NULL, &mr, 10u,
                              active ? act_bg : set_hover_bg(card_bg, hov), 245u);
      comp2_stroke_rounded_rect(s, NULL, &mr, 10u, 1u,
                                (active || hov) ? act_bd : rim_col, active ? 108u : 185u);
      comp2_draw_text(s, NULL, mx + 14, my + 9, CAPY_FONT_BODY, mbuf,
                      t2->text_primary, 255u);
      if (active) {
        comp2_draw_icon(s, NULL, mx + col_w - 28, my + 10, 16u, CAPY_ICON_CHECK,
                        act_bd, 255u);
      }
    }
  }

  comp2_draw_text(s, NULL, cx, 312, CAPY_FONT_BODY, "Barra Dock",
                  t2->text_secondary, 255u);
  paint_toggle_row(s, cx, 332, cw, "Amplia\xc3\xa7\xc3\xa3" "o ao passar o mouse",
                   "Efeito macOS de zoom nos \xc3\xad" "cones do Dock",
                   g_shell_settings.dock_magnification, g_set_hover_id == 420);
  {
    int hov = (g_set_hover_id == 421);
    struct gui_rect rst = {cx, 362 + (compact_rows(s) ? 0 : 12), 236u, 34u};
    comp2_fill_rounded_rect(s, NULL, &rst, 10u, set_hover_bg(card_bg, hov), 245u);
    comp2_stroke_rounded_rect(s, NULL, &rst, 10u, 1u,
                              hov ? act_bd : rim_col, 210u);
    comp2_draw_icon(s, NULL, rst.x + 12, rst.y + 9, 16u, CAPY_ICON_LAYERS,
                    act_bd, 255u);
    comp2_draw_text(s, NULL, rst.x + 36, rst.y + 9, CAPY_FONT_BODY,
                    "Restaurar atalhos da Dock", t2->text_primary, 255u);
  }
}

int settings_aguas_paint(struct settings_app *app) {
  struct gui_surface *s;
  const struct gui_theme_v2 *t2 = comp2_theme();
  int32_t cx, cw;
  uint32_t card_bg, rim_col, act_bg, act_bd;

  if (!app || !app->window || t2->shell_mode != CAPY_SHELL_AGUAS ||
      app->window->surface.width < 360u) {
    return -1;
  }
  app->window->glass_style = CAPY_GLASS_LIGHT;
  app->window->bg_color = t2->dark_mode ? t2->panel_bg : 0x00EBF4F3u;
  s = &app->window->surface;
  rows_reset();

  card_bg = t2->dark_mode ? 0x001D2C3Du : 0x00EFF6F6u;
  rim_col = t2->dark_mode ? 0x00344A61u : 0x00FFFFFFu;
  act_bg = t2->dark_mode ? 0x001B4942u : 0x00B6E5D4u;
  act_bd = t2->dark_mode ? 0x004FE2C2u : 0x000D876Eu;

  /* Light-glass canvas + sidebar (keys match comp2_blit_glass_window_body) */
  {
    struct gui_rect bg = {0, 0, s->width, s->height};
    struct gui_rect sb = {0, 0, SETTINGS_AGUAS_SIDEBAR_W, s->height};
    struct gui_rect div_r = {SETTINGS_AGUAS_SIDEBAR_W, 0, 1u, s->height};
    comp2_fill_rect_alpha(s, NULL, &bg, app->window->bg_color, 255u);
    comp2_fill_rect_alpha(s, NULL, &sb, t2->sidebar_bg, 255u);
    comp2_fill_rect_alpha(s, NULL, &div_r, t2->border_subtle, 185u);
  }

  /* Sidebar tabs: solid teal gradient pill (#11947B -> #0A7B68) with white icon/text */
  for (int i = 0; i < SETTINGS_TAB_COUNT; ++i) {
    struct gui_rect tr = {12, 16 + i * 38, SETTINGS_AGUAS_SIDEBAR_W - 24u, 32u};
    int active = ((int)app->active_tab == i);
    int hov = (g_set_hover_id == i);
    if (active) {
      comp2_fill_rounded_rect_vgrad(s, NULL, &tr, 11u,
                                    0x0011947Bu, 0x000A7B68u, 255u);
      comp2_stroke_rounded_rect(s, NULL, &tr, 11u, 1u, 0x0052C7B0u, 130u);
    } else if (hov) {
      comp2_fill_rounded_rect(s, NULL, &tr, 11u,
                              t2->dark_mode ? 0x0024364Au : 0x00FFFFFFu,
                              t2->dark_mode ? 185u : 155u);
    }
    comp2_draw_icon(s, NULL, tr.x + 11, tr.y + 8, 16u, k_tab_icons[i],
                    active ? 0x00FFFFFFu : t2->text_secondary, 255u);
    comp2_draw_text_ellipsized(s, NULL, tr.x + 35, tr.y + 8, tr.width - 42u,
                               CAPY_FONT_BODY,
                               aguas_tab_name((enum settings_tab)i),
                               active ? 0x00FFFFFFu : t2->text_primary, 255u);
  }

  cx = SETTINGS_AGUAS_SIDEBAR_W + 20;
  cw = (int32_t)s->width - cx - 20;
  if (cw < 160) cw = 160;

  comp2_draw_text(s, NULL, cx, 16, CAPY_FONT_TITLE,
                  aguas_tab_name(app->active_tab), t2->text_primary, 255u);

  if (app->active_tab == SETTINGS_TAB_DISPLAY) {
    /* Estilo | Monitor segmented pill with solid teal active pill */
    struct gui_rect seg = {cx + cw - 168, 12, 168u, 30u};
    static const char *const sub_lbls[2] = {"Estilo", "Monitor"};
    comp2_fill_rounded_rect(s, NULL, &seg, 14u, card_bg, 230u);
    comp2_stroke_rounded_rect(s, NULL, &seg, 14u, 1u, rim_col, 200u);
    for (int st = 0; st < 2; ++st) {
      struct gui_rect sb = {seg.x + 3 + st * 82, seg.y + 3, 80u, 24u};
      int active = (g_set_display_subtab == st);
      int hov = (g_set_hover_id == 50 + st);
      uint32_t tw = comp2_measure_text(CAPY_FONT_CAPTION, sub_lbls[st]);
      int32_t tx = sb.x + ((int32_t)sb.width - (int32_t)tw) / 2;
      if (active) {
        comp2_fill_rounded_rect_vgrad(s, NULL, &sb, 12u,
                                      0x0012967Du, 0x000B7A66u, 255u);
      } else if (hov) {
        comp2_fill_rounded_rect(s, NULL, &sb, 12u, t2->selection_bg, 150u);
      }
      comp2_draw_text(s, NULL, tx, sb.y + 5, CAPY_FONT_CAPTION, sub_lbls[st],
                      active ? 0x00FFFFFFu : t2->text_primary, 255u);
    }

    if (g_set_display_subtab == 1) {
      paint_display_monitor_subtab(app, s, cx, cw);
    } else {
      const char *wp = g_shell_settings.wallpaper[0]
                           ? g_shell_settings.wallpaper
                           : (t2->wallpaper_id == CAPY_WALLPAPER_VAZANTE
                                  ? "vazante"
                                  : (t2->wallpaper_id == CAPY_WALLPAPER_BURITI
                                         ? "buriti"
                                         : "igarape"));
      int32_t m_w = (cw - 12) / 2;
      comp2_draw_text(s, NULL, cx, 50, CAPY_FONT_CAPTION,
                      "Modo (n\xc3\xa3" "o altera fundo ou cores)",
                      t2->text_secondary, 255u);
      /* Claro / Escuro cards (#B6E5D4 + 2px #0D876E on active) */
      for (int m = 0; m < 2; ++m) {
        struct gui_rect mc = {cx + m * (m_w + 12), 68, (uint32_t)m_w, 38u};
        int active = (m == (t2->dark_mode ? 1 : 0));
        int hov = (g_set_hover_id == 60 + m);
        uint32_t m_fg = active ? (t2->dark_mode ? 0x00ECFFF9u : 0x000B3530u)
                               : t2->text_primary;
        comp2_fill_rounded_rect(s, NULL, &mc, 12u,
                                active ? act_bg : set_hover_bg(card_bg, hov),
                                245u);
        comp2_stroke_rounded_rect(s, NULL, &mc, 12u, 1u,
                                  (active || hov) ? act_bd : rim_col, active ? 108u : 185u);
        comp2_draw_icon(s, NULL, mc.x + 14, mc.y + 11, 16u,
                        m == 0 ? CAPY_ICON_SUN : CAPY_ICON_MOON,
                        active ? m_fg : t2->text_secondary, 255u);
        comp2_draw_text(s, NULL, mc.x + 38, mc.y + 10, CAPY_FONT_BODY,
                        m == 0 ? "Claro" : "Escuro", m_fg, 255u);
      }

      /* Papel de parede cards with checkmark badge on active + custom image picker */
      int32_t card_w = (cw - 20) / 3;
      if (card_w < 104) card_w = 104;
      if (card_w > 148) card_w = 148;
      comp2_draw_text(s, NULL, cx, 111, CAPY_FONT_CAPTION, "Papel de parede",
                      t2->text_secondary, 255u);
      {
        int cact = (wp[0] == '/');
        int chov = (g_set_hover_id == 73);
        struct gui_rect cbtn = {cx + cw - 152, 108, 152u, 20u};
        comp2_fill_rounded_rect(s, NULL, &cbtn, 9u,
                                cact ? act_bg : set_hover_bg(card_bg, chov), 245u);
        comp2_stroke_rounded_rect(s, NULL, &cbtn, 9u, 1u,
                                  (cact || chov) ? act_bd : rim_col,
                                  (cact || chov) ? 140u : 195u);
        comp2_draw_text_ellipsized(s, NULL, cbtn.x + 10, cbtn.y + 3,
                                   cbtn.width - 20u, CAPY_FONT_CAPTION,
                                   cact ? "Imagem personalizada" : "Escolher imagem...",
                                   cact ? act_bd : t2->text_primary, 255u);
      }
      paint_wallpaper_card(s, cx, 132, card_w, "Igarap\xc3\xa9",
                           0x000D7A72u, 0x00053B48u,
                           kstreq(wp, "igarape"), g_set_hover_id == 70);
      paint_wallpaper_card(s, cx + card_w + 10, 132, card_w, "Vazante",
                           0x0016326Eu, 0x0008122Eu,
                           kstreq(wp, "vazante"), g_set_hover_id == 71);
      paint_wallpaper_card(s, cx + (card_w + 10) * 2, 132, card_w, "Buriti",
                           0x008E3454u, 0x0049162Bu,
                           kstreq(wp, "buriti"), g_set_hover_id == 72);

      /* Accent swatches with white checkmark on selected */
      comp2_draw_text(s, NULL, cx, 218, CAPY_FONT_CAPTION, "Cor de destaque",
                      t2->text_secondary, 255u);
      for (int i = 0; i < 5; ++i) {
        int32_t sx = cx + 16 + i * 38;
        int32_t sy = 250;
        int sel = swatch_is_selected(i, t2);
        int hov = (g_set_hover_id == 80 + i);
        if (sel || hov) {
          comp2_draw_circle_aa(s, NULL, sx, sy, 15,
                               sel ? (t2->dark_mode ? 0x00ECFFF9u : 0x000D876Eu)
                                   : act_bd,
                               255u);
          comp2_draw_circle_aa(s, NULL, sx, sy, 13,
                               t2->dark_mode ? 0x001B293Au : 0x00F0F7F7u, 255u);
        }
        comp2_draw_circle_aa(s, NULL, sx, sy, 11, k_accent_swatches[i], 255u);
        if (sel) {
          comp2_draw_icon(s, NULL, sx - 6, sy - 6, 12u, CAPY_ICON_CHECK,
                          0x00FFFFFFu, 255u);
        }
      }

      /* 4 sleek toggle switch rows */
      paint_toggle_row(s, cx, toggle_y(s, 0), cw, "Amplia\xc3\xa7\xc3\xa3" "o da Dock",
                       "Aumenta os \xc3\xad" "cones ao passar o ponteiro",
                       g_shell_settings.dock_magnification,
                       g_set_hover_id == 90);
      paint_toggle_row(s, cx, toggle_y(s, 1), cw, "Reduzir transpar\xc3\xaa" "ncia",
                       "Substitui vidro e blur por superf\xc3\xad" "cies s\xc3\xb3" "lidas",
                       g_shell_settings.reduce_transparency,
                       g_set_hover_id == 91);
      paint_toggle_row(s, cx, toggle_y(s, 2), cw, "Reduzir movimento",
                       "Desativa anima\xc3\xa7\xc3\xb5" "es de janelas e visualizadores",
                       g_shell_settings.reduce_motion,
                       g_set_hover_id == 92);
      paint_toggle_row(s, cx, toggle_y(s, 3), cw, "Modo de desempenho m\xc3\xa1" "ximo",
                       "Prioriza lat\xc3\xaa" "ncia m\xc3\xad" "nima de quadros em todo o sistema",
                       g_shell_settings.max_performance,
                       g_set_hover_id == 93);
    }
  } else {
    paint_legacy_tab_cards(app, s, cx, 56, cw);
  }

  if (app->status_text[0] && s->height > 26u) {
    comp2_draw_text_ellipsized(s, NULL, cx, (int32_t)s->height - 20,
                               (uint32_t)cw, CAPY_FONT_CAPTION,
                               app->status_text, act_bd, 255u);
  }
  return 0;
}

static int settings_display_hit_id(const struct settings_app *app, int32_t x,
                                   int32_t y) {
  int32_t cx = SETTINGS_AGUAS_SIDEBAR_W + 20;
  int32_t cw = (int32_t)app->window->surface.width - cx - 20;
  if (cw < 160) cw = 160;
  if (x < SETTINGS_AGUAS_SIDEBAR_W) {
    for (int i = 0; i < SETTINGS_TAB_COUNT; ++i) {
      if (x >= 12 && x < SETTINGS_AGUAS_SIDEBAR_W - 12 &&
          y >= 16 + i * 38 && y < 48 + i * 38) {
        return i;
      }
    }
    return -1;
  }
  if (app->active_tab != SETTINGS_TAB_DISPLAY) return -1;
  if (y >= 12 && y < 42 && x >= cx + cw - 168 && x < cx + cw) {
    return x < cx + cw - 84 ? 50 : 51;
  }
  if (g_set_display_subtab == 1) {
    struct kernel_display_mode modes[8];
    uint32_t nmodes = kernel_desktop_list_resolutions(modes, 8u);
    int32_t col_w = (cw - 10) / 2;
    for (uint32_t i = 0u; i < nmodes && i < 8u; ++i) {
      int32_t mx = cx + (int)(i & 1u) * (col_w + 10);
      int32_t my = 140 + (int)(i >> 1u) * 42;
      if (x >= mx && x < mx + col_w && y >= my && y < my + 36) {
        return 400 + (int)i;
      }
    }
    if (x >= cx && x < cx + cw && y >= 332 && y < (compact_rows(&app->window->surface) ? 360 : 371)) return 420;
    if (x >= cx && x < cx + 236 && y >= (compact_rows(&app->window->surface) ? 362 : 374) && y < (compact_rows(&app->window->surface) ? 396 : 408)) return 421;
    return -1;
  }
  if (y >= 68 && y < 106) {
    int32_t m_w = (cw - 12) / 2;
    if (x >= cx && x < cx + m_w) return 60;
    if (x >= cx + m_w + 12 && x < cx + cw) return 61;
  }
  if (y >= 108 && y < 128 && x >= cx + cw - 152 && x < cx + cw) {
    return 73;
  }
  if (y >= 132 && y < 210) {
    int32_t card_w = (cw - 20) / 3;
    if (card_w < 104) card_w = 104;
    if (card_w > 148) card_w = 148;
    for (int i = 0; i < 3; ++i) {
      int32_t tx = cx + i * (card_w + 10);
      if (x >= tx && x < tx + card_w) return 70 + i;
    }
  }
  if (y >= 234 && y < 266) {
    for (int i = 0; i < 5; ++i) {
      int32_t sx = cx + 16 + i * 38;
      if (x >= sx - 16 && x <= sx + 16) return 80 + i;
    }
  }
  if (x >= cx && x < cx + cw) {
    const struct gui_surface *s = &app->window->surface;
    for (int i = 0; i < 4; ++i) {
      int top = toggle_y(s, i);
      if (y >= top && y < top + (compact_rows(s) ? 28 : 39)) return 90 + i;
    }
  }
  return -1;
}

void settings_aguas_handle_hover(struct settings_app *app, int32_t x,
                                 int32_t y) {
  int next = -1;
  if (!app || !app->window || comp2_theme()->shell_mode != CAPY_SHELL_AGUAS) {
    return;
  }
  next = settings_display_hit_id(app, x, y);
  if (next != g_set_hover_id) {
    g_set_hover_id = next;
    compositor_invalidate(app->window->id);
  }
}

int settings_aguas_handle_mouse(struct settings_app *app, int32_t x,
                                int32_t y) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  int hit;
  if (!app || !app->window || t2->shell_mode != CAPY_SHELL_AGUAS ||
      app->window->surface.width < 360u) {
    return -1;
  }
  hit = settings_display_hit_id(app, x, y);
  if (hit >= 0 && hit < SETTINGS_TAB_COUNT) {
    settings_switch_tab(app, (enum settings_tab)hit);
    compositor_invalidate(app->window->id);
    return 0;
  }

  if (app->active_tab == SETTINGS_TAB_DISPLAY) {
    if (hit == 50 || hit == 51) {
      g_set_display_subtab = hit - 50;
      compositor_invalidate(app->window->id);
      return 0;
    }
    if (hit >= 400 && hit < 408) {
      struct kernel_display_mode modes[8];
      uint32_t nmodes = kernel_desktop_list_resolutions(modes, 8u);
      uint32_t idx = (uint32_t)(hit - 400);
      if (idx < nmodes) {
        if (kernel_desktop_set_resolution(modes[idx].width, modes[idx].height) == 0) {
          g_shell_settings.display_width = (uint16_t)modes[idx].width;
          g_shell_settings.display_height = (uint16_t)modes[idx].height;
          (void)system_save_settings(&g_shell_settings);
          settings_set_status(app, "Resolu\xc3\xa7\xc3\xa3" "o aplicada", t2->accent);
          compositor_invalidate_all();
        } else {
          settings_set_status(app, "Modo fixo GOP (use VirtIO-GPU ou VMware SVGA)",
                              0x00D95B38u);
        }
      }
      return 0;
    }
    if (hit == 420 || hit == 90) {
      g_shell_settings.dock_magnification =
          g_shell_settings.dock_magnification ? 0u : 1u;
      save_and_apply_prefs();
      return 0;
    }
    if (hit == 421) {
      aguas_dock_reset_default_pins();
      settings_set_status(app, "Atalhos da Dock restaurados", t2->accent);
      return 0;
    }
    if (hit == 60 || hit == 61) {
      g_shell_settings.dark_mode = (hit == 61) ? 1u : 0u;
      comp2_set_dark_mode(g_shell_settings.dark_mode);
      (void)system_save_settings(&g_shell_settings);
      settings_set_status(app, hit == 61 ? "Modo escuro ativado" : "Modo claro ativado",
                          t2->accent);
      compositor_invalidate_all();
      return 0;
    }
    if (hit == 73) {
      int32_t px = app->window->frame.x + SETTINGS_AGUAS_SIDEBAR_W + 20;
      int32_t py = app->window->frame.y + 132;
      const char *seed = g_shell_settings.wallpaper[0] == '/'
                             ? g_shell_settings.wallpaper
                             : "/home/admin/Imagens/";
      g_wp_prompt_app = app;
      inline_prompt_show("Imagem (PNG/JPG/BMP):", seed, px, py,
                         settings_wp_submit, app);
      return 0;
    }
    if (hit >= 70 && hit <= 72) {
      static const char *const walls[3] = {"igarape", "vazante", "buriti"};
      kstrcpy(g_shell_settings.wallpaper, sizeof(g_shell_settings.wallpaper),
              walls[hit - 70]);
      save_and_apply_prefs();
      settings_set_status(app, "Papel de parede atualizado", t2->accent);
      return 0;
    }
    if (hit >= 80 && hit <= 84) {
      g_shell_settings.accent_color = k_accent_swatches[hit - 80];
      save_and_apply_prefs();
      settings_set_status(app, "Cor de destaque atualizada",
                          k_accent_swatches[hit - 80]);
      return 0;
    }
    if (hit == 91) {
      g_shell_settings.reduce_transparency =
          g_shell_settings.reduce_transparency ? 0u : 1u;
      save_and_apply_prefs();
      return 0;
    }
    if (hit == 92) {
      g_shell_settings.reduce_motion =
          g_shell_settings.reduce_motion ? 0u : 1u;
      save_and_apply_prefs();
      return 0;
    }
    if (hit == 93) {
      g_shell_settings.max_performance =
          g_shell_settings.max_performance ? 0u : 1u;
      save_and_apply_prefs();
      return 0;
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
