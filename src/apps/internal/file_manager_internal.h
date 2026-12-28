/*
 * src/apps/internal/file_manager_internal.h
 *
 * Internal helpers shared inside the `file_manager` translation-unit
 * group:
 *
 *   - file_manager.c       : lifecycle, navigation, event dispatch
 *   - file_manager_view.c  : drawing primitives + file_manager_paint
 *   - file_manager_dnd.c   : drag-and-drop handlers + context menu
 *
 * Not part of the public API: external callers must keep using
 * `include/apps/file_manager.h`.
 *
 * The symbols below used to be `static` inside the pre-split monolith.
 * Exposing them as extern (with `fm_` and `file_manager_` prefixes that
 * already existed in the monolith) lets the three sister translation
 * units share state without duplicating logic, and is the only
 * behavioural change in the 2026-05-15 refactor.
 */
#ifndef APPS_INTERNAL_FILE_MANAGER_INTERNAL_H
#define APPS_INTERNAL_FILE_MANAGER_INTERNAL_H

#include <stddef.h>
#include <stdint.h>

#include "apps/file_manager.h"
#include "gui/compositor.h"

/* Toolbar height in pixels — referenced from view + dnd. */
#include "../../file_activity.h"
#define FM_SIDEBAR_W 180
#define FM_AGUAS_TOPBAR_H 54
#define FM_LIST_Y (FM_AGUAS_TOPBAR_H + 36)
extern int g_fm_grid_mode;
void fm_read_sizes(struct file_manager_app *app);
unsigned fm_name_width(unsigned width);
void fm_draw_details(struct file_manager_app *app, struct gui_rect r,
                     int i, const char *type);
int fm_column_menu(struct file_manager_app *app, int x, int y);
const char *fm_entry_type(const struct fm_entry *e);
void fm_view_load(void);
void fm_view_save(void);
void fm_column_reset(void);
int fm_column_mouse(struct gui_window *win, int x, int y, int down);
enum comp_cursor_kind fm_cursor(struct gui_window *win, int32_t x, int32_t y);
int fm_picker_height(void);
#define FM_AGUAS_STATUS_H (26 + fm_picker_height())
#define FM_PATHBAR_H 24
#define FM_TOOLBAR_H 58
#define FM_BUTTON_Y 30
#define FM_BUTTON_H 22

/* ── globals defined in file_manager.c ───────────────────────────────── */

extern struct file_manager_app g_fm;
extern int g_fm_open;
extern char g_fm_delete_path[FM_PATH_MAX];
extern uint16_t g_fm_delete_mode;

/* ── status helpers (file_manager.c) ─────────────────────────────────── */

void fm_set_status(struct file_manager_app *app, const char *text,
                   uint32_t color);
void fm_set_vfs_status(struct file_manager_app *app, const char *prefix,
                       int rc);
void fm_set_ok_status(struct file_manager_app *app, const char *text);
void fm_invalidate_row(struct file_manager_app *app, int row);
void fm_invalidate_status_bar(struct file_manager_app *app);
void fm_invalidate_selection_change(struct file_manager_app *app,
                                    int old_selected, int new_selected);

/* ── view-layer helpers (file_manager_view.c) ────────────────────────── */

struct font;
struct gui_surface;

int32_t fm_row_height(const struct font *f);
void fm_fit_text(const struct font *f, const char *src, uint32_t max_width,
                 char *out, size_t out_len);
void fm_draw_fit(struct gui_surface *s, const struct font *f, int32_t x,
                 int32_t y, uint32_t max_width, const char *text,
                 uint32_t color);
void fm_fill_rect(struct gui_surface *s, int32_t x, int32_t y, uint32_t w,
                  uint32_t h, uint32_t color);
void fm_toolbar_layout(uint32_t width, int32_t *out_x, int32_t *out_w,
                       int32_t *out_gap);
