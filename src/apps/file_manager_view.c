/*
 * src/apps/file_manager_view.c
 *
 * Drawing primitives and the main paint routine for the file manage
 * window. Carved out of `src/apps/file_manager.c` at the 2026-05-15
 * refactor so each translation unit stays under the 900-line layout
 * limit.
 *
 * Public symbols owned here:
 *   - `file_manager_paint` (declared in `include/apps/file_manager.h`)
 *
 * Internal helpers exposed via `internal/file_manager_internal.h`:
 *   - `fm_row_height`, `fm_fit_text`, `fm_draw_fit`, `fm_fill_rect`
 *   - `fm_toolbar_layout`, `fm_paint_button`, `fm_row_at`
 *
 * All other concerns (lifecycle, ops, drag-and-drop) live in siste
 * files: `file_manager.c` and `file_manager_dnd.c`.
 */
#include "apps/file_manager.h"
#include "gui/compositor.h"
#include "gui/font.h"
#include "gui/compositor_v2.h"
#include "lang/app_language.h"
#include "util/kstring.h"

#include "internal/file_manager_internal.h"

#include <stddef.h>
#include <stdint.h>

int32_t fm_row_height(const struct font *f) {
  return f ? (int32_t)f->glyph_height + 4 : 20;
}

void fm_fit_text(const struct font *f, const char *src, uint32_t max_width,
                 char *out, size_t out_len) {
  size_t len = 0;
  size_t max_chars = 0;
  if (!out || out_len == 0) return;
  out[0] = '\0';
  if (!f || !src || !src[0]) return;
  if (f->glyph_width == 0 || max_width == 0) return;
  max_chars = max_width / f->glyph_width;
  if (max_chars == 0) return;
  if (max_chars >= out_len) max_chars = out_len - 1;
  while (src[len] && len < max_chars) {
    out[len] = src[len];
    ++len;
  }
  out[len] = '\0';
  /* Add ellipsis "..." if truncated */
  if (src[len] && max_chars >= 4) {
    size_t k = max_chars - 3;
    out[k++] = '.';
    out[k++] = '.';
    out[k++] = '.';
    out[k] = '\0';
  }
}

void fm_draw_fit(struct gui_surface *s, const struct font *f, int32_t x,
                 int32_t y, uint32_t max_width, const char *text,
                 uint32_t color) {
  char fitted[96];
  fm_fit_text(f, text, max_width, fitted, sizeof(fitted));
  if (fitted[0]) font_draw_string(s, f, x, y, fitted, color);
}

void fm_fill_rect(struct gui_surface *s, int32_t x, int32_t y, uint32_t w,
                  uint32_t h, uint32_t color) {
  if (!s) return;
  for (uint32_t r = 0; r < h; r++) {
    int32_t py = y + (int32_t)r;
    if (py < 0 || (uint32_t)py >= s->height) continue;
    uint32_t *line = (uint32_t *)((uint8_t *)s->pixels + (uint32_t)py * s->pitch);
    for (uint32_t c = 0; c < w; c++) {
      int32_t px = x + (int32_t)c;
      if (px < 0 || (uint32_t)px >= s->width) continue;
      line[px] = color;
    }
  }
}

void fm_toolbar_layout(uint32_t width, int32_t *out_x, int32_t *out_w,
                       int32_t *out_gap) {
  int32_t button_w = 28;
  int32_t gap = 5;
  int32_t toolbar_x = (int32_t)width - button_w * 6 - gap * 5 - 8;
  if (toolbar_x < 8) {
    button_w = (((int32_t)width - 16) - gap * 5) / 6;
    if (button_w < 22) button_w = 22;
    toolbar_x = 8;
  }
  if (out_x) *out_x = toolbar_x;
  if (out_w) *out_w = button_w;
  if (out_gap) *out_gap = gap;
}

enum fm_button_icon {
  FM_ICON_BACK = 0,
  FM_ICON_UP = 1,
  FM_ICON_NEW_FILE = 2,
  FM_ICON_NEW_FOLDER = 3,
  FM_ICON_REFRESH = 4,
  FM_ICON_DELETE = 5
};

