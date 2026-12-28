#include "apps/text_editor.h"
#include "internal/file_manager_internal.h"
#include "../file_activity.h"
#include "internal/text_editor_save_dialog.h"
#include "gui/compositor.h"
#include "gui/compositor_assets_ids.h"
#include "gui/compositor_v2.h"
#include "gui/font.h"
#include "drivers/input/keyboard_compose.h"
#include "drivers/input/keyboard_layout.h"
#include "fs/vfs.h"
#include "lang/app_language.h"
#include "util/kstring.h"
#include "memory/kmem.h"
#include <stddef.h>
#include <stdint.h>
#if defined(CAPYOS_HAVE_CAPYUI_WIDGET)
#include "internal/app_display_list_bridge.h"
#endif

#define EDITOR_MAX_TABS     6
#define EDITOR_TAB_BUF_CAP  16384u
#define EDITOR_TOOLBAR_H    22
#define EDITOR_BTN_SAVE_X    4
#define EDITOR_BTN_SAVE_W   56
#define EDITOR_BTN_OPEN_X   64
#define EDITOR_BTN_OPEN_W   56

/* Aguas dark-glass layout (Refinamento-Layout/image4.png). */
#define ED_MENUBAR_H        30
#define ED_TOOLBAR_H        44
#define ED_TOP_H            (ED_MENUBAR_H + ED_TOOLBAR_H)
#define ED_STATUS_H         28
#define ED_GUTTER_W         44
#define ED_PAD_Y            10
#define ED_MENU_COUNT       5
#define ED_DROP_W           196
#define ED_DROP_ROW_H       28

enum ed_hz {
  ED_HZ_NONE = 0, ED_HZ_MENU, ED_HZ_SAVE, ED_HZ_OPEN,
  ED_HZ_TAB, ED_HZ_TAB_CLOSE, ED_HZ_NEW_TAB, ED_HZ_DROP
};

struct editor_tab_slot {
  char path[EDITOR_PATH_MAX];
  char content[EDITOR_TAB_BUF_CAP];
  int cursor_line, cursor_col, scroll_offset, modified;
};

struct ed_drop_entry {
  const char *label;
  const char *shortcut;
  uint16_t action;
};

static struct text_editor_app g_editor;
static int g_editor_open = 0;
static struct editor_tab_slot g_tabs[EDITOR_MAX_TABS];
static int g_tab_count = 0, g_active_tab = 0, g_untitled_seq = 1;
static int g_open_menu = -1, g_show_gutter = 1, g_select_all = 0;
static int g_hover_zone = ED_HZ_NONE, g_hover_idx = -1;
static int g_press_zone = ED_HZ_NONE, g_press_idx = -1;
static char g_status_notice[64];

#if defined(CAPYOS_HAVE_CAPYUI_WIDGET)
#define TEXT_EDITOR_DL_CMD_CAP 256u
#define TEXT_EDITOR_DL_TEXT_CAP 16384u
static struct capy_dl_cmd g_editor_dl_cmds[APP_DISPLAY_LIST_BRIDGE_FRAME_COUNT][TEXT_EDITOR_DL_CMD_CAP];
static char g_editor_dl_text[APP_DISPLAY_LIST_BRIDGE_FRAME_COUNT][TEXT_EDITOR_DL_TEXT_CAP];
static struct app_display_list_bridge g_editor_dl_bridge;
#endif

static const char *const k_menu_labels[ED_MENU_COUNT] = {
    "Arquivo", "Editar", "Exibir", "Janela", "Ajuda"
};

static int ed_is_aguas(void) { return comp2_theme()->shell_mode == CAPY_SHELL_AGUAS; }
static uint32_t ed_line_pitch(void) { uint32_t h = comp2_text_line_height(CAPY_FONT_BODY); return h < 18u ? 20u : (h + 4u); }
static void ed_notice(const char *m) { if (!m) g_status_notice[0] = '\0'; else kstrcpy(g_status_notice, sizeof(g_status_notice), m); }
static int ed_rect_hit(const struct gui_rect *r, int32_t x, int32_t y) {
  return x >= r->x && x < r->x + (int32_t)r->width && y >= r->y && y < r->y + (int32_t)r->height;
}

static const char *ed_basename(const char *path) {
  const char *base = path;
  if (!path || !path[0]) return "untitled.txt";
  for (; *path; ++path) if (*path == '/') base = path + 1;
  return base[0] ? base : "untitled.txt";
}

static void ed_parse_text(struct text_editor_app *app, const char *src, size_t len) {
  int col = 0;
  app->line_count = 0;
  for (size_t i = 0u; i < len && src[i] && app->line_count < EDITOR_MAX_LINES; ++i) {
    if (src[i] == '\r') continue;
    if (src[i] == '\n' || col >= EDITOR_LINE_MAX - 1) {
      app->lines[app->line_count++][col] = '\0';
      col = 0;
    } else {
      app->lines[app->line_count][col++] = src[i];
    }
  }
  if (app->line_count < EDITOR_MAX_LINES && (col > 0 || app->line_count == 0))
    app->lines[app->line_count++][col] = '\0';
  if (app->line_count <= 0) { app->line_count = 1; app->lines[0][0] = '\0'; }
}

static void ed_load_vfs(struct text_editor_app *app, const char *path) {
  app->line_count = 1;
  app->lines[0][0] = '\0';
  app->cursor_line = app->cursor_col = app->scroll_offset = app->modified = 0;
  kstrcpy(app->path, EDITOR_PATH_MAX, (path && path[0]) ? path : "untitled.txt");
  if (!path || !path[0]) return;
  struct file *f = vfs_open(path, 0x1);
  if (!f) return;
  char buf[4096];
  long rd = vfs_read(f, buf, sizeof(buf) - 1);
  vfs_close(f);
  if (rd >= 0) file_activity_note(path, FILE_OPENED);
  if (rd > 0) { buf[rd] = '\0'; ed_parse_text(app, buf, (size_t)rd); }
}

static void ed_tab_store(const struct text_editor_app *app, int idx) {
  if (!app || idx < 0 || idx >= EDITOR_MAX_TABS) return;
  struct editor_tab_slot *t = &g_tabs[idx];
  kstrcpy(t->path, sizeof(t->path), app->path);
  t->cursor_line = app->cursor_line; t->cursor_col = app->cursor_col;
  t->scroll_offset = app->scroll_offset; t->modified = app->modified;
  size_t pos = 0u;
  for (int i = 0; i < app->line_count && pos + 2u < EDITOR_TAB_BUF_CAP; ++i) {
    const char *ln = app->lines[i];
    for (size_t k = 0u; ln[k] && pos + 2u < EDITOR_TAB_BUF_CAP; ++k) t->content[pos++] = ln[k];
    if (i + 1 < app->line_count && pos + 2u < EDITOR_TAB_BUF_CAP) t->content[pos++] = '\n';
  }
  t->content[pos] = '\0';
}

static void ed_tab_load(struct text_editor_app *app, int idx) {
  if (!app || idx < 0 || idx >= EDITOR_MAX_TABS) return;
  const struct editor_tab_slot *t = &g_tabs[idx];
  kstrcpy(app->path, EDITOR_PATH_MAX, t->path[0] ? t->path : "untitled.txt");
  ed_parse_text(app, t->content, kstrlen(t->content));
  app->cursor_line = t->cursor_line >= app->line_count ? app->line_count - 1 :
                     (t->cursor_line < 0 ? 0 : t->cursor_line);
  int cur_len = (int)kstrlen(app->lines[app->cursor_line]);
  app->cursor_col = t->cursor_col > cur_len ? cur_len : (t->cursor_col < 0 ? 0 : t->cursor_col);
  app->scroll_offset = (t->scroll_offset >= app->line_count || t->scroll_offset < 0) ? 0 : t->scroll_offset;
  app->modified = t->modified;
}

