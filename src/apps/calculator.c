#include "apps/calculator.h"
#include "gui/compositor.h"
#include "gui/compositor_assets_ids.h"
#include "gui/compositor_v2.h"
#include "gui/widget.h"
#include "gui/font.h"
#include "util/kstring.h"
#include "memory/kmem.h"
#include <stddef.h>
#include <stdint.h>
#if defined(CAPYOS_HAVE_CAPYUI_WIDGET)
#include "internal/app_display_list_bridge.h"
#endif

#define CALC_PAD        14
#define CALC_GAP         8
#define CALC_DISP_Y     12
#define CALC_DISP_H     72
#define CALC_UTIL_Y     92
#define CALC_UTIL_H     26
#define CALC_GRID_Y    126
#define CALC_TOTAL_KEYS 19 /* 0..15 = 4x4 grid, 16..18 = C, Backspace, % */

static struct calculator_app g_calc;
static int g_calc_open = 0;
static char g_calc_prev[64];
static int g_calc_error = 0;
static int g_calc_hover = -1;
static int g_calc_press = -1;

#if defined(CAPYOS_HAVE_CAPYUI_WIDGET)
#define CALCULATOR_DL_CMD_CAP 64u
#define CALCULATOR_DL_TEXT_CAP 128u
static struct capy_dl_cmd g_calc_dl_cmds[APP_DISPLAY_LIST_BRIDGE_FRAME_COUNT][CALCULATOR_DL_CMD_CAP];
static char g_calc_dl_text[APP_DISPLAY_LIST_BRIDGE_FRAME_COUNT][CALCULATOR_DL_TEXT_CAP];
static struct app_display_list_bridge g_calc_dl_bridge;
#endif

static const char *const k_aguas_actions[CALC_TOTAL_KEYS] = {
    "7", "8", "9", "/",
    "4", "5", "6", "*",
    "1", "2", "3", "-",
    "0", ",", "=", "+",
    "C", "B", "%"
};

static const char *const k_aguas_glyphs[CALC_TOTAL_KEYS] = {
    "7", "8", "9", "\xc3\xb7",
    "4", "5", "6", "\xc3\x97",
    "1", "2", "3", "\xe2\x88\x92",
    "0", ",", "=", "+",
    "C", "\xe2\x86\x90", "%"
};

static int calc_is_aguas(void) {
  return comp2_theme()->shell_mode == CAPY_SHELL_AGUAS;
}

static void calculator_cleanup(void) {
  if (g_calc.display) { widget_destroy(g_calc.display); g_calc.display = NULL; }
  for (int i = 0; i < 20; i++) {
    if (g_calc.buttons[i]) { widget_destroy(g_calc.buttons[i]); g_calc.buttons[i] = NULL; }
  }
  g_calc.window = NULL;
  g_calc_open = 0;
  g_calc_prev[0] = '\0';
  g_calc_error = 0;
  g_calc_hover = -1;
  g_calc_press = -1;
#if defined(CAPYOS_HAVE_CAPYUI_WIDGET)
  app_display_list_bridge_reset(&g_calc_dl_bridge);
#endif
}

static void calculator_on_close(struct gui_window *win) {
  (void)win;
  calculator_cleanup();
}

static int64_t calc_eval(const char *expr, int len) {
  int64_t result = 0, current = 0;
  char op = '+';
  for (int i = 0; i <= len; i++) {
    char c = (i < len) ? expr[i] : '\0';
    if (c >= '0' && c <= '9') {
      current = current * 10 + (c - '0');
    } else {
      switch (op) {
        case '+': result += current; break;
        case '-': result -= current; break;
        case '*': result *= current; break;
        case '/': if (current != 0) result /= current; break;
      }
      current = 0;
      op = c;
    }
  }
  return result;
}

/* Etapa 6 / Slice 6.6: headless smoke roundtrip (no GUI/compositor). */
int calculator_smoke_roundtrip(void) {
  if (calc_eval("2+2", 3) != 4) return 1;
  if (calc_eval("10-3", 4) != 7) return 1;
  if (calc_eval("6*7", 3) != 42) return 1;
  if (calc_eval("100/4", 5) != 25) return 1;
  if (calc_eval("2+3*4", 5) != 20) return 1;
  return 0;
}