static uint32_t fm_mix_color(uint32_t color, uint32_t target,
                             uint8_t amount) {
  int r = (int)((color >> 16) & 0xFFu);
  int g = (int)((color >> 8) & 0xFFu);
  int b = (int)(color & 0xFFu);
  int tr = (int)((target >> 16) & 0xFFu);
  int tg = (int)((target >> 8) & 0xFFu);
  int tb = (int)(target & 0xFFu);
  r += ((tr - r) * (int)amount) / 255;
  g += ((tg - g) * (int)amount) / 255;
  b += ((tb - b) * (int)amount) / 255;
  return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static void fm_icon_h(struct gui_surface *s, int32_t x, int32_t y,
                      int32_t w, uint32_t color) {
  fm_fill_rect(s, x, y, (uint32_t)w, 2u, color);
}

static void fm_icon_v(struct gui_surface *s, int32_t x, int32_t y,
                      int32_t h, uint32_t color) {
  fm_fill_rect(s, x, y, 2u, (uint32_t)h, color);
}

static void fm_icon_box(struct gui_surface *s, int32_t x, int32_t y,
                        int32_t w, int32_t h, uint32_t color) {
  fm_icon_h(s, x, y, w, color);
  fm_icon_h(s, x, y + h - 2, w, color);
  fm_icon_v(s, x, y, h, color);
  fm_icon_v(s, x + w - 2, y, h, color);
}

static void fm_draw_button_icon(struct gui_surface *s, int32_t x, int32_t y,
                                int32_t w, uint32_t color,
                                enum fm_button_icon icon) {
  int32_t cx = x + w / 2;
  int32_t cy = y + FM_BUTTON_H / 2;
  if (!s) return;
  if (icon == FM_ICON_BACK) {
    fm_icon_h(s, cx - 6, cy - 1, 12, color);
    fm_fill_rect(s, cx - 6, cy - 2, 2u, 2u, color);
    fm_fill_rect(s, cx - 4, cy - 4, 2u, 2u, color);
    fm_fill_rect(s, cx - 2, cy - 6, 2u, 2u, color);
    fm_fill_rect(s, cx - 4, cy + 1, 2u, 2u, color);
    fm_fill_rect(s, cx - 2, cy + 3, 2u, 2u, color);
  } else if (icon == FM_ICON_UP) {
    fm_icon_v(s, cx - 1, cy - 5, 12, color);
    fm_icon_h(s, cx - 6, cy - 1, 12, color);
    fm_fill_rect(s, cx - 5, cy - 3, 3u, 2u, color);
    fm_fill_rect(s, cx + 2, cy - 3, 3u, 2u, color);
  } else if (icon == FM_ICON_NEW_FILE) {
    fm_icon_box(s, cx - 7, cy - 7, 10, 14, color);
    fm_icon_h(s, cx - 5, cy - 3, 6, color);
    fm_icon_h(s, cx - 5, cy + 1, 5, color);
    fm_icon_h(s, cx + 3, cy, 8, color);
    fm_icon_v(s, cx + 6, cy - 3, 8, color);
  } else if (icon == FM_ICON_NEW_FOLDER) {
    fm_icon_h(s, cx - 8, cy - 5, 7, color);
    fm_icon_v(s, cx - 8, cy - 5, 4, color);
    fm_icon_box(s, cx - 8, cy - 2, 16, 10, color);
    fm_icon_h(s, cx - 2, cy + 2, 8, color);
    fm_icon_v(s, cx + 1, cy - 1, 8, color);
  } else if (icon == FM_ICON_REFRESH) {
    fm_icon_h(s, cx - 4, cy - 6, 8, color);
    fm_icon_v(s, cx - 7, cy - 3, 6, color);
    fm_icon_h(s, cx - 5, cy + 5, 9, color);
    fm_icon_v(s, cx + 5, cy - 2, 6, color);
    fm_fill_rect(s, cx + 3, cy - 7, 4u, 2u, color);
    fm_fill_rect(s, cx + 5, cy - 5, 2u, 4u, color);
    fm_fill_rect(s, cx - 8, cy + 3, 2u, 4u, color);
    fm_fill_rect(s, cx - 8, cy + 5, 4u, 2u, color);
  } else {
    fm_icon_h(s, cx - 7, cy - 5, 14, color);
    fm_icon_h(s, cx - 4, cy - 8, 8, color);
    fm_icon_box(s, cx - 5, cy - 3, 10, 11, color);
    fm_icon_v(s, cx - 1, cy - 1, 7, color);
  }
}

void fm_paint_button(struct gui_surface *s, const struct font *f, int32_t x,
                     int32_t y, int32_t w, const char *label, uint32_t bg,
                     uint32_t fg, uint32_t border) {
  enum fm_button_icon icon = FM_ICON_BACK;
  if (!s) return;
  (void)f;
  if (label && label[0] == '1') icon = FM_ICON_UP;
  else if (label && label[0] == '2') icon = FM_ICON_NEW_FILE;
  else if (label && label[0] == '3') icon = FM_ICON_NEW_FOLDER;
  else if (label && label[0] == '4') icon = FM_ICON_REFRESH;
  else if (label && label[0] == '5') icon = FM_ICON_DELETE;
  fm_fill_rect(s, x, y, (uint32_t)w, FM_BUTTON_H, bg);
  fm_fill_rect(s, x, y, (uint32_t)w, 1u, border);
  fm_fill_rect(s, x, y + FM_BUTTON_H - 1, (uint32_t)w, 1u, border);
  fm_fill_rect(s, x, y, 1u, FM_BUTTON_H, border);
  fm_fill_rect(s, x + w - 1, y, 1u, FM_BUTTON_H, border);
  if (w > 4) {
    fm_fill_rect(s, x + 2, y + 2, (uint32_t)w - 4u, 1u,
                 fm_mix_color(bg, 0x00FFFFFF, 72u));
  }
  fm_draw_button_icon(s, x, y, w, fg, icon);
}

int fm_row_at(struct file_manager_app *app, int32_t x, int32_t y) {
  int32_t row_h = 0;
  int32_t status_y = 0;
  int idx = -1;
  if (!app || !app->window) return -1;
  if (comp2_theme()->shell_mode == CAPY_SHELL_AGUAS)
    return fm_aguas_entry_at(app, x, y);
  if (x < 0 || y < FM_TOOLBAR_H + 4) return -1;
  row_h = fm_row_height(font_default());
  if (row_h <= 0) return -1;
  status_y = (app->window->surface.height > 18u)
                 ? (int32_t)app->window->surface.height - 18 : 0;
  if (y >= status_y) return -1;
  idx = app->scroll_offset + (y - (FM_TOOLBAR_H + 4)) / row_h;
  return (idx >= 0 && idx < app->entry_count) ? idx : -1;
}

void file_manager_paint(struct file_manager_app *app) {
  if (!app || !app->window) return;
  if (file_manager_aguas_paint(app) == 0) return;
#if defined(CAPYOS_HAVE_CAPYUI_WIDGET)
  if (file_manager_render_display_list(app) == 0) return;
#endif
  struct gui_surface *s = &app->window->surface;
  const struct font *f = font_default();
  const struct gui_theme_palette *theme = compositor_theme();
  int32_t toolbar_x = 0, button_w = 0, button_gap = 0;
  int32_t row_h = 0;
  int32_t status_y = 0;
  if (!f) return;
  fm_toolbar_layout(s->width, &toolbar_x, &button_w, &button_gap);
  row_h = fm_row_height(f);

  /* Clear background */
  for (uint32_t y = 0; y < s->height; y++) {
    uint32_t *line = (uint32_t *)((uint8_t *)s->pixels + y * s->pitch);
    for (uint32_t x = 0; x < s->width; x++) line[x] = theme->window_bg;
  }

  /* Path line + toolbar. */
  fm_fill_rect(s, 0, 0, s->width, FM_PATHBAR_H, theme->taskbar_bg);
  fm_fill_rect(s, 8, 5, s->width > 16u ? s->width - 16u : 0u, 15u,
               fm_mix_color(theme->window_bg, theme->taskbar_bg, 45u));
  fm_draw_fit(s, f, 14, 8, s->width > 28u ? s->width - 28u : 0u,
              app->current_path, theme->accent);
  fm_fill_rect(s, 0, FM_PATHBAR_H, s->width,
               FM_TOOLBAR_H - FM_PATHBAR_H - 1u, theme->window_bg);
  {
    uint32_t btn_bg = fm_mix_color(theme->accent_alt, theme->window_bg, 30u);
    uint32_t disabled_bg = fm_mix_color(theme->window_border, theme->window_bg, 70u);
    fm_paint_button(s, f, toolbar_x, FM_BUTTON_Y, button_w, "0",
                    app->previous_path[0] ? btn_bg : disabled_bg,
                    app->previous_path[0] ? theme->accent_text : theme->text_muted,
                    theme->window_border);
    fm_paint_button(s, f, toolbar_x + button_w + button_gap, FM_BUTTON_Y,
                    button_w, "1", btn_bg, theme->accent_text,
                    theme->window_border);
    fm_paint_button(s, f, toolbar_x + (button_w + button_gap) * 2,
                    FM_BUTTON_Y, button_w, "2", btn_bg, theme->accent_text,
                    theme->window_border);
    fm_paint_button(s, f, toolbar_x + (button_w + button_gap) * 3,
                    FM_BUTTON_Y, button_w, "3", btn_bg, theme->accent_text,
                    theme->window_border);
    fm_paint_button(s, f, toolbar_x + (button_w + button_gap) * 4,
                    FM_BUTTON_Y, button_w, "4", btn_bg, theme->accent_text,
                    theme->window_border);
    fm_paint_button(s, f, toolbar_x + (button_w + button_gap) * 5,
                    FM_BUTTON_Y, button_w, "5",
                    (app->selected >= 0) ? 0x00CC3333 : theme->window_border,
                    (app->selected >= 0) ? 0x00FFFFFF : theme->text_muted,
                    theme->window_border);
  }

  /* Separator */
  if (s->height > FM_TOOLBAR_H) {
    for (uint32_t x = 0; x < s->width; x++) {
      uint32_t *line = (uint32_t *)((uint8_t *)s->pixels +
                                    (FM_TOOLBAR_H - 1) * s->pitch);
      line[x] = theme->window_border;
    }
  }

  /* File list */
  int32_t y = FM_TOOLBAR_H + 4;
  status_y = (s->height > f->glyph_height + 2u)
      ? (int32_t)s->height - (int32_t)f->glyph_height - 2
      : (int32_t)s->height;
  for (int i = app->scroll_offset;
       i < app->entry_count && y + row_h <= status_y; i++) {
    struct fm_entry *e = &app->entries[i];
    uint32_t color = (e->mode & 0x2) ? theme->accent : theme->text;
    uint32_t bg = (i == app->selected) ? theme->accent_alt :
                  ((i == app->drag_over || i == app->external_drag_over)
                       ? theme->taskbar_highlight : theme->window_bg);

    /* Selection highlight */
    fm_fill_rect(s, 0, y, s->width, (uint32_t)row_h, bg);

    /* Icon: [D] for dir, [F] for file */
    const char *icon = (e->mode & 0x2) ? "[D] " : "[F] ";
    font_draw_string(s, f, 8, y + 2, icon, theme->text_muted);
    fm_draw_fit(s, f, 40, y + 2,
                (s->width > 48u) ? s->width - 48u : 0u, e->name, color);
    y += row_h;
  }
  if (s->height > 18) {
    fm_draw_fit(s, f, 8, status_y,
                (s->width > 16u) ? s->width - 16u : 0u,
                app->status_text,
                app->status_text[0] ? app->status_color : theme->text_muted);
  }
}

/* Details view. Keep filesystem reads out of painting and listdir callbacks. */
#include "../file_activity.h"
#include "drivers/rtc/rtc.h"
#include "auth/session.h"
#include "fs/vfs.h"
#include "gui/context_menu.h"

enum column { NAME, TYPE, SIZE, MODIFIED, OPENED, COL_COUNT };
#define DEFAULT_COLUMNS ((1u << OPENED) - 1u)
/* Byte format, independent of compiler padding. The name takes remaining space. */
struct view_settings {
  uint8_t version, grid, columns, order, reverse, widths[COL_COUNT];
};
static const struct view_settings defaults = {1, 1, DEFAULT_COLUMNS, COL_COUNT, 0,
                                               {0, 74, 84, 94, 76}};
static struct view_settings view;
static unsigned resizing;
static int anchor, initial_width;
static const struct user_record *settings_path(char *path) {
  const struct user_record *user = session_user(session_active());
  const char *suffix = "/.config/files-view";
  if (!user || user->home[0] != '/' || !user->home[1] ||
      kstrlen(user->home) + kstrlen(suffix) >= FM_PATH_MAX) return NULL;
  kstrcpy(path, FM_PATH_MAX, user->home);
  kbuf_append(path, FM_PATH_MAX, suffix);
  return user;
}

void fm_view_load(void) {
  char path[FM_PATH_MAX];
  view = defaults;
  g_fm_grid_mode = view.grid;
  if (!settings_path(path)) return;
  struct file *f = vfs_open(path, VFS_OPEN_READ);
  if (!f) return;
  struct view_settings v;
  long n = vfs_read(f, &v, sizeof(v));
  vfs_close(f);
  if (n != sizeof(v) || v.version != defaults.version || v.grid > 1 ||
      !(v.columns & 1) || v.columns >= (1u << COL_COUNT) || v.reverse > 1 ||
      v.order > COL_COUNT || (v.order < COL_COUNT && !(v.columns & (1u << v.order)))) return;
  for (unsigned c = TYPE; c < COL_COUNT; ++c)
    if (v.widths[c] < 52 || v.widths[c] > 240) return;
  view = v;
  g_fm_grid_mode = v.grid;
}

void fm_view_save(void) {
  char path[FM_PATH_MAX];
  const struct user_record *user = settings_path(path);
  if (!user) return;
  struct vfs_metadata meta = {user->uid, user->gid, 0600};
  view.grid = g_fm_grid_mode;
  if (!fm_path_exists(path)) (void)vfs_create(path, VFS_MODE_FILE, &meta);
  struct file *f = vfs_open(path, VFS_OPEN_WRITE);
  long n = f ? vfs_write(f, &view, sizeof(view)) : -1;
  if (f) {
    if (n == sizeof(view)) (void)vfs_fsync(f);
    vfs_close(f);
  }
  if (n != sizeof(view))
    fm_set_status(&g_fm, APP_T("Preferências não salvas", "Preferences not saved",
                              "Preferencias no guardadas"), 0x00C54B39);
}

void fm_column_reset(void) { resizing = 0; }
static struct observation {
  char path[FM_PATH_MAX];
  char time[2][6];
} history[FM_MAX_ENTRIES];
static unsigned next_slot;
static struct detail {
  uint64_t bytes;
  char size[20];
  const char *key;
} details[FM_MAX_ENTRIES];

void file_activity_reset(void) {
  kmemzero(history, sizeof(history));
  next_slot = 0;
  view = defaults;
}

static struct observation *lookup(const char *path) {
  for (unsigned i = 0; i < FM_MAX_ENTRIES; ++i)
    if (history[i].path[0] && kstreq(history[i].path, path)) return &history[i];
  return NULL;
}

void file_activity_move(const char *from, const char *to) {
  for (unsigned i = 0; i < FM_MAX_ENTRIES; ++i) {
    char *path = history[i].path;
    if (!path[0] || !fm_path_inside_or_same(path, from)) continue;
    const char *suffix = path + kstrlen(from);
    if (!to || kstrlen(to) + kstrlen(suffix) >= FM_PATH_MAX) {
      path[0] = 0;
      continue;
    }
    char moved[FM_PATH_MAX];
    kstrcpy(moved, sizeof(moved), to);
    kbuf_append(moved, sizeof(moved), suffix);
    kstrcpy(path, FM_PATH_MAX, moved);
  }
}

static void read_size(struct file_manager_app *app, int i, const char *path) {
  struct vfs_stat st;
  static const char *const unit[] = {" B", " KiB", " MiB", " GiB", " TiB", " PiB", " EiB"};
  char *out = details[i].size;
  kstrcpy(out, sizeof(details[i].size), "-");
  if ((app->entries[i].mode & VFS_MODE_DIR) ||
      kstrlen(app->current_path) + kstrlen(app->entries[i].name) + 2 > FM_PATH_MAX ||
      vfs_stat_path(path, &st)) return;
  unsigned u = 0;
  uint64_t n = details[i].bytes = st.size;
  unsigned tenth = 0;
  while (n >= 1024u) {
    tenth = (unsigned)((n % 1024u) * 10u / 1024u);
    n /= 1024u;
    ++u;
  }
  out[0] = 0;
  kbuf_append_u32(out, sizeof(details[i].size), (uint32_t)n);
  if (tenth && n < 100u) {
    kbuf_append(out, sizeof(details[i].size), APP_T(",", ".", ","));
    kbuf_append_u32(out, sizeof(details[i].size), tenth);
  }
  kbuf_append(out, sizeof(details[i].size), unit[u]);
}

static int compare_text(const char *a, const char *b) {
  for (;;) {
    unsigned x = (unsigned char)*a++, y = (unsigned char)*b++;
    if (x >= 'A' && x <= 'Z') x += 32;
    if (y >= 'A' && y <= 'Z') y += 32;
    if (x != y || !x) return (int)x - (int)y;
  }
}

static int compare_rows(struct file_manager_app *app, int a, int b) {
  struct fm_entry *x = &app->entries[a], *y = &app->entries[b];
  if ((x->mode ^ y->mode) & VFS_MODE_DIR) return x->mode & VFS_MODE_DIR ? -1 : 1;
  struct detail *l = &details[a], *r = &details[b];
  if (!l->key != !r->key) return l->key ? -1 : 1;
  int cmp = 0;
  if (l->key && view.order == SIZE) cmp = (l->bytes > r->bytes) - (l->bytes < r->bytes);
  else if (l->key) cmp = compare_text(l->key, r->key);
  if (!cmp) cmp = compare_text(x->name, y->name);
  return view.reverse ? -cmp : cmp;
}

static void sort_rows(struct file_manager_app *app) {
  if (view.order >= COL_COUNT || g_fm_grid_mode || app->drag_active) return;
  for (int i = 0; i < app->entry_count; ++i) {
    struct detail *d = &details[i];
    d->key = NULL;
    if (view.order == TYPE) d->key = fm_entry_type(&app->entries[i]);
    if (view.order == SIZE && d->size[0] != '-') d->key = "";
    if (view.order == MODIFIED || view.order == OPENED) {
      char path[FM_PATH_MAX];
      fm_join_path(app->current_path, app->entries[i].name, path, sizeof(path));
      struct observation *o = lookup(path);
      int event = view.order == MODIFIED ? FILE_CHANGED : FILE_OPENED;
      if (o && o->time[event][0]) d->key = o->time[event];
    }
    for (int j = i; j > 0 && compare_rows(app, j - 1, j) > 0; --j) {
      struct fm_entry e = app->entries[j];
      app->entries[j] = app->entries[j - 1];
      app->entries[j - 1] = e;
      struct detail tmp = details[j];
      details[j] = details[j - 1];
      details[j - 1] = tmp;
      if (app->selected == j) --app->selected;
      else if (app->selected == j - 1) ++app->selected;
    }
  }
  if (app->window) fm_reveal(app);
}

void fm_read_sizes(struct file_manager_app *app) {
  if (g_fm_grid_mode) return;
  if (view.columns & (1u << SIZE)) {
    for (int i = 0; i < app->entry_count; ++i) {
      char path[FM_PATH_MAX];
      fm_join_path(app->current_path, app->entries[i].name, path, sizeof(path));
      read_size(app, i, path);
    }
  }
  sort_rows(app);
}

void file_activity_note(const char *path, enum file_event event) {
  if (!path || path[0] != '/' || kstrlen(path) >= FM_PATH_MAX) return;
  struct rtc_time now;
  if (rtc_try_read(&now)) {
    struct observation *o = lookup(path);
    if (!o) {
      o = &history[next_slot++ % FM_MAX_ENTRIES];
      kmemzero(o, sizeof(*o));
      kstrcpy(o->path, sizeof(o->path), path);
    }
    char *t = o->time[event];
    t[0] = '0' + now.hour / 10;
    t[1] = '0' + now.hour % 10;
    t[2] = ':';
    t[3] = '0' + now.minute / 10;
    t[4] = '0' + now.minute % 10;
  }
  if (!g_fm_open || !g_fm.window || g_fm_grid_mode) return;
  for (int i = 0; i < g_fm.entry_count; ++i) {
    if (!kstreq(g_fm.entries[i].name, fm_basename(path))) continue;
    char full[FM_PATH_MAX];
    fm_join_path(g_fm.current_path, g_fm.entries[i].name, full, sizeof(full));
    if (kstreq(full, path)) {
      if (event == FILE_CHANGED) read_size(&g_fm, i, path);
      if (view.order >= SIZE && view.order < COL_COUNT) {
        sort_rows(&g_fm);
        compositor_invalidate(g_fm.window->id);
      } else fm_invalidate_row(&g_fm, i);
    }
    break;
  }
}

static const char *column_label(unsigned col) {
  switch (col) {
    case TYPE: return APP_T("Tipo", "Type", "Tipo");
    case SIZE: return APP_T("Tamanho", "Size", "Tamaño");
    case MODIFIED: return APP_T("Modificado", "Modified", "Modificado");
    case OPENED: return APP_T("Aberto", "Opened", "Abierto");
    default: return APP_T("Nome", "Name", "Nombre");
  }
}

static unsigned detail_width(unsigned width, unsigned col) {
  if (!(view.columns & (1u << col)) || width < 280u) return 0;
  unsigned total = 0;
  for (unsigned c = TYPE; c < COL_COUNT; ++c)
    if (view.columns & (1u << c)) total += view.widths[c];
  unsigned w = view.widths[col];
  return total <= width - 118 ? w : w * (width - 118) / total;
}

unsigned fm_name_width(unsigned width) {
  unsigned name = width;
  for (unsigned c = TYPE; c < COL_COUNT; ++c) name -= detail_width(width, c);
  return name;
}

static unsigned header_hit(struct gui_window *win, int x, int y, int *divider) {
  *divider = 0;
  if (g_fm_grid_mode || comp2_theme()->shell_mode != CAPY_SHELL_AGUAS ||
      y < FM_AGUAS_TOPBAR_H || y >= FM_LIST_Y || x < FM_SIDEBAR_W + 16 ||
      x >= (int)win->surface.width - 16) return COL_COUNT;
  unsigned w = win->surface.width - FM_SIDEBAR_W - 32;
  int edge = FM_SIDEBAR_W + 10 + (int)fm_name_width(w);
  unsigned col = NAME;
  for (unsigned c = TYPE; c < COL_COUNT; ++c) {
    unsigned span = detail_width(w, c);
    if (!span) continue;
    if (x < edge - 5) break;
    if (x <= edge + 5) { *divider = 1; return c; }
    edge += (int)span;
    col = c;
  }
  return col;
}

enum comp_cursor_kind fm_cursor(struct gui_window *win, int32_t x, int32_t y) {
  int divider;
  unsigned c = header_hit(win, x, y, &divider);
  if (resizing || divider) return COMP_CURSOR_RESIZE_H;
  return c < COL_COUNT ? COMP_CURSOR_HAND : COMP_CURSOR_ARROW;
}

int fm_column_mouse(struct gui_window *win, int x, int y, int down) {
  if (resizing) {
    int w = initial_width + anchor - x;
    view.widths[resizing] = w < 52 ? 52 : w > 240 ? 240 : w;
    if (!down) {
      resizing = 0;
      fm_view_save();
    }
    compositor_invalidate(win->id);
    return 1;
  }
  if (!down || g_fm.mouse_left_down || g_fm.drag_active) return 0;
  int divider;
  unsigned c = header_hit(win, x, y, &divider);
  if (c == COL_COUNT) return 0;
  if (!fm_finish_edit(&g_fm)) return 1;
  if (divider) {
    resizing = c;
    initial_width = view.widths[c];
    anchor = x;
  } else {
    g_fm.mouse_left_down = 1;
    view.reverse = view.order == c && !view.reverse;
    view.order = c;
    sort_rows(&g_fm);
    fm_view_save();
  }
  compositor_invalidate(win->id);
  return 1;
}

static void arrow(struct gui_surface *s, unsigned c, int x, int y) {
  if (c != view.order) return;
  int dy = view.reverse ? 4 : -4;
  for (int i = 0; i < 2; ++i) {
    comp2_draw_line_aa(s, NULL, x - 4, y + i, x, y + dy + i, comp2_theme()->accent, 255);
    comp2_draw_line_aa(s, NULL, x + 4, y + i, x, y + dy + i, comp2_theme()->accent, 255);
  }
}

void fm_draw_details(struct file_manager_app *app, struct gui_rect r,
                     int i, const char *type) {
  struct gui_surface *s = &app->window->surface;
  const struct gui_theme_v2 *t = comp2_theme();
  const char *values[COL_COUNT] = {0, type, NULL, "-", "-"};
  if (i < 0) {
    struct gui_rect line = {r.x, r.y + (int)r.height - 3, r.width, 1};
    comp2_fill_rect_alpha(s, NULL, &line, t->border_subtle, 165);
    arrow(s, NAME, r.x + (int)fm_name_width(r.width) - 20, r.y + 13);
    comp2_draw_text(s, NULL, r.x + 10, r.y + 6, CAPY_FONT_CAPTION,
                    column_label(NAME), t->text_primary, 255);
  } else {
    char path[FM_PATH_MAX];
    fm_join_path(app->current_path, app->entries[i].name, path, sizeof(path));
    struct observation *o = lookup(path);
    values[SIZE] = details[i].size;
    if (o && o->time[FILE_CHANGED][0]) values[MODIFIED] = o->time[FILE_CHANGED];
    if (o && o->time[FILE_OPENED][0]) values[OPENED] = o->time[FILE_OPENED];
  }
  int x = r.x + (int)fm_name_width(r.width);
  for (unsigned c = TYPE; c < COL_COUNT; ++c) {
    unsigned w = detail_width(r.width, c);
    if (!w) continue;
    if (i < 0) {
      struct gui_rect sep = {x - 6, r.y + 6, 1, 15};
      comp2_fill_rect_alpha(s, NULL, &sep, resizing == c ? t->accent : t->text_secondary, 155);
      arrow(s, c, x + (int)w - 16, r.y + 13);
    }
    comp2_draw_text_ellipsized(s, NULL, x, r.y + (i < 0 ? 6 : 8), w > 25 && i < 0 && c == view.order ? w - 24 : w - 10,
                               CAPY_FONT_CAPTION, i < 0 ? column_label(c) : values[c],
                               i < 0 ? t->text_primary : t->text_secondary, 255);
    x += (int)w;
  }
}

static void toggle_column(uint16_t id, void *ctx) {
  if (id < TYPE || id >= COL_COUNT || ctx != &g_fm || !g_fm_open || !g_fm.window) return;
  view.columns ^= 1u << id;
  if (view.order == id) view.order = NAME;
  fm_view_save();
  fm_read_sizes(&g_fm);
  compositor_invalidate(g_fm.window->id);
}

int fm_column_menu(struct file_manager_app *app, int x, int y) {
  if (g_fm_grid_mode || comp2_theme()->shell_mode != CAPY_SHELL_AGUAS ||
      x < FM_SIDEBAR_W || y < FM_AGUAS_TOPBAR_H || y >= FM_LIST_Y) return 0;
  struct context_menu_item items[COL_COUNT] = {0};
  for (unsigned c = 0; c < COL_COUNT; ++c) {
    items[c].action_id = (uint16_t)c;
    items[c].enabled = c != NAME;
    kstrcpy(items[c].label, CONTEXT_MENU_LABEL_MAX, view.columns & (1u << c) ? "[x] " : "[ ] ");
    kbuf_append(items[c].label, CONTEXT_MENU_LABEL_MAX, c == OPENED ?
                APP_T("Última abertura", "Last opened", "Última apertura") :
                c == MODIFIED ? APP_T("Última modificação", "Last modified", "Última modificación") :
                column_label(c));
  }
  context_menu_show(items, COL_COUNT, app->window->frame.x + x,
                    app->window->frame.y + y, toggle_column, app);
  return 1;
}