static void ed_tab_switch(struct text_editor_app *app, int idx) {
  if (!app || idx < 0 || idx >= g_tab_count || idx == g_active_tab) return;
  ed_tab_store(app, g_active_tab);
  g_active_tab = idx;
  ed_tab_load(app, idx);
  g_select_all = 0; g_open_menu = -1; ed_notice(NULL);
}

static void ed_tab_new(struct text_editor_app *app, const char *path) {
  if (!app) return;
  if (g_tab_count >= EDITOR_MAX_TABS) { ed_notice("Limite de 6 abas atingido"); return; }
  if (g_tab_count > 0) ed_tab_store(app, g_active_tab);
  int idx = g_tab_count++;
  kmemzero(&g_tabs[idx], sizeof(g_tabs[idx]));
  g_active_tab = idx;
  if (path && path[0]) {
    ed_load_vfs(app, path);
  } else {
    char name[32];
    if (g_untitled_seq <= 1) kstrcpy(name, sizeof(name), "untitled.txt");
    else {
      kstrcpy(name, sizeof(name), "untitled-");
      kbuf_append_u32(name, sizeof(name), (uint32_t)g_untitled_seq);
      kbuf_append(name, sizeof(name), ".txt");
    }
    g_untitled_seq++;
    ed_load_vfs(app, NULL);
    kstrcpy(app->path, EDITOR_PATH_MAX, name);
  }
  ed_tab_store(app, idx);
  g_select_all = 0; g_open_menu = -1; ed_notice(NULL);
}

static void ed_tab_close(struct text_editor_app *app, int idx) {
  if (!app || idx < 0 || idx >= g_tab_count) return;
  g_open_menu = -1; g_select_all = 0;
  if (g_tab_count <= 1) {
    ed_load_vfs(app, NULL); ed_tab_store(app, 0); g_active_tab = 0;
    ed_notice("Documento limpo");
    return;
  }
  if (idx != g_active_tab) ed_tab_store(app, g_active_tab);
  for (int i = idx; i < g_tab_count - 1; ++i) g_tabs[i] = g_tabs[i + 1];
  g_tab_count--;
  kmemzero(&g_tabs[g_tab_count], sizeof(g_tabs[g_tab_count]));
  if (g_active_tab >= g_tab_count) g_active_tab = g_tab_count - 1;
  else if (idx < g_active_tab) g_active_tab--;
  ed_tab_load(app, g_active_tab);
  ed_notice(NULL);
}

static void ed_ensure_visible(struct text_editor_app *app) {
  if (!app || !app->window) return;
  int32_t bh = (int32_t)app->window->surface.height -
               (ed_is_aguas() ? (ED_TOP_H + ED_STATUS_H + ED_PAD_Y) : (EDITOR_TOOLBAR_H + 20));
  int32_t lh = ed_is_aguas() ? (int32_t)ed_line_pitch() : 16;
  int vis = bh > lh ? (int)(bh / lh) : 1;
  if (app->cursor_line < app->scroll_offset) app->scroll_offset = app->cursor_line;
  if (app->cursor_line >= app->scroll_offset + vis) app->scroll_offset = app->cursor_line - vis + 1;
  if (app->scroll_offset < 0) app->scroll_offset = 0;
}

static void ed_clear_doc(struct text_editor_app *app) {
  app->line_count = 1; app->lines[0][0] = '\0';
  app->cursor_line = app->cursor_col = app->scroll_offset = 0;
  app->modified = 1; g_select_all = 0;
}

static int ed_menu_items(int m, const struct ed_drop_entry **out) {
  static const struct ed_drop_entry mf[] = {{"Nova aba","Ctrl+N",101},{"Abrir...","Ctrl+O",102},{"Salvar","Ctrl+S",103},{"Salvar como...","",105},{"Fechar aba","Ctrl+W",104}};
  static const struct ed_drop_entry me[] = {{"Selecionar tudo","Ctrl+A",201},{"Duplicar linha","",202},{"Apagar linha","Ctrl+D",203},{"Limpar texto","",204}};
  static const struct ed_drop_entry mv[] = {{"Alternar linhas","",301},{"Ir para o topo","Home",302},{"Ir para o fim","End",303}};
  static const struct ed_drop_entry mw[] = {{"Pr\xc3\xb3" "xima aba","",401},{"Aba anterior","",402},{"Minimizar","",403}};
  static const struct ed_drop_entry mh[] = {{"Atalhos de teclado","",501},{"Sobre o Editor","",502}};
  static const struct ed_drop_entry *const tbl[ED_MENU_COUNT] = {mf, me, mv, mw, mh};
  static const int cnt[ED_MENU_COUNT] = {5, 4, 3, 3, 2};
  if (m < 0 || m >= ED_MENU_COUNT) { *out = NULL; return 0; }
  *out = tbl[m]; return cnt[m];
}

static void ed_on_saved(struct text_editor_app *app, const char *saved_path) {
  if (!app || !saved_path) return;
  file_activity_note(saved_path, FILE_CHANGED);
  kstrcpy(app->path, EDITOR_PATH_MAX, saved_path);
  app->modified = 0;
  if (app == &g_editor && g_active_tab >= 0 && g_active_tab < g_tab_count) {
    kstrcpy(g_tabs[g_active_tab].path, EDITOR_PATH_MAX, saved_path);
    g_tabs[g_active_tab].modified = 0;
  }
  ed_notice("Salvo");
}

static int ed_pick_accept(const char *path) {
  if (g_tab_count >= EDITOR_MAX_TABS) return -1;
  text_editor_open(path);
  return 0;
}
static void ed_pick_file(struct text_editor_app *app) {
  if (comp2_theme()->shell_mode != CAPY_SHELL_AGUAS) { file_manager_open(); return; }
  fm_picker_start(app->window, FM_OPEN, fm_initial_path(), NULL, ed_pick_accept);
}
static void ed_run_action(struct text_editor_app *app, uint16_t act) {
  g_open_menu = -1;
  if (!app || fm_picker_focus(app->window)) return;
  if (act == 101) ed_tab_new(app, NULL);
  else if (act == 102) ed_pick_file(app);
  else if (act == 103) text_editor_save(app);
  else if (act == 104) ed_tab_close(app, g_active_tab);
  else if (act == 105) ed_save_dialog_open(app, ed_on_saved);
  else if (act == 201) { g_select_all = 1; ed_notice("Tudo selecionado"); }
  else if (act == 202 && app->line_count < EDITOR_MAX_LINES) {
    for (int i = app->line_count; i > app->cursor_line + 1; --i)
      kstrcpy(app->lines[i], EDITOR_LINE_MAX, app->lines[i - 1]);
    kstrcpy(app->lines[app->cursor_line + 1], EDITOR_LINE_MAX, app->lines[app->cursor_line]);
    app->line_count++; app->cursor_line++; app->modified = 1;
  } else if (act == 203) {
    if (g_select_all) ed_clear_doc(app);
    else if (app->line_count > 1) {
      for (int i = app->cursor_line; i < app->line_count - 1; ++i)
        kstrcpy(app->lines[i], EDITOR_LINE_MAX, app->lines[i + 1]);
      app->line_count--;
      if (app->cursor_line >= app->line_count) app->cursor_line = app->line_count - 1;
      app->cursor_col = 0; app->modified = 1;
    } else { app->lines[0][0] = '\0'; app->cursor_col = 0; app->modified = 1; }
  } else if (act == 204) ed_clear_doc(app);
  else if (act == 301) g_show_gutter = !g_show_gutter;
  else if (act == 302) { app->cursor_line = app->cursor_col = app->scroll_offset = 0; }
  else if (act == 303) {
    app->cursor_line = app->line_count > 0 ? app->line_count - 1 : 0;
    app->cursor_col = (int)kstrlen(app->lines[app->cursor_line]);
    ed_ensure_visible(app);
  } else if (act == 401 && g_tab_count > 1) ed_tab_switch(app, (g_active_tab + 1) % g_tab_count);
  else if (act == 402 && g_tab_count > 1) ed_tab_switch(app, (g_active_tab + g_tab_count - 1) % g_tab_count);
  else if (act == 403 && app->window) compositor_minimize_window(app->window->id);
  else if (act == 501) ed_notice("Ctrl+S Salvar | Ctrl+N Aba | Ctrl+W Fechar | Ctrl+A Tudo");
  else if (act == 502) ed_notice("Editor de Texto CapyOS \xc2\xb7 \xc3\x81" "guas do Brasil");
}