static int calc_is_op(char c) {
  return c == '+' || c == '-' || c == '*' || c == '/';
}

static void calc_format_display(const char *src, char *dst, size_t cap) {
  size_t out = 0u;
  if (!dst || cap == 0u) return;
  if (!src || !src[0]) { kstrcpy(dst, cap, "0"); return; }
  for (size_t i = 0u; src[i] && out + 4u < cap; ++i) {
    char c = src[i];
    if (c == '/') {
      dst[out++] = '\xc3'; dst[out++] = '\xb7';
    } else if (c == '*') {
      dst[out++] = '\xc3'; dst[out++] = '\x97';
    } else if (c == '-' && i > 0u && !calc_is_op(src[i - 1u])) {
      dst[out++] = '\xe2'; dst[out++] = '\x88'; dst[out++] = '\x92';
    } else {
      dst[out++] = c;
    }
  }
  dst[out] = '\0';
}

/* Integer-only fixed-point (x1000) GUI evaluator for decimal comma & div-by-zero check. */
static int calc_eval_gui(const char *expr, int len, int64_t *out_scaled, int *out_has_dec) {
  int has_dec = 0;
  for (int i = 0; i < len; ++i) {
    if (expr[i] == ',' || expr[i] == '.') has_dec = 1;
  }
  if (out_has_dec) *out_has_dec = has_dec;

  int64_t scale = has_dec ? 1000 : 1;
  int64_t res = 0, cur = 0, frac_div = 1;
  int in_frac = 0, neg = 0, has_num = 0;
  char op = '+';
  for (int i = 0; i <= len; ++i) {
    char c = (i < len) ? expr[i] : '\0';
    if (c == '-' && !has_num && (i == 0 || calc_is_op(expr[i - 1]))) {
      neg = 1;
      continue;
    }
    if (c >= '0' && c <= '9') {
      has_num = 1;
      if (!in_frac) {
        cur = cur * 10 + (c - '0');
      } else if (frac_div < 1000) {
        frac_div *= 10;
        cur = cur * 10 + (c - '0');
      }
    } else if ((c == ',' || c == '.') && has_dec && !in_frac) {
      in_frac = 1;
      has_num = 1;
    } else {
      int64_t val = cur * (scale / frac_div);
      if (neg) val = -val;
      if (op == '+') res += val;
      else if (op == '-') res -= val;
      else if (op == '*') res = (res * val) / scale;
      else if (op == '/') {
        if (val == 0) return -1;
        res = (res * scale) / val;
      }
      cur = 0; frac_div = 1; in_frac = 0; neg = 0; has_num = 0;
      op = c;
    }
  }
  if (out_scaled) *out_scaled = res;
  return 0;
}

static void calc_format_i64(int64_t v, int has_dec, char *dst, size_t cap) {
  size_t pos = 0u;
  if (v < 0) { if (pos + 1u < cap) dst[pos++] = '-'; v = -v; }
  int64_t ip = has_dec ? (v / 1000) : v;
  int64_t fp = has_dec ? (v % 1000) : 0;
  char tmp[24];
  int tp = 0;
  if (ip == 0) tmp[tp++] = '0';
  else { while (ip > 0 && tp < (int)sizeof(tmp)) { tmp[tp++] = (char)('0' + (ip % 10)); ip /= 10; } }
  for (int i = tp - 1; i >= 0 && pos + 1u < cap; --i) dst[pos++] = tmp[i];
  if (has_dec && fp > 0 && pos + 4u < cap) {
    char fbuf[4];
    fbuf[0] = (char)('0' + (fp / 100) % 10);
    fbuf[1] = (char)('0' + (fp / 10) % 10);
    fbuf[2] = (char)('0' + fp % 10);
    int flen = 3;
    while (flen > 0 && fbuf[flen - 1] == '0') flen--;
    dst[pos++] = ',';
    for (int i = 0; i < flen && pos + 1u < cap; ++i) dst[pos++] = fbuf[i];
  }
  dst[pos] = '\0';
}

static void calculator_invalidate_display(struct calculator_app *app) {
  if (!app || !app->window) return;
  if (!calc_is_aguas() && app->display) {
    compositor_invalidate_rect(app->window->id, &app->display->bounds);
  } else {
    compositor_invalidate(app->window->id);
  }
}