void fm_paint_button(struct gui_surface *s, const struct font *f, int32_t x,
                     int32_t y, int32_t w, const char *label, uint32_t bg,
                     uint32_t fg, uint32_t border);
int fm_aguas_entry_at(struct file_manager_app *app, int32_t x, int32_t y);
int fm_aguas_rect(struct file_manager_app *app, int idx, struct gui_rect *r);
int fm_columns(struct file_manager_app *app);
void fm_reveal(struct file_manager_app *app);
void fm_create_item(struct file_manager_app *app, int folder);
void fm_reset_edit(void);
int fm_finish_edit(struct file_manager_app *app);
void fm_key(struct gui_window *win, uint32_t key, uint8_t mods);
void fm_paint_interaction(struct file_manager_app *app);
enum fm_pick_mode { FM_BROWSE, FM_OPEN, FM_SAVE, FM_AUDIO };
void fm_pick_audio(struct gui_window *owner);
void fm_picker_start(struct gui_window *owner, enum fm_pick_mode mode,
                     const char *dir, const char *name, int (*accept)(const char *));
int fm_picker_focus(struct gui_window *owner);
void fm_picker_detach(struct gui_window *owner);
int fm_picker_click(int x, int y);
void fm_picker_changed(void);
void fm_picker_select(int index);
int fm_picker_open(const char *path);
int fm_row_at(struct file_manager_app *app, int32_t x, int32_t y);
#if defined(CAPYOS_HAVE_CAPYUI_WIDGET)
int file_manager_render_display_list(struct file_manager_app *app);
void file_manager_display_list_reset(void);
#else
static inline int file_manager_render_display_list(struct file_manager_app *app) {
  (void)app;
  return -1;
}
static inline void file_manager_display_list_reset(void) {}
#endif

/* ── filesystem operation helpers (file_manager.c) ───────────────────── */

void fm_join_path(const char *dir, const char *name, char *out,
                  size_t out_len);
const char *fm_basename(const char *path);
int fm_path_equal(const char *a, const char *b);
int fm_path_inside_or_same(const char *dir, const char *path);
int fm_path_exists(const char *path);
int fm_path_is_allowed(const char *path);
int fm_unique_path(struct file_manager_app *app, const char *base,
                   const char *suffix, char *out, size_t out_len);
const char *fm_initial_path(void);

void fm_open_entry(struct file_manager_app *app, int idx);
int fm_move_entry_to_dir(struct file_manager_app *app, int src_idx,
                         int dst_idx);
int fm_move_path_to_dir(struct file_manager_app *app, const char *src_path,
                        const char *dst_dir);
int fm_delete_path_now(struct file_manager_app *app, const char *path,
                       uint16_t mode);
void fm_request_delete_selected(struct file_manager_app *app);
int fm_drop_target_dir_at(struct file_manager_app *app, int32_t screen_x,
                          int32_t screen_y, char *out, size_t out_len,
                          int *out_row);

void file_manager_load_path(struct file_manager_app *app, const char *path,
                            int preserve_status);
int file_manager_aguas_paint(struct file_manager_app *app);
int file_manager_aguas_handle_click(struct file_manager_app *app, int32_t x,
                                    int32_t y);
void file_manager_aguas_handle_hover(struct file_manager_app *app, int32_t x,
                                     int32_t y);
void file_manager_aguas_prepare_thumbs(struct file_manager_app *app);
int file_manager_can_go_back(const struct file_manager_app *app);
void file_manager_navigate_back(struct file_manager_app *app);
void file_manager_navigate_up(struct file_manager_app *app);
void file_manager_cleanup(void);

/* ── window event handlers shared between TUs ────────────────────────── */

/* Defined in file_manager_dnd.c, registered as `on_context_menu` by
 * file_manager.c::file_manager_open. */
void file_manager_window_context_menu(struct gui_window *win, int32_t lx,
                                      int32_t ly);

#endif /* APPS_INTERNAL_FILE_MANAGER_INTERNAL_H */