static void ed_menu_rect(int idx, struct gui_rect *r) {
  int32_t x = 10;
  for (int i = 0; i < idx && i < ED_MENU_COUNT; ++i)
    x += (int32_t)comp2_measure_text(CAPY_FONT_BODY, k_menu_labels[i]) + 20;
  r->x = x; r->y = 4;
  r->width = comp2_measure_text(CAPY_FONT_BODY, k_menu_labels[idx]) + 16u;
  r->height = 22u;
}

static void ed_tab_layout(uint32_t sw, int idx, struct gui_rect *tr, struct gui_rect *cr) {
  int count = g_tab_count > 0 ? g_tab_count : 1;
  int32_t avail = (int32_t)sw - 252, tw = 156;
  if (avail < 96) avail = 96;
  if (count * (tw + 6) > avail) { tw = (avail / count) - 6; if (tw < 48) tw = 48; }
  int32_t tx = 206 + idx * (tw + 6);
  if (tr) {
    tr->x = tx; tr->y = (idx == g_active_tab) ? 37 : 39;
    tr->width = (uint32_t)tw; tr->height = (idx == g_active_tab) ? 31u : 28u;
  }
  if (cr) { cr->x = tx + tw - 24; cr->y = 43; cr->width = 18u; cr->height = 18u; }
}

static void ed_new_tab_rect(uint32_t sw, struct gui_rect *r) {
  struct gui_rect last;
  ed_tab_layout(sw, (g_tab_count > 0 ? g_tab_count : 1) - 1, &last, NULL);
  r->x = last.x + (int32_t)last.width + 6; r->y = 37; r->width = 30u; r->height = 30u;
}

static int ed_hit_aguas(uint32_t sw, int32_t lx, int32_t ly, int *out_idx) {
  if (out_idx) *out_idx = -1;
  if (g_open_menu >= 0) {
    const struct ed_drop_entry *items = NULL;
    int cnt = ed_menu_items(g_open_menu, &items);
    struct gui_rect mr; ed_menu_rect(g_open_menu, &mr);
    struct gui_rect dr = {mr.x, ED_MENUBAR_H + 2, ED_DROP_W, (uint32_t)(cnt * ED_DROP_ROW_H + 8)};
    if (dr.x + (int32_t)dr.width > (int32_t)sw - 6) dr.x = (int32_t)sw - (int32_t)dr.width - 6;
    if (ed_rect_hit(&dr, lx, ly)) {
      int row = (ly - (dr.y + 4)) / ED_DROP_ROW_H;
      if (row >= 0 && row < cnt) { if (out_idx) *out_idx = row; return ED_HZ_DROP; }
      return ED_HZ_NONE;
    }
  }
  if (ly >= 0 && ly < ED_MENUBAR_H) {
    for (int i = 0; i < ED_MENU_COUNT; ++i) {
      struct gui_rect mr; ed_menu_rect(i, &mr);
      if (ed_rect_hit(&mr, lx, ly)) { if (out_idx) *out_idx = i; return ED_HZ_MENU; }
    }
    return ED_HZ_NONE;
  }
  if (ly >= ED_MENUBAR_H && ly < ED_TOP_H) {
    struct gui_rect sv = {12, 37, 88u, 30u}, op = {108, 37, 78u, 30u};
    if (ed_rect_hit(&sv, lx, ly)) return ED_HZ_SAVE;
    if (ed_rect_hit(&op, lx, ly)) return ED_HZ_OPEN;
    int count = g_tab_count > 0 ? g_tab_count : 1;
    for (int i = 0; i < count; ++i) {
      struct gui_rect tr, cr; ed_tab_layout(sw, i, &tr, &cr);
      if (ed_rect_hit(&cr, lx, ly)) { if (out_idx) *out_idx = i; return ED_HZ_TAB_CLOSE; }
      if (ed_rect_hit(&tr, lx, ly)) { if (out_idx) *out_idx = i; return ED_HZ_TAB; }
    }
    if (g_tab_count < EDITOR_MAX_TABS) {
      struct gui_rect nt; ed_new_tab_rect(sw, &nt);
      if (nt.x + (int32_t)nt.width <= (int32_t)sw - 6 && ed_rect_hit(&nt, lx, ly))
        return ED_HZ_NEW_TAB;
    }
  }
  return ED_HZ_NONE;
}

static void text_editor_cleanup(void) {
  if (g_editor.window) fm_picker_detach(g_editor.window);
  ed_save_dialog_close();
  g_editor.window = NULL;
  g_editor_open = g_select_all = g_tab_count = g_active_tab = 0;
  g_open_menu = -1; g_untitled_seq = 1;
  g_hover_zone = g_press_zone = ED_HZ_NONE; g_hover_idx = g_press_idx = -1;
  g_status_notice[0] = '\0';
#if defined(CAPYOS_HAVE_CAPYUI_WIDGET)
  app_display_list_bridge_reset(&g_editor_dl_bridge);
#endif
}

static void text_editor_on_close(struct gui_window *win) { (void)win; text_editor_cleanup(); }
static void text_editor_window_paint(struct gui_window *win) { if (win && win->user_data) text_editor_paint((struct text_editor_app *)win->user_data); }
static void text_editor_window_resize(struct gui_window *win, uint32_t w, uint32_t h) {
  (void)w; (void)h;
  if (!win || !win->user_data) return;
#if defined(CAPYOS_HAVE_CAPYUI_WIDGET)
  app_display_list_bridge_reset(&g_editor_dl_bridge);
#endif
  ed_ensure_visible(win->user_data);
  text_editor_paint((struct text_editor_app *)win->user_data);
}