void calculator_handle_button(struct calculator_app *app, const char *label) {
  if (!app || !label || !label[0]) return;
  char ch = label[0];

  if (ch == 'C' && label[1] == '\0') {
    app->expr_len = 0;
    app->expr[0] = '\0';
    app->has_result = 0;
    g_calc_prev[0] = '\0';
    g_calc_error = 0;
  } else if (ch == 'B' && label[1] == '\0') {
    if (g_calc_error) {
      g_calc_error = 0; app->expr_len = 0; app->expr[0] = '\0';
    } else if (app->expr_len > 0) {
      app->expr[--app->expr_len] = '\0';
      app->has_result = 0;
    }
  } else if (ch == '%' && label[1] == '\0') {
    if (app->expr_len > 0 && !g_calc_error) {
      int64_t val = 0;
      int has_dec = 0;
      if (calc_eval_gui(app->expr, app->expr_len, &val, &has_dec) == 0) {
        int64_t scaled = has_dec ? (val / 100) : (val * 10);
        calc_format_display(app->expr, g_calc_prev, sizeof(g_calc_prev));
        kbuf_append(g_calc_prev, sizeof(g_calc_prev), "%");
        calc_format_i64(scaled, 1, app->expr, sizeof(app->expr));
        app->expr_len = (int)kstrlen(app->expr);
        app->has_result = 1;
      }
    }
  } else if (ch == '=' && label[1] == '\0') {
    int eval_len = app->expr_len;
    while (eval_len > 0 && calc_is_op(app->expr[eval_len - 1])) eval_len--;
    if (eval_len > 0) {
      int64_t val = 0;
      int has_dec = 0;
      app->expr[eval_len] = '\0';
      app->expr_len = eval_len;
      calc_format_display(app->expr, g_calc_prev, sizeof(g_calc_prev));
      kbuf_append(g_calc_prev, sizeof(g_calc_prev), " =");
      if (calc_eval_gui(app->expr, app->expr_len, &val, &has_dec) != 0) {
        g_calc_error = 1;
        app->expr_len = 0;
        app->expr[0] = '\0';
        app->has_result = 0;
      } else {
        g_calc_error = 0;
        app->result = has_dec ? (val / 1000) : calc_eval(app->expr, app->expr_len);
        app->has_result = 1;
        calc_format_i64(has_dec ? val : app->result, has_dec, app->expr, sizeof(app->expr));
        app->expr_len = (int)kstrlen(app->expr);
      }
    }
  } else if (ch == ',' || ch == '.') {
    if (g_calc_error || app->has_result) {
      g_calc_error = 0; app->has_result = 0; app->expr_len = 0; app->expr[0] = '\0';
    }
    int has_cur_dec = 0;
    for (int i = app->expr_len - 1; i >= 0 && !calc_is_op(app->expr[i]); --i) {
      if (app->expr[i] == ',') has_cur_dec = 1;
    }
    if (!has_cur_dec && app->expr_len < 60) {
      if (app->expr_len == 0 || calc_is_op(app->expr[app->expr_len - 1]))
        app->expr[app->expr_len++] = '0';
      app->expr[app->expr_len++] = ',';
      app->expr[app->expr_len] = '\0';
    }
  } else {
    if (g_calc_error) { g_calc_error = 0; app->expr_len = 0; app->expr[0] = '\0'; }
    if (app->has_result) {
      if (ch >= '0' && ch <= '9') {
        app->expr_len = 0; app->expr[0] = '\0'; g_calc_prev[0] = '\0';
      }
      app->has_result = 0;
    }
    if (calc_is_op(ch) && app->expr_len > 0 && calc_is_op(app->expr[app->expr_len - 1])) {
      app->expr[app->expr_len - 1] = ch;
    } else if (app->expr_len < 62) {
      if (calc_is_op(ch) && app->expr_len == 0 && ch != '-') {
        app->expr[app->expr_len++] = '0';
      }
      app->expr[app->expr_len++] = ch;
      app->expr[app->expr_len] = '\0';
    }
  }

  if (app->display) {
    widget_set_text(app->display, g_calc_error ? "Erro" : (app->expr[0] ? app->expr : "0"));
  }
  calculator_invalidate_display(app);
}

static void on_calc_button(struct widget *w, void *data) {
  if (!w || !data) return;
  calculator_handle_button((struct calculator_app *)data, w->text);
}

static void calc_key_rect(uint32_t sw, uint32_t sh, int idx, struct gui_rect *r) {
  int32_t inner_w = (int32_t)sw - CALC_PAD * 2;
  if (inner_w < 120) inner_w = 120;
  if (idx >= 16 && idx < CALC_TOTAL_KEYS) {
    int u = idx - 16;
    int32_t uw = (inner_w - CALC_GAP * 2) / 3;
    r->x = CALC_PAD + u * (uw + CALC_GAP);
    r->y = CALC_UTIL_Y;
    r->width = (uint32_t)uw;
    r->height = CALC_UTIL_H;
    return;
  }
  int row = idx / 4, col = idx % 4;
  int32_t grid_h = (int32_t)sh - CALC_GRID_Y - CALC_PAD;
  if (grid_h < 120) grid_h = 120;
  int32_t bw = (inner_w - CALC_GAP * 3) / 4;
  int32_t bh = (grid_h - CALC_GAP * 3) / 4;
  r->x = CALC_PAD + col * (bw + CALC_GAP);
  r->y = CALC_GRID_Y + row * (bh + CALC_GAP);
  r->width = (uint32_t)bw;
  r->height = (uint32_t)bh;
}

static int calc_hit_aguas(uint32_t sw, uint32_t sh, int32_t x, int32_t y) {
  for (int i = 0; i < CALC_TOTAL_KEYS; ++i) {
    struct gui_rect r;
    calc_key_rect(sw, sh, i, &r);
    if (x >= r.x && x < r.x + (int32_t)r.width &&
        y >= r.y && y < r.y + (int32_t)r.height) {
      return i;
    }
  }
  return -1;
}

#if defined(CAPYOS_HAVE_CAPYUI_WIDGET)
static void calculator_dl_init_once(void) {
  if (g_calc_dl_bridge.initialized) return;
  app_display_list_bridge_init(&g_calc_dl_bridge, g_calc_dl_cmds[0], g_calc_dl_cmds[1],
                               CALCULATOR_DL_CMD_CAP, g_calc_dl_text[0], g_calc_dl_text[1],
                               CALCULATOR_DL_TEXT_CAP);
}

static int calculator_emit_display_list(void *producer, struct capy_display_list *out) {
  struct calculator_app *app = (struct calculator_app *)producer;
  const struct gui_theme_palette *theme = compositor_theme();
  if (!app || !app->window || !out) return -1;
  out->count = 0u; out->text_used = 0u;
  if (app_display_list_emit_rect(out, 0, 0, app->window->surface.width,
                                 app->window->surface.height, theme->window_bg) != 0) return -1;
  if (app_display_list_emit_widget(out, app->display) != 0) return -1;
  for (int i = 0; i < 16; ++i) {
    if (app_display_list_emit_widget(out, app->buttons[i]) != 0) return -1;
  }
  return 0;
}

static int calculator_render_display_list(struct calculator_app *app) {
  if (!app || !app->window) return -1;
  calculator_dl_init_once();
  return app_display_list_bridge_render_window(&g_calc_dl_bridge, app->window,
                                               calculator_emit_display_list, app);
}
#endif

static void calculator_window_paint(struct gui_window *win) {
  if (win && win->user_data) calculator_paint((struct calculator_app *)win->user_data);
}

static void calculator_window_resize(struct gui_window *win, uint32_t w, uint32_t h) {
  (void)w; (void)h;
  if (!win || !win->user_data) return;
#if defined(CAPYOS_HAVE_CAPYUI_WIDGET)
  app_display_list_bridge_reset(&g_calc_dl_bridge);
#endif
  calculator_paint((struct calculator_app *)win->user_data);
}

static enum comp_cursor_kind calculator_on_cursor(struct gui_window *win,
                                                  int32_t lx, int32_t ly) {
  if (!win || !calc_is_aguas()) return COMP_CURSOR_ARROW;
  return calc_hit_aguas(win->surface.width, win->surface.height, lx, ly) >= 0
             ? COMP_CURSOR_HAND : COMP_CURSOR_ARROW;
}