static void text_editor_window_key(struct gui_window *win, uint32_t keycode, uint8_t mods) {
  if (!win || !win->user_data || fm_picker_focus(win)) return;
  struct text_editor_app *app = (struct text_editor_app *)win->user_data;
  if (ed_save_dialog_is_open()) {
    (void)ed_save_dialog_handle_key(app, keycode, (keycode < 0x100u) ? (char)keycode : 0);
    compositor_invalidate(win->id); return;
  }
  if (keycode == 27u) { g_open_menu = -1; g_select_all = 0; return; }
  if (keycode == 0x13u || ((mods & 1) && (keycode == 's' || keycode == 'S'))) { text_editor_save(app); return; }
  if (keycode == 0x0Eu || ((mods & 1) && (keycode == 'n' || keycode == 'N'))) { ed_tab_new(app, NULL); return; }
  if (keycode == 0x0Fu || ((mods & 1) && (keycode == 'o' || keycode == 'O'))) { ed_pick_file(app); return; }
  if (keycode == 0x17u || ((mods & 1) && (keycode == 'w' || keycode == 'W'))) { ed_tab_close(app, g_active_tab); return; }
  if (keycode == 0x01u || ((mods & 1) && (keycode == 'a' || keycode == 'A'))) { g_select_all = 1; ed_notice("Tudo selecionado"); return; }
  if (keycode == 0x04u || ((mods & 1) && (keycode == 'd' || keycode == 'D'))) { ed_run_action(app, 203); return; }
  g_open_menu = -1;
  char ch = (keycode < 0x100u) ? (char)keycode : 0;
  if (g_select_all && (ch == '\b' || keycode == KEY_DELETE || ((uint8_t)ch >= 32u && (uint8_t)ch != 127u) || ch == '\n' || ch == '\r')) {
    ed_clear_doc(app);
    if (ch == '\b' || keycode == KEY_DELETE) return;
  } else if (g_select_all) { g_select_all = 0; }
  ed_notice(NULL); text_editor_handle_key(app, keycode, ch); ed_ensure_visible(app);
}

static void text_editor_window_scroll(struct gui_window *win, int32_t delta) {
  if (!win || !win->user_data) return;
  struct text_editor_app *app = (struct text_editor_app *)win->user_data;
  if (delta > 0 && app->scroll_offset > 0) app->scroll_offset -= (delta > app->scroll_offset) ? app->scroll_offset : delta;
  else if (delta < 0 && app->scroll_offset < app->line_count - 1) app->scroll_offset += (-delta);
  if (app->scroll_offset >= app->line_count && app->line_count > 0) app->scroll_offset = app->line_count - 1;
}

static enum comp_cursor_kind text_editor_on_cursor(struct gui_window *win, int32_t lx, int32_t ly) {
  if (!win || ed_save_dialog_is_open()) return COMP_CURSOR_ARROW;
  if (!ed_is_aguas()) return (ly >= EDITOR_TOOLBAR_H) ? COMP_CURSOR_TEXT : COMP_CURSOR_ARROW;
  int idx = -1;
  if (ed_hit_aguas(win->surface.width, lx, ly, &idx) != ED_HZ_NONE) return COMP_CURSOR_HAND;
  int32_t gw = g_show_gutter ? ED_GUTTER_W : 0;
  return (ly >= ED_TOP_H && ly < (int32_t)win->surface.height - ED_STATUS_H && lx >= gw) ? COMP_CURSOR_TEXT : COMP_CURSOR_ARROW;
}

static void text_editor_window_hover(struct gui_window *win, int32_t lx, int32_t ly) {
  if (!win) return;
  if (ed_save_dialog_is_open()) {
    if (ed_save_dialog_handle_hover(win->surface.width, win->surface.height, lx, ly)) compositor_invalidate(win->id);
    return;
  }
  if (!ed_is_aguas()) return;
  int idx = -1, hz = ed_hit_aguas(win->surface.width, lx, ly, &idx);
  if (g_open_menu >= 0 && hz == ED_HZ_MENU && idx >= 0 && idx != g_open_menu) {
    g_open_menu = idx; g_hover_zone = hz; g_hover_idx = idx; compositor_invalidate(win->id); return;
  }
  if (hz != g_hover_zone || idx != g_hover_idx) { g_hover_zone = hz; g_hover_idx = idx; compositor_invalidate(win->id); }
}

static void ed_click_canvas(struct text_editor_app *app, int32_t lx, int32_t ly) {
  int32_t gw = g_show_gutter ? ED_GUTTER_W : 0;
  int row = app->scroll_offset + (ly - (ED_TOP_H + ED_PAD_Y)) / (int32_t)ed_line_pitch();
  if (row < 0) row = 0;
  if (row >= app->line_count) row = app->line_count - 1;
  app->cursor_line = row;
  int32_t rel_x = lx - (gw + 14);
  if (rel_x <= 0) { app->cursor_col = 0; return; }
  const char *ln = app->lines[row];
  int len = (int)kstrlen(ln), best = len;
  char pref[EDITOR_LINE_MAX];
  for (int c = 0; c <= len; ++c) {
    kmemcpy(pref, ln, (size_t)c); pref[c] = '\0';
    if ((int32_t)comp2_measure_text(CAPY_FONT_BODY, pref) >= rel_x) { best = c; break; }
  }
  app->cursor_col = best;
}

static void text_editor_window_mouse(struct gui_window *win, int32_t x, int32_t y, uint8_t btns) {
  if (!win || !win->user_data || fm_picker_focus(win)) return;
  struct text_editor_app *app = (struct text_editor_app *)win->user_data;
  if (ed_save_dialog_is_open()) { (void)ed_save_dialog_handle_mouse(app, x, y, btns); compositor_invalidate(win->id); return; }
  if (!(btns & 0x01)) {
    if (g_press_zone != ED_HZ_NONE) { g_press_zone = ED_HZ_NONE; g_press_idx = -1; compositor_invalidate(win->id); }
    return;
  }
  if (!ed_is_aguas()) {
    if (y >= 2 && y < 20 && x >= EDITOR_BTN_SAVE_X && x < EDITOR_BTN_SAVE_X + EDITOR_BTN_SAVE_W) text_editor_save(app);
    else if (y >= 2 && y < 20 && x >= EDITOR_BTN_OPEN_X && x < EDITOR_BTN_OPEN_X + EDITOR_BTN_OPEN_W) ed_pick_file(app);
    return;
  }
  int idx = -1, hz = ed_hit_aguas(win->surface.width, x, y, &idx);
  g_press_zone = hz; g_press_idx = idx;
  if (hz == ED_HZ_DROP) {
    const struct ed_drop_entry *items = NULL; int cnt = ed_menu_items(g_open_menu, &items);
    if (items && idx >= 0 && idx < cnt) ed_run_action(app, items[idx].action);
    return;
  }
  if (hz == ED_HZ_MENU) { g_open_menu = (g_open_menu == idx) ? -1 : idx; return; }
  g_open_menu = -1;
  if (hz == ED_HZ_SAVE) text_editor_save(app);
  else if (hz == ED_HZ_OPEN) ed_pick_file(app);
  else if (hz == ED_HZ_TAB_CLOSE) ed_tab_close(app, idx);
  else if (hz == ED_HZ_TAB) ed_tab_switch(app, idx);
  else if (hz == ED_HZ_NEW_TAB) ed_tab_new(app, NULL);
  else if (y >= ED_TOP_H && y < (int32_t)win->surface.height - ED_STATUS_H) { g_select_all = 0; ed_click_canvas(app, x, y); }
}