static void calculator_window_hover(struct gui_window *win, int32_t lx, int32_t ly) {
  if (!win || !calc_is_aguas()) return;
  int hit = calc_hit_aguas(win->surface.width, win->surface.height, lx, ly);
  if (hit != g_calc_hover) {
    g_calc_hover = hit;
    compositor_invalidate(win->id);
  }
}

static void calculator_window_mouse(struct gui_window *win, int32_t x, int32_t y,
                                    uint8_t buttons) {
  if (!win || !win->user_data) return;
  struct calculator_app *app = (struct calculator_app *)win->user_data;
  if (calc_is_aguas()) {
    if (!(buttons & 1u)) {
      if (g_calc_press >= 0) {
        g_calc_press = -1;
        compositor_invalidate(win->id);
      }
      return;
    }
    int hit = calc_hit_aguas(win->surface.width, win->surface.height, x, y);
    g_calc_press = hit;
    if (hit >= 0) calculator_handle_button(app, k_aguas_actions[hit]);
    return;
  }
  if (!(buttons & 1u)) return;
  struct gui_event ev;
  kmemzero(&ev, sizeof(ev));
  ev.type = GUI_EVENT_MOUSE_DOWN;
  ev.mouse.x = x; ev.mouse.y = y; ev.mouse.buttons = buttons;
  for (int i = 0; i < 16; i++) {
    if (app->buttons[i] && widget_handle_event(app->buttons[i], &ev)) break;
  }
  if (app->display) (void)widget_handle_event(app->display, &ev);
}

static void calculator_window_key(struct gui_window *win, uint32_t keycode, uint8_t mods) {
  (void)mods;
  if (!win || !win->user_data) return;
  struct calculator_app *app = (struct calculator_app *)win->user_data;
  char ch = (keycode < 0x80) ? (char)keycode : 0;
  if ((ch >= '0' && ch <= '9') || calc_is_op(ch) || ch == ',' || ch == '.' || ch == '%') {
    char lbl[2] = { ch == '.' ? ',' : ch, '\0' };
    calculator_handle_button(app, lbl);
  } else if (ch == '=' || ch == '\n' || ch == '\r') {
    calculator_handle_button(app, "=");
  } else if (ch == '\b' || keycode == 0x7F) {
    calculator_handle_button(app, "B");
  } else if (ch == 'c' || ch == 'C' || keycode == 27u) {
    calculator_handle_button(app, "C");
  }
}

void calculator_open(void) {
  const struct gui_theme_palette *theme = compositor_theme();
  uint8_t scale = compositor_ui_scale();
  int32_t x = 160 + 20 * (scale - 1);
  int32_t y = 84 + 10 * (scale - 1);
  uint32_t width = calc_is_aguas() ? (276u + 56u * (scale - 1u)) : (240u + 72u * (scale - 1u));
  uint32_t height = calc_is_aguas() ? (396u + 76u * (scale - 1u)) : (320u + 96u * (scale - 1u));
  uint32_t display_h = 40u + 12u * (scale - 1u);
  uint32_t button_w = 52u + 14u * (scale - 1u);
  uint32_t button_h = 55u + 12u * (scale - 1u);
  uint32_t gap_x = 5u + 4u * (scale - 1u);
  uint32_t gap_y = 7u + 4u * (scale - 1u);

  if (g_calc_open && g_calc.window) {
    compositor_show_window(g_calc.window->id);
    compositor_focus_window(g_calc.window->id);
    return;
  }
  calculator_cleanup();
  kmemzero(&g_calc, sizeof(g_calc));

  g_calc.window = compositor_create_window("Calculator", x, y, width, height);
  if (!g_calc.window) return;
  g_calc.window->bg_color = calc_is_aguas() ? 0x00142F32u : theme->window_bg;
  g_calc.window->border_color = theme->window_border;
  g_calc.window->glass_style = CAPY_GLASS_DARK;
  g_calc.window->app_plaque_id = CAPY_PLAQUE_CALCULATOR;
  g_calc.window->user_data = &g_calc;
  g_calc.window->on_paint = calculator_window_paint;
  g_calc.window->on_mouse = calculator_window_mouse;
  g_calc.window->on_hover = calculator_window_hover;
  g_calc.window->on_key = calculator_window_key;
  g_calc.window->on_close = calculator_on_close;
  g_calc.window->on_resize = calculator_window_resize;
  g_calc.window->on_cursor_hint = calculator_on_cursor;
  compositor_show_window(g_calc.window->id);
  compositor_focus_window(g_calc.window->id);

  /* Preserve classic widgets for non-Aguas shell mode. */
  g_calc.display = widget_create(WIDGET_LABEL, g_calc.window);
  if (g_calc.display) {
    struct widget_style ds = widget_default_style();
    widget_set_bounds(g_calc.display, 10, 10, width - 20u, display_h);
    ds.bg_color = theme->terminal_bg;
    ds.text_color = theme->text;
    ds.font_size = 24;
    ds.border_color = theme->window_border;
    ds.border_width = 1;
    widget_set_style(g_calc.display, &ds);
    widget_set_text(g_calc.display, "0");
  }
  {
    static const char *const labels[16] = {
        "7","8","9","/", "4","5","6","*", "1","2","3","-", "C","0","=","+"
    };
    for (int i = 0; i < 16; ++i) {
      struct widget *btn = widget_create(WIDGET_BUTTON, g_calc.window);
      if (!btn) continue;
      struct widget_style bs = widget_button_style();
      widget_set_bounds(btn, 10 + (i % 4) * (int32_t)(button_w + gap_x),
                        20 + (int32_t)display_h + (i / 4) * (int32_t)(button_h + gap_y),
                        button_w, button_h);
      widget_set_text(btn, labels[i]);
      bs.text_color = theme->accent_text;
      bs.bg_color = theme->accent;
      if (calc_is_op(labels[i][0]) || labels[i][0] == '=' || labels[i][0] == 'C') {
        bs.bg_color = theme->accent_alt;
        bs.text_color = theme->text;
      }
      widget_set_style(btn, &bs);
      widget_set_on_click(btn, on_calc_button, &g_calc);
      g_calc.buttons[i] = btn;
    }
  }
  g_calc_open = 1;
}