void text_editor_open(const char *path) {
  const struct gui_theme_palette *theme = compositor_theme();
  uint8_t scale = compositor_ui_scale();
  if (g_editor_open && g_editor.window) {
    compositor_show_window(g_editor.window->id);
    compositor_focus_window(g_editor.window->id);
    if (path && path[0]) {
      ed_tab_store(&g_editor, g_active_tab);
      for (int i = 0; i < g_tab_count; ++i) {
        if (kstreq(g_tabs[i].path, path)) {
          ed_tab_switch(&g_editor, i);
          compositor_invalidate(g_editor.window->id);
          return;
        }
      }
      if (g_tab_count == 1 && !g_editor.modified && g_editor.line_count == 1 &&
          g_editor.lines[0][0] == '\0' && kstreq(g_editor.path, "untitled.txt")) {
        ed_load_vfs(&g_editor, path); ed_tab_store(&g_editor, 0);
      } else {
        ed_tab_new(&g_editor, path);
      }
      compositor_invalidate(g_editor.window->id);
    }
    return;
  }
  text_editor_cleanup();
  kmemzero(&g_editor, sizeof(g_editor));
  kmemzero(g_tabs, sizeof(g_tabs));
  g_editor.window = compositor_create_window("Text Editor", 100, 76,
                                             680u + 160u * (scale - 1u),
                                             440u + 120u * (scale - 1u));
  if (!g_editor.window) return;
  g_editor.window->bg_color = ed_is_aguas() ? 0x0009101Bu : theme->window_bg;
  g_editor.window->border_color = theme->window_border;
  g_editor.window->glass_style = CAPY_GLASS_DARK;
  g_editor.window->app_plaque_id = CAPY_PLAQUE_EDITOR;
  g_editor.window->user_data = &g_editor;
  g_editor.window->on_paint = text_editor_window_paint;
  g_editor.window->on_key = text_editor_window_key;
  g_editor.window->on_mouse = text_editor_window_mouse;
  g_editor.window->on_hover = text_editor_window_hover;
  g_editor.window->on_scroll = text_editor_window_scroll;
  g_editor.window->on_close = text_editor_on_close;
  g_editor.window->on_resize = text_editor_window_resize;
  g_editor.window->on_cursor_hint = text_editor_on_cursor;
  compositor_show_window(g_editor.window->id);
  compositor_focus_window(g_editor.window->id);
  g_editor_open = 1; g_show_gutter = 1;
  ed_tab_new(&g_editor, path);
}

void text_editor_save(struct text_editor_app *app) {
  if (!app) return;
  if (!ed_path_has_directory(app->path)) {
    ed_save_dialog_open(app, ed_on_saved);
    return;
  }
  if (ed_save_dialog_write_file(app, app->path) != 0) {
    ed_notice("Erro ao salvar");
    return;
  }
  ed_on_saved(app, app->path);
}

static void ed_merge_next(struct text_editor_app *app, int upper) {
  char *a = app->lines[upper], *b = app->lines[upper + 1];
  int alen = (int)kstrlen(a), blen = (int)kstrlen(b);
  if (alen + blen < EDITOR_LINE_MAX - 1) {
    for (int i = 0; i < blen; ++i) a[alen + i] = b[i];
    a[alen + blen] = '\0';
  }
  for (int i = upper + 1; i < app->line_count - 1; ++i)
    kstrcpy(app->lines[i], EDITOR_LINE_MAX, app->lines[i + 1]);
  app->line_count--; app->modified = 1;
}

void text_editor_handle_key(struct text_editor_app *app, uint32_t keycode, char ch) {
  if (!app) return;
  if (keycode == KEY_UP || keycode == KEY_DOWN || keycode == KEY_PGUP || keycode == KEY_PGDN) {
    app->cursor_line += (keycode == KEY_UP) ? -1 : (keycode == KEY_DOWN) ? 1 : (keycode == KEY_PGUP) ? -10 : 10;
    if (app->cursor_line < 0) app->cursor_line = 0;
    if (app->cursor_line >= app->line_count) app->cursor_line = app->line_count - 1;
    int len = (int)kstrlen(app->lines[app->cursor_line]);
    if (app->cursor_col > len) app->cursor_col = len;
    return;
  }
  if (keycode == KEY_LEFT) {
    char *ln = app->lines[app->cursor_line];
    if (app->cursor_col > 0) { app->cursor_col--; while (app->cursor_col > 0 && ((uint8_t)ln[app->cursor_col] & 0xC0u) == 0x80u) app->cursor_col--; }
    else if (app->cursor_line > 0) { app->cursor_line--; app->cursor_col = (int)kstrlen(app->lines[app->cursor_line]); }
    return;
  }
  if (keycode == KEY_RIGHT) {
    char *ln = app->lines[app->cursor_line]; int len = (int)kstrlen(ln);
    if (app->cursor_col < len) { app->cursor_col++; while (app->cursor_col < len && ((uint8_t)ln[app->cursor_col] & 0xC0u) == 0x80u) app->cursor_col++; }
    else if (app->cursor_line < app->line_count - 1) { app->cursor_line++; app->cursor_col = 0; }
    return;
  }
  if (keycode == KEY_HOME) { app->cursor_col = 0; return; }
  if (keycode == KEY_END) { app->cursor_col = (int)kstrlen(app->lines[app->cursor_line]); return; }
  if (keycode == KEY_DELETE) {
    char *ln = app->lines[app->cursor_line]; int len = (int)kstrlen(ln);
    if (app->cursor_col < len) {
      int end = app->cursor_col + 1;
      while (end < len && ((uint8_t)ln[end] & 0xC0u) == 0x80u) end++;
      int drop = end - app->cursor_col;
      for (int i = app->cursor_col; i + drop <= len; ++i) ln[i] = ln[i + drop];
      app->modified = 1;
    } else if (app->cursor_line < app->line_count - 1) ed_merge_next(app, app->cursor_line);
    return;
  }
  if (ch == '\b') {
    if (app->cursor_col > 0) {
      char *ln = app->lines[app->cursor_line]; int len = (int)kstrlen(ln);
      int st = app->cursor_col - 1;
      while (st > 0 && ((uint8_t)ln[st] & 0xC0u) == 0x80u) st--;
      int drop = app->cursor_col - st;
      for (int i = st; i + drop <= len; ++i) ln[i] = ln[i + drop];
      app->cursor_col = st; app->modified = 1;
    } else if (app->cursor_line > 0) {
      int prev_len = (int)kstrlen(app->lines[app->cursor_line - 1]);
      ed_merge_next(app, app->cursor_line - 1);
      app->cursor_line--; app->cursor_col = prev_len;
    }
    return;
  }
  if (ch == '\n' || ch == '\r') {
    if (app->line_count < EDITOR_MAX_LINES) {
      for (int i = app->line_count; i > app->cursor_line + 1; --i)
        kstrcpy(app->lines[i], EDITOR_LINE_MAX, app->lines[i - 1]);
      app->line_count++;
      char *cur = app->lines[app->cursor_line];
      kstrcpy(app->lines[app->cursor_line + 1], EDITOR_LINE_MAX, cur + app->cursor_col);
      cur[app->cursor_col] = '\0';
      app->cursor_line++; app->cursor_col = 0; app->modified = 1;
    }
    return;
  }
  if (ch == '\t') { text_editor_handle_key(app, 0u, ' '); text_editor_handle_key(app, 0u, ' '); return; }
  if (keycode < 0x100u && ch != 0) {
    char u8[4]; unsigned n = keyboard_compose_cp850_to_utf8((unsigned char)ch, u8);
    if (n > 0u) {
      char *ln = app->lines[app->cursor_line]; int len = (int)kstrlen(ln);
      if (len + (int)n < EDITOR_LINE_MAX - 1) {
        for (int i = len; i >= app->cursor_col; --i) ln[i + (int)n] = ln[i];
        for (unsigned k = 0u; k < n; ++k) ln[app->cursor_col + (int)k] = u8[k];
        app->cursor_col += (int)n; app->modified = 1;
      }
    }
  }
}