static void calc_paint_aguas(struct calculator_app *app) {
  struct gui_surface *s = &app->window->surface;
  const struct gui_theme_v2 *t2 = comp2_theme();
  uint32_t sw = s->width, sh = s->height;
  struct gui_rect full = {0, 0, sw, sh};

  /* Dark-emerald glass body: matches dark-glass backdrop key in translucent mode,
   * smooth #173B3F -> #0E2328 gradient in opaque/performance mode. */
  if (t2->reduce_transparency || t2->max_performance) {
    comp2_fill_rounded_rect_vgrad(s, NULL, &full, 0u, 0x00173B3Fu, 0x000E2328u, 255u);
  } else {
    comp2_fill_rect_alpha(s, NULL, &full, 0x00142F32u, 255u);
  }

  /* Recessed rounded display (#091D24, r=14, border #3E6E72) */
  {
    struct gui_rect disp = {CALC_PAD, CALC_DISP_Y, sw > CALC_PAD * 2u ? sw - CALC_PAD * 2u : 80u, CALC_DISP_H};
    struct gui_rect shade = {disp.x + 12, disp.y + 1, disp.width > 24u ? disp.width - 24u : 0u, 1u};
    char main_txt[96];
    comp2_fill_rounded_rect(s, NULL, &disp, 14u, 0x00091D24u, 255u);
    comp2_stroke_rounded_rect(s, NULL, &disp, 14u, 1u, 0x003E6E72u, 225u);
    comp2_fill_rect_alpha(s, NULL, &shade, 0x00030F14u, 160u);

    if (g_calc_prev[0]) {
      uint32_t pw = comp2_measure_text(CAPY_FONT_CAPTION, g_calc_prev);
      int32_t px = disp.x + (int32_t)disp.width - 14 - (int32_t)pw;
      if (px < disp.x + 12) px = disp.x + 12;
      comp2_draw_text_ellipsized(s, NULL, px, disp.y + 8, disp.width - 24u,
                                 CAPY_FONT_CAPTION, g_calc_prev, 0x007AAEB0u, 255u);
    }

    if (g_calc_error) kstrcpy(main_txt, sizeof(main_txt), "Erro");
    else calc_format_display(app->expr, main_txt, sizeof(main_txt));

    uint8_t role = CAPY_FONT_TITLE;
    uint32_t max_tw = disp.width > 28u ? disp.width - 28u : 48u;
    if (comp2_measure_text(role, main_txt) > max_tw) role = CAPY_FONT_HEADING;
    if (comp2_measure_text(role, main_txt) > max_tw) role = CAPY_FONT_BODY;
    uint32_t tw = comp2_measure_text(role, main_txt);
    uint32_t th = comp2_text_line_height(role);
    int32_t tx = disp.x + (int32_t)disp.width - 14 - (int32_t)tw;
    if (tx < disp.x + 12) tx = disp.x + 12;
    int32_t ty = disp.y + (int32_t)disp.height - (int32_t)th - 10;
    comp2_draw_text_ellipsized(s, NULL, tx, ty, max_tw, role, main_txt,
                               g_calc_error ? 0x00FF8A94u : 0x00F2FBF9u, 255u);
  }

  /* Compact utility pill row (C, Backspace, %) + 4x4 glass keypad */
  for (int i = 0; i < CALC_TOTAL_KEYS; ++i) {
    struct gui_rect kr;
    calc_key_rect(sw, sh, i, &kr);
    int hov = (g_calc_hover == i), prs = (g_calc_press == i);
    char act = k_aguas_actions[i][0];
    int is_digit = (act >= '0' && act <= '9');
    int is_eq = (act == '=');
    int is_util = (i >= 16);
    uint32_t r = is_util ? 9u : 12u;
    uint32_t top, bot, rim, fg;
    uint8_t rim_a, sheen_a;

    if (is_eq) {
      top = prs ? 0x000E9B53u : (hov ? 0x0024DC7Fu : 0x0014C66Cu);
      bot = prs ? 0x00097A40u : (hov ? 0x0013B863u : 0x000CA456u);
      rim = 0x0078FFB8u; rim_a = 185u; sheen_a = 95u; fg = 0x00FFFFFFu;
    } else if (is_digit) {
      top = prs ? 0x00156348u : (hov ? 0x00289A74u : 0x001F8362u);
      bot = prs ? 0x000F4B37u : (hov ? 0x001B7A5Bu : 0x0014664Bu);
      rim = 0x004EC49Cu; rim_a = 140u; sheen_a = 72u; fg = 0x00F2FBF9u;
    } else {
      top = prs ? 0x00112226u : (hov ? 0x0027484Fu : 0x001D373Cu);
      bot = prs ? 0x000B171Au : (hov ? 0x001B363Cu : 0x0014282Du);
      rim = (is_util && act == 'C' && hov) ? 0x00E07A7Au : 0x00446C74u;
      rim_a = 150u; sheen_a = 48u;
      fg = (is_util && act == 'C' && hov) ? 0x00FFD0D0u : 0x00E8F6F5u;
    }

    comp2_fill_rounded_rect_vgrad(s, NULL, &kr, r, top, bot, 255u);
    comp2_draw_glass_rim(s, NULL, &kr, r, rim, rim_a, sheen_a);

    uint8_t frole = is_util ? CAPY_FONT_BODY : CAPY_FONT_HEADING;
    uint32_t gw = comp2_measure_text(frole, k_aguas_glyphs[i]);
    uint32_t gh = comp2_text_line_height(frole);
    int32_t gx = kr.x + ((int32_t)kr.width - (int32_t)gw) / 2;
    int32_t gy = kr.y + ((int32_t)kr.height - (int32_t)gh) / 2 + (prs ? 1 : 0);
    comp2_draw_text(s, NULL, gx, gy, frole, k_aguas_glyphs[i], fg, 255u);
  }
}

void calculator_paint(struct calculator_app *app) {
  if (!app || !app->window) return;
  if (calc_is_aguas()) {
    calc_paint_aguas(app);
    return;
  }
#if defined(CAPYOS_HAVE_CAPYUI_WIDGET)
  if (calculator_render_display_list(app) == 0) return;
#endif
  struct gui_surface *s = &app->window->surface;
  const struct gui_theme_palette *theme = compositor_theme();
  struct gui_rect full = {0, 0, s->width, s->height};
  comp2_fill_rect_alpha(s, NULL, &full, theme->window_bg, 255u);
  if (app->display) widget_paint(app->display, s);
  for (int i = 0; i < 16; i++) {
    if (app->buttons[i]) widget_paint(app->buttons[i], s);
  }
}