int text_editor_smoke_roundtrip(void) {
  struct text_editor_app *ed = &g_editor;
  kmemzero(ed, sizeof(*ed));
  ed->line_count = 1;
  text_editor_handle_key(ed, 0u, 'H');
  text_editor_handle_key(ed, 0u, 'i');
  if (ed->cursor_col != 2 || !kstreq(ed->lines[0], "Hi")) return 1;
  text_editor_handle_key(ed, 0u, '\b');
  if (ed->cursor_col != 1 || !kstreq(ed->lines[0], "H")) return 2;
  text_editor_handle_key(ed, 0u, '\n');
  if (ed->line_count != 2 || ed->cursor_line != 1 || ed->cursor_col != 0) return 3;
  return 0;
}

static void ed_fmt_ln_col(const struct text_editor_app *app, char *out, size_t cap) {
  out[0] = '\0';
  kbuf_append(out, cap, "Ln "); kbuf_append_u32(out, cap, (uint32_t)(app->cursor_line + 1));
  kbuf_append(out, cap, ", Col "); kbuf_append_u32(out, cap, (uint32_t)(app->cursor_col + 1));
}

static void ed_paint_aguas(struct text_editor_app *app) {
  struct gui_surface *s = &app->window->surface;
  uint32_t sw = s->width, sh = s->height, lh = ed_line_pitch();
  int32_t gw = g_show_gutter ? ED_GUTTER_W : 0, status_y = (int32_t)sh - ED_STATUS_H;

  /* 1. Menubar (H=30, #16212C) */
  struct gui_rect mb = {0, 0, sw, ED_MENUBAR_H}, msep = {0, ED_MENUBAR_H - 1, sw, 1u};
  comp2_fill_rect_alpha(s, NULL, &mb, 0x0016212Cu, 255u);
  comp2_fill_rect_alpha(s, NULL, &msep, 0x00243548u, 255u);
  for (int i = 0; i < ED_MENU_COUNT; ++i) {
    struct gui_rect mr; ed_menu_rect(i, &mr);
    int act = (g_open_menu == i), hov = (g_hover_zone == ED_HZ_MENU && g_hover_idx == i);
    if (act || hov) {
      comp2_fill_rounded_rect(s, NULL, &mr, 6u, act ? 0x00253A4Eu : 0x001E2F40u, 255u);
      comp2_stroke_rounded_rect(s, NULL, &mr, 6u, 1u, 0x003B556Eu, 190u);
    }
    comp2_draw_text(s, NULL, mr.x + 8, mr.y + 3, CAPY_FONT_BODY, k_menu_labels[i],
                    (act || hov) ? 0x00FFFFFFu : 0x00DCE7F2u, 255u);
  }

  /* 2. Toolbar (H=44, #0B131E): green Salvar, dark Abrir, |, multi-tab strip, [+] */
  struct gui_rect tb = {0, ED_MENUBAR_H, sw, ED_TOOLBAR_H}, tsep = {0, ED_TOP_H - 1, sw, 1u};
  struct gui_rect sv = {12, 37, 88u, 30u}, op = {108, 37, 78u, 30u}, dv = {196, 42, 1u, 20u};
  comp2_fill_rect_alpha(s, NULL, &tb, 0x000B131Eu, 255u);
  comp2_fill_rect_alpha(s, NULL, &tsep, 0x001E2E3Fu, 255u);
  {
    int hov = (g_hover_zone == ED_HZ_SAVE), prs = (g_press_zone == ED_HZ_SAVE);
    struct gui_rect fo = {sv.x + 12, sv.y + 8, 13u, 13u}, ft = {sv.x + 15, sv.y + 9, 6u, 4u};
    struct gui_rect fb = {sv.x + 14, sv.y + 15, 9u, 5u};
    comp2_fill_rounded_rect_vgrad(s, NULL, &sv, 10u,
        prs ? 0x00117E49u : (hov ? 0x0020BC72u : 0x0018A964u),
        prs ? 0x000D673Bu : (hov ? 0x00169E5Eu : 0x00128C52u), 255u);
    comp2_draw_glass_rim(s, NULL, &sv, 10u, 0x004CE098u, 130u, 65u);
    comp2_stroke_rounded_rect(s, NULL, &fo, 2u, 1u, 0x00FFFFFFu, 245u);
    comp2_fill_rect_alpha(s, NULL, &ft, 0x00FFFFFFu, 235u);
    comp2_stroke_rounded_rect(s, NULL, &fb, 1u, 1u, 0x00FFFFFFu, 235u);
    comp2_draw_text(s, NULL, sv.x + 32, sv.y + 7, CAPY_FONT_BODY, APP_T("Salvar", "Save", "Guardar"), 0x00FFFFFFu, 255u);
  }
  {
    int hov = (g_hover_zone == ED_HZ_OPEN), prs = (g_press_zone == ED_HZ_OPEN);
    comp2_fill_rounded_rect(s, NULL, &op, 10u, prs ? 0x0014202Cu : (hov ? 0x0026384Bu : 0x001D2B3Au), 255u);
    comp2_stroke_rounded_rect(s, NULL, &op, 10u, 1u, hov ? 0x004E6B86u : 0x00354A60u, 225u);
    comp2_draw_icon(s, NULL, op.x + 11, op.y + 8, 14u, CAPY_ICON_FOLDER, 0x00DCE8F4u, 255u);
    comp2_draw_text(s, NULL, op.x + 31, op.y + 7, CAPY_FONT_BODY, APP_T("Abrir", "Open", "Abrir"), 0x00EEF5FAu, 255u);
  }
  comp2_fill_rect_alpha(s, NULL, &dv, 0x002E4155u, 255u);
  for (int i = 0, tcnt = g_tab_count > 0 ? g_tab_count : 1; i < tcnt; ++i) {
    struct gui_rect tr, cr; ed_tab_layout(sw, i, &tr, &cr);
    int act = (i == g_active_tab), hov = (g_hover_zone == ED_HZ_TAB && g_hover_idx == i);
    int chov = (g_hover_zone == ED_HZ_TAB_CLOSE && g_hover_idx == i);
    const char *tpath = act ? app->path : g_tabs[i].path;
    int tmod = act ? app->modified : g_tabs[i].modified;
    comp2_fill_rounded_rect(s, NULL, &tr, 10u, act ? 0x001E2B39u : (hov ? 0x001A2838u : 0x00131E2Au), 255u);
    comp2_stroke_rounded_rect(s, NULL, &tr, 10u, 1u, act ? 0x00384E64u : 0x00243648u, 220u);
    if (act) {
      struct gui_rect dk = {tr.x + 1, ED_TOP_H - 12, tr.width - 2u, 12u};
      struct gui_rect dl = {tr.x, ED_TOP_H - 12, 1u, 12u}, drs = {tr.x + (int32_t)tr.width - 1, ED_TOP_H - 12, 1u, 12u};
      comp2_fill_rect_alpha(s, NULL, &dk, 0x001E2B39u, 255u);
      comp2_fill_rect_alpha(s, NULL, &dl, 0x00384E64u, 220u);
      comp2_fill_rect_alpha(s, NULL, &drs, 0x00384E64u, 220u);
    }
    int compact = tr.width < 96u;
    if (!compact) comp2_draw_icon(s, NULL, tr.x + 10, tr.y + 8, 14u, CAPY_ICON_FILE_TEXT, act ? 0x00D8E8F6u : 0x00889EB4u, 255u);
    if (tmod) comp2_draw_circle_aa(s, NULL, tr.x + (compact ? 8 : 28), tr.y + 15, 3, 0x00F4B860u, 255u);
    int32_t tx = tr.x + (compact ? (tmod ? 14 : 6) : (tmod ? 35 : 29));
    uint32_t mw = tr.width - (uint32_t)(tx - tr.x + 25);
    comp2_draw_text_ellipsized(s, NULL, tx, tr.y + 7, mw, CAPY_FONT_BODY, ed_basename(tpath),
                               act ? 0x00F2F7FCu : 0x009DB2C6u, 255u);
    if (chov) comp2_fill_rounded_rect(s, NULL, &cr, 6u, 0x0033495Eu, 255u);
    comp2_draw_text(s, NULL, cr.x + 5, cr.y + 1, CAPY_FONT_BODY, "\xc3\x97", chov ? 0x00FFFFFFu : 0x008DA4BAu, 255u);
  }
  if (g_tab_count < EDITOR_MAX_TABS) {
    struct gui_rect nt; ed_new_tab_rect(sw, &nt);
    if (nt.x + (int32_t)nt.width <= (int32_t)sw - 6) {
      int hov = (g_hover_zone == ED_HZ_NEW_TAB), prs = (g_press_zone == ED_HZ_NEW_TAB);
      comp2_fill_rounded_rect(s, NULL, &nt, 9u, prs ? 0x00101A25u : (hov ? 0x0023364Au : 0x00172331u), 255u);
      comp2_stroke_rounded_rect(s, NULL, &nt, 9u, 1u, hov ? 0x0046617Au : 0x002E4156u, 210u);
      comp2_draw_icon(s, NULL, nt.x + 8, nt.y + 8, 14u, CAPY_ICON_PLUS, hov ? 0x00FFFFFFu : 0x00C6D7E8u, 255u);
    }
  }

  /* 3. Gutter (W=44, #111A24) + High-contrast canvas (#09101B) */
  int32_t body_h = status_y - ED_TOP_H;
  if (body_h < 16) body_h = 16;
  struct gui_rect clip = {0, ED_TOP_H, sw, (uint32_t)body_h};
  if (gw > 0) {
    struct gui_rect gr = {0, ED_TOP_H, (uint32_t)gw, (uint32_t)body_h};
    struct gui_rect gs = {gw - 1, ED_TOP_H, 1u, (uint32_t)body_h};
    comp2_fill_rect_alpha(s, &clip, &gr, 0x00111A24u, 255u);
    comp2_fill_rect_alpha(s, &clip, &gs, 0x001E2E3Fu, 255u);
  }
  struct gui_rect cv = {gw, ED_TOP_H, sw > (uint32_t)gw ? sw - (uint32_t)gw : 0u, (uint32_t)body_h};
  comp2_fill_rect_alpha(s, &clip, &cv, 0x0009101Bu, 255u);
  for (int i = app->scroll_offset, y = ED_TOP_H + ED_PAD_Y; i < app->line_count && y < status_y; ++i, y += (int32_t)lh) {
    if (g_select_all) {
      struct gui_rect sel = {gw + 8, y - 1, cv.width > 20u ? cv.width - 20u : 0u, lh};
      comp2_fill_rounded_rect(s, &clip, &sel, 4u, 0x001B4A66u, 195u);
    } else if (i == app->cursor_line) {
      struct gui_rect hl = {gw + 1, y - 1, cv.width > 2u ? cv.width - 2u : 0u, lh};
      comp2_fill_rect_alpha(s, &clip, &hl, 0x00101C2Cu, 165u);
    }
    if (gw > 0) {
      char num[12]; num[0] = '\0'; kbuf_append_u32(num, sizeof(num), (uint32_t)(i + 1));
      int32_t nx = gw - 12 - (int32_t)comp2_measure_text(CAPY_FONT_CAPTION, num);
      comp2_draw_text(s, &clip, nx < 4 ? 4 : nx, y + 2, CAPY_FONT_CAPTION, num,
                      (i == app->cursor_line) ? 0x00D8E8F6u : 0x007C92A8u, 255u);
    }
    comp2_draw_text(s, &clip, gw + 14, y, CAPY_FONT_BODY, app->lines[i], 0x00EEF5FAu, 255u);
    if (i == app->cursor_line) {
      char pref[EDITOR_LINE_MAX];
      int c = app->cursor_col, len = (int)kstrlen(app->lines[i]);
      if (c > len) c = len;
      if (c < 0) c = 0;
      kmemcpy(pref, app->lines[i], (size_t)c); pref[c] = '\0';
      struct gui_rect caret = {gw + 14 + (int32_t)comp2_measure_text(CAPY_FONT_BODY, pref),
                               y, 2u, lh > 4u ? lh - 3u : lh};
      comp2_fill_rect_alpha(s, &clip, &caret, 0x00FFFFFFu, 255u);
    }
  }
  int vis = body_h > (int32_t)lh ? (int)(body_h / (int32_t)lh) : 1;
  if (app->line_count > vis && body_h > 24) {
    uint32_t th = ((uint32_t)(body_h - 12) * (uint32_t)vis) / (uint32_t)app->line_count;
    if (th < 22u) th = 22u;
    int32_t max_off = app->line_count - vis;
    int32_t ty = ED_TOP_H + 6 + (max_off > 0 ? (int32_t)((((uint32_t)(body_h - 12) - th) * (uint32_t)app->scroll_offset) / (uint32_t)max_off) : 0);
    struct gui_rect sb = {(int32_t)sw - 7, ty, 4u, th};
    comp2_fill_rounded_rect(s, &clip, &sb, 2u, 0x00344C64u, 210u);
  }

  /* 4. Status Bar (H=28, #0C1622) */
  struct gui_rect st = {0, status_y, sw, ED_STATUS_H}, ssep = {0, status_y, sw, 1u};
  char lc[40]; ed_fmt_ln_col(app, lc, sizeof(lc));
  comp2_fill_rect_alpha(s, NULL, &st, 0x000C1622u, 255u);
  comp2_fill_rect_alpha(s, NULL, &ssep, 0x001E2E3Fu, 255u);
  comp2_draw_text(s, NULL, 14, status_y + 7, CAPY_FONT_CAPTION, lc, 0x00D8E4F0u, 255u);
  int32_t nx = 14 + (int32_t)comp2_measure_text(CAPY_FONT_CAPTION, lc) + 14;
  if (app->modified) {
    comp2_draw_circle_aa(s, NULL, nx, status_y + 14, 3, 0x00F4B860u, 255u);
    comp2_draw_text(s, NULL, nx + 8, status_y + 7, CAPY_FONT_CAPTION, "N\xc3\xa3" "o salvo", 0x00F4B860u, 255u);
  } else if (g_status_notice[0]) {
    comp2_draw_text_ellipsized(s, NULL, nx, status_y + 7, sw > (uint32_t)(nx + 180) ? sw - (uint32_t)(nx + 180) : 80u,
                               CAPY_FONT_CAPTION, g_status_notice, 0x0046E098u, 255u);
  }
  {
    const char *enc = "UTF-8", *kind = "Texto simples";
    int32_t kx = (int32_t)sw - 14 - (int32_t)comp2_measure_text(CAPY_FONT_CAPTION, kind);
    int32_t dx = kx - 12, ex = dx - 12 - (int32_t)comp2_measure_text(CAPY_FONT_CAPTION, enc);
    struct gui_rect dsep = {dx, status_y + 7, 1u, 14u};
    comp2_draw_text(s, NULL, ex, status_y + 7, CAPY_FONT_CAPTION, enc, 0x00B8CADBu, 255u);
    comp2_fill_rect_alpha(s, NULL, &dsep, 0x00374D63u, 255u);
    comp2_draw_text(s, NULL, kx, status_y + 7, CAPY_FONT_CAPTION, kind, 0x00B8CADBu, 255u);
  }

  /* 5. Open menubar dropdown overlay */
  if (g_open_menu >= 0) {
    const struct ed_drop_entry *items = NULL;
    int cnt = ed_menu_items(g_open_menu, &items);
    if (items && cnt > 0) {
      struct gui_rect mr; ed_menu_rect(g_open_menu, &mr);
      struct gui_rect dr = {mr.x, ED_MENUBAR_H + 2, ED_DROP_W, (uint32_t)(cnt * ED_DROP_ROW_H + 8)};
      if (dr.x + (int32_t)dr.width > (int32_t)sw - 6) dr.x = (int32_t)sw - (int32_t)dr.width - 6;
      comp2_fill_rounded_rect(s, NULL, &dr, 10u, 0x00152230u, 248u);
      comp2_draw_glass_rim(s, NULL, &dr, 10u, 0x004A6782u, 210u, 55u);
      for (int i = 0; i < cnt; ++i) {
        struct gui_rect rr = {dr.x + 4, dr.y + 4 + i * ED_DROP_ROW_H, dr.width - 8u, (uint32_t)(ED_DROP_ROW_H - 2)};
        int hov = (g_hover_zone == ED_HZ_DROP && g_hover_idx == i);
        if (hov) comp2_fill_rounded_rect(s, NULL, &rr, 6u, 0x001D4C48u, 255u);
        comp2_draw_text(s, NULL, rr.x + 10, rr.y + 5, CAPY_FONT_BODY, items[i].label,
                        hov ? 0x00FFFFFFu : 0x00DCE8F4u, 255u);
        if (items[i].shortcut[0]) {
          int32_t sx = rr.x + (int32_t)rr.width - 8 - (int32_t)comp2_measure_text(CAPY_FONT_CAPTION, items[i].shortcut);
          comp2_draw_text(s, NULL, sx, rr.y + 6, CAPY_FONT_CAPTION, items[i].shortcut,
                          hov ? 0x009AF5CCu : 0x007C95AEu, 255u);
        }
      }
    }
  }
  if (ed_save_dialog_is_open()) ed_save_dialog_paint(app);
}

#if defined(CAPYOS_HAVE_CAPYUI_WIDGET)
static int text_editor_emit_display_list(void *producer, struct capy_display_list *out) {
  struct text_editor_app *app = (struct text_editor_app *)producer;
  const struct font *f = font_default();
  const struct gui_theme_palette *th = compositor_theme();
  if (!app || !app->window || !out || !f) return -1;
  struct gui_surface *s = &app->window->surface;
  uint32_t gh = f->glyph_height;
  out->count = 0u; out->text_used = 0u;
  if (app_display_list_emit_rect(out, 0, 0, s->width, s->height, th->window_bg) != 0 ||
      app_display_list_emit_rect(out, EDITOR_BTN_SAVE_X, 2, EDITOR_BTN_SAVE_W, 18, th->accent) != 0 ||
      app_display_list_emit_text(out, EDITOR_BTN_SAVE_X + 6, 5, 50u, gh, APP_T("Salvar", "Save", "Guardar"), th->accent_text, 16u) != 0 ||
      app_display_list_emit_rect(out, EDITOR_BTN_OPEN_X, 2, EDITOR_BTN_OPEN_W, 18, th->accent_alt) != 0 ||
      app_display_list_emit_text(out, EDITOR_BTN_OPEN_X + 6, 5, 50u, gh, APP_T("Abrir", "Open", "Abrir"), th->accent_text, 16u) != 0 ||
      app_display_list_emit_text(out, 128, 4, s->width > 128u ? s->width - 128u : 0u, gh, app->path, th->text, 16u) != 0) return -1;
  for (int i = app->scroll_offset, y = EDITOR_TOOLBAR_H; i < app->line_count && y + (int32_t)gh < (int32_t)s->height; ++i, y += (int32_t)gh) {
    char lnum[12]; lnum[0] = '\0'; kbuf_append_u32(lnum, sizeof(lnum), (uint32_t)(i + 1));
    if (app_display_list_emit_text(out, 4, y, 32u, gh, lnum, th->text_muted, 16u) != 0 ||
        app_display_list_emit_text(out, 40, y, s->width > 40u ? s->width - 40u : 0u, gh, app->lines[i], th->text, 16u) != 0) return -1;
    if (i == app->cursor_line && app_display_list_emit_rect(out, 40 + app->cursor_col * (int32_t)f->glyph_width, y, 1u, gh, th->accent) != 0) return -1;
  }
  char st[40]; ed_fmt_ln_col(app, st, sizeof(st));
  return app_display_list_emit_text(out, 4, (int32_t)s->height - (int32_t)gh - 4, 160u, gh, st, th->text_muted, 16u);
}
#endif

void text_editor_paint(struct text_editor_app *app) {
  if (!app || !app->window) return;
  if (ed_is_aguas()) { ed_paint_aguas(app); return; }
#if defined(CAPYOS_HAVE_CAPYUI_WIDGET)
  if (!g_editor_dl_bridge.initialized)
    app_display_list_bridge_init(&g_editor_dl_bridge, g_editor_dl_cmds[0], g_editor_dl_cmds[1],
                                 TEXT_EDITOR_DL_CMD_CAP, g_editor_dl_text[0], g_editor_dl_text[1],
                                 TEXT_EDITOR_DL_TEXT_CAP);
  if (!ed_save_dialog_is_open() &&
      app_display_list_bridge_render_window(&g_editor_dl_bridge, app->window,
                                            text_editor_emit_display_list, app) == 0) return;
#endif
  struct gui_surface *s = &app->window->surface;
  const struct font *f = font_default();
  const struct gui_theme_palette *th = compositor_theme();
  if (!f) return;
  struct gui_rect full = {0, 0, s->width, s->height}, bs = {EDITOR_BTN_SAVE_X, 2, EDITOR_BTN_SAVE_W, 18}, bo = {EDITOR_BTN_OPEN_X, 2, EDITOR_BTN_OPEN_W, 18};
  comp2_fill_rect_alpha(s, NULL, &full, th->window_bg, 255u);
  comp2_fill_rect_alpha(s, NULL, &bs, th->accent, 255u);
  comp2_fill_rect_alpha(s, NULL, &bo, th->accent_alt, 255u);
  font_draw_string(s, f, bs.x + 6, 5, APP_T("Salvar", "Save", "Guardar"), th->accent_text);
  font_draw_string(s, f, bo.x + 6, 5, APP_T("Abrir", "Open", "Abrir"), th->accent_text);
  font_draw_string(s, f, 128, 4, app->path, th->text);
  for (int i = app->scroll_offset, y = EDITOR_TOOLBAR_H; i < app->line_count && y + (int32_t)f->glyph_height < (int32_t)s->height; ++i, y += (int32_t)f->glyph_height) {
    char lnum[12]; lnum[0] = '\0'; kbuf_append_u32(lnum, sizeof(lnum), (uint32_t)(i + 1));
    font_draw_string(s, f, 4, y, lnum, th->text_muted);
    font_draw_string(s, f, 40, y, app->lines[i], th->text);
    if (i == app->cursor_line) { struct gui_rect cr = {40 + app->cursor_col * (int32_t)f->glyph_width, y, 1u, f->glyph_height}; comp2_fill_rect_alpha(s, NULL, &cr, th->accent, 255u); }
  }
  char st[40]; ed_fmt_ln_col(app, st, sizeof(st));
  font_draw_string(s, f, 4, (int32_t)s->height - (int32_t)f->glyph_height - 4, st, th->text_muted);
  if (ed_save_dialog_is_open()) ed_save_dialog_paint(app);
}
