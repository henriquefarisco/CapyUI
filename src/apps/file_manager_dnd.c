/*
 * src/apps/file_manager_dnd.c
 *
 * Drag-and-drop event handlers and right-click context menu for the
 * file manager. Carved out of `src/apps/file_manager.c` at the
 * 2026-05-15 refactor so each translation unit stays under the
 * 900-line layout limit.
 *
 * Public symbols owned here:
 *   - `file_manager_handle_drag_move`
 *   - `file_manager_handle_mouse_up`
 *   - `file_manager_preview_drop_path_at`
 *   - `file_manager_drop_path_at`
 *   - `file_manager_clear_external_drop`
 *
 * Internal symbol exposed via `internal/file_manager_internal.h`:
 *   - `file_manager_window_context_menu` (called as `on_context_menu`
 *     callback from `file_manager_open` in the sister TU).
 *
 * All lifecycle, navigation and rendering concerns live in the siste
 * files `file_manager.c` and `file_manager_view.c`.
 */
#include "apps/file_manager.h"
#include "apps/media_player.h"
#include "media_path.h"
#include "../file_interaction.h"
#include "../window/window_layout.h"
#include "gui/compositor_assets_ids.h"
#include "gui/compositor_v2.h"
#include "core/system_init.h"
#include "fs/vfs.h"
#include "gui/compositor.h"
#include "gui/context_menu.h"
#include "gui/desktop.h"
#include "gui/desktop_icons.h"
#include "gui/font.h"
#include "gui/inline_prompt.h"
#include "lang/app_language.h"
#include "util/kstring.h"

#include "internal/file_manager_internal.h"

#include <stddef.h>
#include <stdint.h>

static struct name_edit edit;
enum pick_focus { LIST, FILENAME, CANCEL, ACCEPT };
static struct {
  enum fm_pick_mode mode;
  enum pick_focus focus;
  struct gui_window *owner;
  int (*accept)(const char *);
  struct name_edit field;
  char confirm[FM_PATH_MAX], previous[FM_PATH_MAX], selection[64];
  int scroll;
} picker;
static int picker_key(uint32_t key, uint8_t mods);
static void picker_paint(struct gui_surface *s);
static struct {
  struct gui_rect rect;
  int folder, valid;
  char name[64];
} drag;

void file_drag_end(void) {
  if (!drag.name[0]) return;
  compositor_invalidate_desktop_rect(&drag.rect);
  drag.name[0] = 0;
}

void file_drag_update(int32_t x, int32_t y, const char *name, int folder, int valid) {
  if (comp2_theme()->shell_mode != CAPY_SHELL_AGUAS) return;
  uint32_t w, h;
  compositor_screen_size(&w, &h);
  file_drag_end();
  drag.rect = (struct gui_rect){x + 204 > (int)w ? x - 204 : x + 40,
                                y >= 86 || y + 52 > (int)h ? y - 48 : y + 16, 164, 36};
  drag.folder = folder;
  drag.valid = valid;
  kstrcpy(drag.name, sizeof(drag.name), name);
  compositor_invalidate_desktop_rect(&drag.rect);
}

void file_drag_paint(struct gui_surface *s, const struct gui_rect *clip) {
  if (!drag.name[0]) return;
  const struct gui_theme_v2 *t = comp2_theme();
  int x = drag.rect.x, y = drag.rect.y;
  comp2_fill_rounded_rect(s, clip, &drag.rect, 10, t->panel_bg, 255);
  comp2_stroke_rounded_rect(s, clip, &drag.rect, 10, 2, drag.valid ? t->accent : t->border_subtle, 255);
  comp2_draw_icon(s, clip, x + 8, y + 7, 22, drag.folder ?
                  CAPY_ICON_FOLDER : CAPY_ICON_FILE_TEXT, t->accent, 255);
  comp2_draw_text_ellipsized(s, clip, x + 36, y + 10, 120, CAPY_FONT_CAPTION,
                             drag.name, t->text_primary, 255);
}

void fm_reset_edit(void) {
  kmemzero(&edit, sizeof(edit));
}

int fm_edit_tick(void) {
  if (!g_fm_open || !g_fm.window || !name_advance(&edit)) return 0;
  fm_invalidate_row(&g_fm, g_fm.selected);
  return 1;
}

static void fm_start_edit(struct file_manager_app *app) {
  if (app->selected < 0 || app->selected >= app->entry_count) return;
  const struct fm_entry *e = &app->entries[app->selected];
  name_begin(&edit, e->name, e->mode & VFS_MODE_DIR);
  fm_reveal(app);
  compositor_invalidate(app->window->id);
}

static void fm_select_name(struct file_manager_app *app, const char *name) {
  for (int i = 0; i < app->entry_count; ++i) {
    if (kstreq(name, app->entries[i].name)) {
      app->selected = i;
      fm_reveal(app);
      break;
    }
  }
}

void fm_create_item(struct file_manager_app *app, int folder) {
  char path[FM_PATH_MAX];
  const char *base = folder ? APP_T("Nova pasta", "New folder", "Nueva carpeta")
                            : APP_T("Novo arquivo", "New file", "Nuevo archivo");
  if (app->entry_count >= FM_MAX_ENTRIES || !fm_path_is_allowed(app->current_path) ||
      fm_unique_path(app, base, folder ? NULL : ".txt", path, sizeof(path))) {
    fm_set_status(app, APP_T("Não foi possível criar", "Cannot create", "No se puede crear"), 0x00F38BA8u);
  } else {
    int rc = vfs_create(path, folder ? VFS_MODE_DIR : VFS_MODE_FILE, NULL);
    if (rc) {
      fm_set_vfs_status(app, APP_T("Falha ao criar", "Create failed", "Error al crear"), rc);
    } else {
      file_activity_note(path, FILE_CHANGED);
      if (kstreq(fm_basename(app->current_path), "Desktop")) desktop_icons_refresh();
      file_manager_load_path(app, app->current_path, 0);
      fm_select_name(app, fm_basename(path));
      if (comp2_theme()->shell_mode == CAPY_SHELL_AGUAS) fm_start_edit(app);
    }
  }
  compositor_invalidate(app->window->id);
}

int fm_finish_edit(struct file_manager_app *app) {
  if (!edit.active) return 1;
  if (app->selected < 0 || app->selected >= app->entry_count) {
    fm_reset_edit();
    return 1;
  }
  const char *old = app->entries[app->selected].name;
  char src[FM_PATH_MAX], dst[FM_PATH_MAX];
  if (kstreq(old, edit.name)) {
    fm_reset_edit();
    compositor_invalidate(app->window->id);
    return 1;
  }
  const char *visible = edit.name;
  while (*visible == ' ') ++visible;
  if (!visible[0] || kstreq(edit.name, ".") || kstreq(edit.name, "..") ||
      kstrlen(app->current_path) + kstrlen(old) + 2 > sizeof(src) ||
      kstrlen(app->current_path) + kstrlen(edit.name) + 2 > sizeof(dst)) goto invalid;
  fm_join_path(app->current_path, old, src, sizeof(src));
  fm_join_path(app->current_path, edit.name, dst, sizeof(dst));
  if (!fm_path_is_allowed(dst) || fm_path_exists(dst)) goto invalid;
  int rc = vfs_rename(src, dst);
  if (!rc) {
    if (kstreq(fm_basename(app->current_path), "Desktop")) desktop_icons_refresh();
    file_activity_move(src, dst);
    file_manager_load_path(app, app->current_path, 0);
    fm_select_name(app, fm_basename(dst));
    compositor_invalidate(app->window->id);
    return 1;
  }
  fm_set_vfs_status(app, APP_T("Falha ao renomear", "Rename failed", "Error al renombrar"), rc);
  goto failed;
invalid:
  fm_set_status(app, APP_T("Nome inválido ou já em uso", "Invalid or duplicate name",
                           "Nombre inválido o en uso"), 0x00F38BA8u);
failed:
  edit.failed = 1;
  compositor_invalidate(app->window->id);
  return 0;
}

void fm_key(struct gui_window *win, uint32_t key, uint8_t mods) {
  struct file_manager_app *app = win->user_data;
  if (!app || app->drag_active || comp2_theme()->shell_mode != CAPY_SHELL_AGUAS) return;
  if (!edit.active) {
    if (picker_key(key, mods)) return;
    int i = app->selected, cols = fm_columns(app);
    if (key == KEY_F2 || key == 'r' || key == 'R') { fm_start_edit(app); return; }
    if (key == '\r' || key == '\n') { fm_open_entry(app, i); return; }
    if (key == '\b') { file_manager_navigate_up(app); return; }
    if (key == KEY_HOME) i = 0;
    else if (key == KEY_END) i = app->entry_count - 1;
    else if (key == KEY_LEFT) --i;
    else if (key == KEY_RIGHT) ++i;
    else if (key == KEY_UP) i -= cols;
    else if (key == KEY_DOWN) i += cols;
    else return;
    if (app->entry_count == 0) return;
    if (i < 0 || (app->selected < 0 && key != KEY_END)) i = 0;
    app->selected = i >= app->entry_count ? app->entry_count - 1 : i;
    fm_picker_select(app->selected);
    fm_reveal(app);
  } else if (key == 27u) {
    fm_reset_edit();
    app->status_text[0] = 0;
  } else if (key == '\r' || key == '\n') {
    fm_finish_edit(app);
    return;
  } else {
    name_type(&edit, sizeof(edit.name), key, mods);
    app->status_text[0] = 0;
  }
  compositor_invalidate(win->id);
}

void fm_paint_interaction(struct file_manager_app *app) {
  struct gui_surface *s = &app->window->surface;
  const struct gui_theme_v2 *t = comp2_theme();
  struct gui_rect r;
  if (picker.mode) picker_paint(s);
  if (edit.active && fm_aguas_rect(app, app->selected, &r)) {
    int grid = r.height > 32u;
    struct gui_rect box = {r.x + (grid ? 3 : 30), r.y + (int)r.height - 28,
                           grid ? r.width - 6 : fm_name_width(r.width) - 36, 26u};
    name_draw(&edit, s, NULL, box, app->window->focused);
  }
  int over = app->drag_active ? app->drag_over : app->external_drag_over;
  if (fm_aguas_rect(app, over, &r)) {
    comp2_fill_rounded_rect(s, NULL, &r, 12, t->accent, 45);
    comp2_stroke_rounded_rect(s, NULL, &r, 12, 3, t->accent, 255);
  }

}

int file_manager_handle_drag_move(struct gui_window *win, int32_t screen_x,
                                  int32_t screen_y, uint8_t buttons) {
  struct file_manager_app *app = &g_fm;
  int32_t lx = 0;
  int32_t ly = 0;
  int next_over = -1;
  int inside = 0;
  (void)win;
  if (!g_fm_open || !app->window || !app->drag_active) return 0;
  if (!(buttons & 1)) return file_manager_handle_mouse_up(app->window, screen_x, screen_y);
  if (screen_x < app->drag_start_x - 2 || screen_x > app->drag_start_x + 2 ||
      screen_y < app->drag_start_y - 2 || screen_y > app->drag_start_y + 2) {
    app->drag_moved = 1;
  }
  lx = screen_x - app->window->frame.x;
  ly = screen_y - app->window->frame.y;
  inside = screen_x >= app->window->frame.x && screen_y >= app->window->frame.y &&
           screen_x < app->window->frame.x + (int32_t)app->window->frame.width &&
           screen_y < app->window->frame.y + (int32_t)app->window->frame.height;
  if (inside) {
    int row = fm_row_at(app, lx, ly);
    if (row >= 0 && row != app->drag_source &&
        (app->entries[row].mode & VFS_MODE_DIR)) {
      next_over = row;
    }
  }
  if (!inside && app->drag_source >= 0 && app->drag_source < app->entry_count) {
    (void)desktop_icons_preview_external_drop(screen_x, screen_y);
  } else {
    desktop_icons_clear_external_drop();
  }
  if (app->drag_moved && app->drag_source >= 0 && app->drag_source < app->entry_count) {
    const struct fm_entry *src = &app->entries[app->drag_source];
    file_drag_update(screen_x, screen_y, src->name, src->mode & VFS_MODE_DIR, next_over >= 0);
  }
  if (next_over != app->drag_over) {
    int old_over = app->drag_over;
    app->drag_over = next_over;
    fm_invalidate_row(app, old_over);
    fm_invalidate_row(app, app->drag_over);
  }
  return 1;
}

int file_manager_handle_mouse_up(struct gui_window *win, int32_t screen_x,
                                 int32_t screen_y) {
  struct file_manager_app *app = &g_fm;
  int src = 0;
  int dst = 0;
  int open_on_release = 0;
  int moved = 0;
  char src_path[FM_PATH_MAX];
  (void)win;
  src_path[0] = '\0';
  if (!g_fm_open || !app->window || !app->drag_active) return 0;
  file_drag_end();
  src = app->drag_source;
  int lx = screen_x - app->window->frame.x, ly = screen_y - app->window->frame.y;
  int inside = lx >= 0 && ly >= 0 && lx < (int)app->window->frame.width &&
               ly < (int)app->window->frame.height;
  dst = inside ? fm_row_at(app, lx, ly) : -1;
  compositor_invalidate(app->window->id);
  open_on_release = app->drag_open_on_release;
  moved = app->drag_moved;
  if (src >= 0 && src < app->entry_count &&
      kstrlen(app->current_path) + kstrlen(app->entries[src].name) + 2 <= sizeof(src_path)) {
    fm_join_path(app->current_path, app->entries[src].name, src_path,
                 sizeof(src_path));
  }
  app->drag_active = 0;
  app->drag_source = -1;
  app->drag_over = -1;
  app->drag_open_on_release = 0;
  app->drag_moved = 0;
  app->drag_start_x = 0;
  app->drag_start_y = 0;
  app->mouse_left_down = 0;
  desktop_icons_clear_external_drop();
  if (moved && dst >= 0 && fm_move_entry_to_dir(app, src, dst)) return 1;
  if (moved && !inside && src_path[0] &&
      desktop_icons_drop_path_at(screen_x, screen_y, src_path)) {
    file_manager_load_path(app, app->current_path, 1);
    return 1;
  }
  if (open_on_release && !moved && src == dst) fm_open_entry(app, src);
  fm_invalidate_row(app, src);
  fm_invalidate_row(app, dst);
  return 1;
}

int file_manager_preview_drop_path_at(int32_t screen_x, int32_t screen_y,
                                      const char *src_path) {
  struct file_manager_app *app = &g_fm;
  char dst_dir[FM_PATH_MAX];
  int row = -1;
  int next_over = -1;
  struct gui_window *top = NULL;
  if (!g_fm_open || !app->window || !src_path || !src_path[0]) return 0;
  top = compositor_window_at(screen_x, screen_y);
  if (top != app->window ||
      !fm_drop_target_dir_at(app, screen_x, screen_y, dst_dir,
                             sizeof(dst_dir), &row)) {
    file_manager_clear_external_drop();
    return 0;
  }
  if (row >= 0 && !fm_path_inside_or_same(dst_dir, src_path)) {
    next_over = row;
  }
  if (next_over != app->external_drag_over) {
    int old_over = app->external_drag_over;
    app->external_drag_over = next_over;
    fm_invalidate_row(app, old_over);
    fm_invalidate_row(app, app->external_drag_over);
  }
  return 1;
}

int file_manager_drop_path_at(int32_t screen_x, int32_t screen_y,
                              const char *src_path) {
  struct file_manager_app *app = &g_fm;
  char dst_dir[FM_PATH_MAX];
  int row = -1;
  struct gui_window *top = NULL;
  if (!g_fm_open || !app->window || !src_path || !src_path[0]) return 0;
  top = compositor_window_at(screen_x, screen_y);
  if (top != app->window ||
      !fm_drop_target_dir_at(app, screen_x, screen_y, dst_dir,
                             sizeof(dst_dir), &row)) {
    file_manager_clear_external_drop();
    return 0;
  }
  (void)row;
  file_manager_clear_external_drop();
  return fm_move_path_to_dir(app, src_path, dst_dir);
}

void file_manager_clear_external_drop(void) {
  if (g_fm_open && g_fm.window && g_fm.external_drag_over != -1) {
    int old_over = g_fm.external_drag_over;
    g_fm.external_drag_over = -1;
    fm_invalidate_row(&g_fm, old_over);
  }
}

/* Etapa UX W7-ish (2026-05-03): action_ids reservados para
 * context_menu. Numeracao livre dentro do file_manager (o calle
 * passa um destes em items[].action_id e recebe de volta no
 * on_pick). */
#define FM_CTX_OPEN     1u
#define FM_CTX_DELETE   2u
#define FM_CTX_REFRESH  3u
#define FM_CTX_NEW_FILE 4u
#define FM_CTX_NEW_DIR  5u
#define FM_CTX_NAV_UP   6u
#define FM_CTX_RENAME   7u
#define FM_CTX_BACK     8u
#define FM_CTX_TERM     9u
#define FM_CTX_SET_WALL 10u

extern struct system_settings g_shell_settings;

static int fm_is_image_name(const char *s) {
  static const char *const exts[4] = {".png", ".jpg", ".jpeg", ".bmp"};
  size_t sl = 0u;
  if (!s) return 0;
  while (s[sl]) sl++;
  for (int e = 0; e < 4; ++e) {
    size_t xl = kstrlen(exts[e]);
    if (sl < xl) continue;
    int match = 1;
    for (size_t i = 0u; i < xl; ++i) {
      char a = s[sl - xl + i];
      if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
      if (a != exts[e][i]) { match = 0; break; }
    }
    if (match) return 1;
  }
  return 0;
}

/* Etapa UX W7-ish (2026-05-03): callback do inline_prompt apos o
 * usuario digitar o novo nome no rename. Renomeia src->dst no VFS
 * e refaz a listagem. ctx == app. */
static void fm_rename_submit(const char *new_name, void *ctx) {
  struct file_manager_app *app = (struct file_manager_app *)ctx;
  if (!app || !new_name || new_name[0] == '\0') return;
  if (app->selected < 0 || app->selected >= app->entry_count) return;
  struct fm_entry *e = &app->entries[app->selected];
  char src[FM_PATH_MAX];
  char dst[FM_PATH_MAX];
  fm_join_path(app->current_path, e->name, src, sizeof(src));
  fm_join_path(app->current_path, new_name, dst, sizeof(dst));
  int rc = vfs_rename(src, dst);
  if (rc != 0)
    fm_set_vfs_status(app, APP_T("Falha ao renomear", "Rename failed",
                                  "Error al renombrar"), rc);
  else
    fm_set_ok_status(app, APP_T("Renomeado", "Renamed", "Renombrado"));
  file_manager_load_path(app, app->current_path, 1);
}

static void fm_ctx_pick(uint16_t action_id, void *ctx) {
  struct file_manager_app *app = (struct file_manager_app *)ctx;
  if (!app) return;
  switch (action_id) {
    case FM_CTX_OPEN:
      fm_open_entry(app, app->selected);
      break;
    case FM_CTX_DELETE: {
      if (app->selected < 0 || app->selected >= app->entry_count) return;
      fm_request_delete_selected(app);
      break;
    }
    case FM_CTX_REFRESH:
      file_manager_load_path(app, app->current_path, 1);
      break;
    case FM_CTX_NEW_FILE:
    case FM_CTX_NEW_DIR:
      fm_create_item(app, action_id == FM_CTX_NEW_DIR);
      break;
    case FM_CTX_NAV_UP:
      file_manager_navigate_up(app);
      break;
    case FM_CTX_BACK:
      file_manager_navigate_back(app);
      break;
    case FM_CTX_TERM:
      desktop_open_terminal_here(app->current_path);
      break;
    case FM_CTX_SET_WALL: {
      char full[256];
      if (app->selected < 0 || app->selected >= app->entry_count) return;
      fm_join_path(app->current_path, app->entries[app->selected].name,
                   full, sizeof(full));
      if (comp2_wallpaper_set_custom_file(full) == 0) {
        kstrcpy(g_shell_settings.wallpaper, sizeof(g_shell_settings.wallpaper),
                full);
        (void)system_save_settings(&g_shell_settings);
        fm_set_status(app, "Papel de parede atualizado",
                      comp2_theme()->accent);
        compositor_invalidate_all();
      } else {
        fm_set_status(app, "Imagem inv\xc3\xa1lida ou muito grande", 0x00D95B38u);
      }
      break;
    }
    case FM_CTX_RENAME: {
      if (comp2_theme()->shell_mode == CAPY_SHELL_AGUAS) {
        fm_start_edit(app);
        break;
      }
      if (app->selected < 0 || app->selected >= app->entry_count) return;
      struct fm_entry *e = &app->entries[app->selected];
      /* Posiciona o prompt sob a linha selecionada. */
      int32_t px = app->window ? app->window->frame.x : 0;
      int32_t py = app->window ? app->window->frame.y : 0;
      int32_t row_h = fm_row_height(font_default());
      int32_t row_y = FM_TOOLBAR_H + 4 +
                      (app->selected - app->scroll_offset) * row_h + row_h;
      inline_prompt_show("Rename:", e->name,
                         px + 8, py + row_y,
                         fm_rename_submit, app);
      break;
    }
    default: break;
  }
}

/* Etapa UX W7-ish (2026-05-03): right-click handler. Mostra menu
 * de contexto na posicao do cursor. Items dependem do alvo:
 *   - Sobre uma linha de arquivo/dir: Open / Delete / Refresh / New File / New Folde
 *   - Sobre area vazia (toolbar/bg): Refresh / New File / New Folder / Up
 */
void file_manager_window_context_menu(struct gui_window *win, int32_t lx,
                                      int32_t ly) {
  if (!win || !win->user_data) return;
  struct file_manager_app *app = (struct file_manager_app *)win->user_data;

  if (!fm_finish_edit(app)) return;
  if (picker.mode && ly >= (int)win->surface.height - fm_picker_height()) return;
  if (fm_column_menu(app, lx, ly)) return;
  int target_row = fm_row_at(app, lx, ly);
  int old = app->selected;
  app->selected = target_row;
  fm_picker_select(target_row);
  fm_invalidate_selection_change(app, old, target_row);

  struct context_menu_item items[CONTEXT_MENU_MAX_ITEMS];
  uint32_t n = 0;
  for (uint32_t i = 0; i < CONTEXT_MENU_MAX_ITEMS; ++i) {
    items[i].label[0] = '\0';
    items[i].action_id = 0;
    items[i].enabled = 1;
    items[i].reserved = 0;
  }

  if (target_row >= 0) {
    kstrcpy(items[n].label, CONTEXT_MENU_LABEL_MAX,
            APP_T("Abrir", "Open", "Abrir"));
    items[n++].action_id = FM_CTX_OPEN;
    if (!(app->entries[target_row].mode & VFS_MODE_DIR) &&
        fm_is_image_name(app->entries[target_row].name)) {
      kstrcpy(items[n].label, CONTEXT_MENU_LABEL_MAX,
              APP_T("Definir como papel de parede", "Set as Wallpaper",
                    "Establecer como fondo"));
      items[n++].action_id = FM_CTX_SET_WALL;
    }
    kstrcpy(items[n].label, CONTEXT_MENU_LABEL_MAX,
            APP_T("Renomear", "Rename", "Renombrar"));
    items[n++].action_id = FM_CTX_RENAME;
    kstrcpy(items[n].label, CONTEXT_MENU_LABEL_MAX,
            APP_T("Apagar", "Delete", "Borrar"));
    items[n++].action_id = FM_CTX_DELETE;
    items[n++].label[0] = '\0';
  }
  kstrcpy(items[n].label, CONTEXT_MENU_LABEL_MAX,
          APP_T("Abrir terminal aqui", "Open terminal here",
                "Abrir terminal aqui"));
  items[n++].action_id = FM_CTX_TERM;
  kstrcpy(items[n].label, CONTEXT_MENU_LABEL_MAX,
          APP_T("Novo arquivo", "New File", "Nuevo archivo"));
  items[n++].action_id = FM_CTX_NEW_FILE;
  kstrcpy(items[n].label, CONTEXT_MENU_LABEL_MAX,
          APP_T("Nova pasta", "New Folder", "Nueva carpeta"));
  items[n++].action_id = FM_CTX_NEW_DIR;
  if (target_row < 0) {
    items[n++].label[0] = '\0';
    kstrcpy(items[n].label, CONTEXT_MENU_LABEL_MAX,
            APP_T("Voltar", "Back", "Volver"));
    items[n].action_id = FM_CTX_BACK;
    items[n].enabled = file_manager_can_go_back(app);
    n++;
    kstrcpy(items[n].label, CONTEXT_MENU_LABEL_MAX,
            APP_T("Subir", "Up", "Subir"));
    items[n++].action_id = FM_CTX_NAV_UP;
  }
  kstrcpy(items[n].label, CONTEXT_MENU_LABEL_MAX,
          APP_T("Atualizar", "Refresh", "Actualizar"));
  items[n++].action_id = FM_CTX_REFRESH;

  int32_t sx = win->frame.x + lx;
  int32_t sy = win->frame.y + ly;
  if (comp2_theme()->shell_mode == CAPY_SHELL_AGUAS) {
    /* Reserve the Dock. A separator is shorter than a regular menu row. */
    uint32_t sw, sh;
    compositor_screen_size(&sw, &sh);
    int limit = (int)sh - AGUAS_DOCK_SAFE_BOTTOM - (int)n * 28 - 16;
    if (sy > limit) sy = limit > AGUAS_MENUBAR_H ? limit : AGUAS_MENUBAR_H;
  }
  context_menu_show(items, n, sx, sy, fm_ctx_pick, app);
}

/* A picker borrows the browser, including its navigation, context menu and
 * rename state. Only an Explorer opened for this request closes on return. */
int fm_picker_height(void) { return picker.mode ? 54 : 0; }

void fm_picker_changed(void) {
  picker.confirm[0] = 0;
  picker.focus = picker.mode == FM_SAVE ? FILENAME : LIST;
}

void fm_picker_detach(struct gui_window *owner) {
  if (owner && owner != picker.owner) return;
  kmemzero(&picker, sizeof(picker));
  if (owner && g_fm.window) compositor_invalidate(g_fm.window->id);
}

int fm_picker_focus(struct gui_window *owner) {
  if (!picker.mode || picker.owner != owner || !g_fm.window) return 0;
  compositor_show_window(g_fm.window->id);
  compositor_focus_window(g_fm.window->id);
  return 1;
}

static void picker_finish(void) {
  struct gui_window *owner = picker.owner;
  picker.mode = FM_BROWSE;
  if (picker.previous[0]) {
    file_manager_navigate(&g_fm, picker.previous);
    g_fm.scroll_offset = picker.scroll < g_fm.entry_count ? picker.scroll : 0;
    if (picker.selection[0]) fm_select_name(&g_fm, picker.selection);
    fm_picker_detach(NULL);
  } else compositor_destroy_window(g_fm.window->id);
  if (owner) {
    compositor_show_window(owner->id);
    compositor_focus_window(owner->id);
    compositor_invalidate(owner->id);
  }
}

static void pick_name(const char *name) {
  name_begin(&picker.field, name, 0);
  picker.field.phase = 8;
  picker.confirm[0] = 0;
}

void fm_picker_start(struct gui_window *owner, enum fm_pick_mode mode,
                     const char *dir, const char *name, int (*accept)(const char *)) {
  if (picker.mode) { fm_picker_focus(picker.owner); return; }
  if (g_fm_open && !fm_finish_edit(&g_fm)) { file_manager_open(); return; }
  int existing = g_fm_open;
  file_manager_open();
  if (!g_fm_open) return;
  if (existing) {
    kstrcpy(picker.previous, sizeof(picker.previous), g_fm.current_path);
    if (g_fm.selected >= 0 && g_fm.selected < g_fm.entry_count)
      kstrcpy(picker.selection, sizeof(picker.selection), g_fm.entries[g_fm.selected].name);
    picker.scroll = g_fm.scroll_offset;
  }
  picker.owner = owner;
  picker.mode = mode;
  picker.accept = accept;
  file_manager_navigate(&g_fm, dir);
  if (mode == FM_SAVE) {
    pick_name(name);
    picker.focus = FILENAME;
  }
  compositor_invalidate(g_fm.window->id);
}

static int enqueue_audio(const char *path) {
  return media_path_is_audio(path) ? media_player_enqueue(path) : -1;
}

void fm_pick_audio(struct gui_window *owner) {
  char path[FM_PATH_MAX];
  fm_join_path(fm_initial_path(), "Musicas", path, sizeof(path));
  fm_picker_start(owner, FM_AUDIO, fm_path_exists("/Music") ? "/Music" :
                  fm_path_exists(path) ? path : fm_initial_path(), NULL, enqueue_audio);
}

void fm_picker_select(int i) {
  if (!picker.mode) return;
  fm_picker_changed();
  picker.focus = LIST;
  g_fm.status_text[0] = 0;
  if (picker.mode == FM_SAVE && i >= 0 && i < g_fm.entry_count &&
      !(g_fm.entries[i].mode & VFS_MODE_DIR)) pick_name(g_fm.entries[i].name);
  compositor_invalidate(g_fm.window->id);
}

static void picker_error(const char *msg) {
  fm_set_status(&g_fm, msg, 0x00BE4531);
  compositor_invalidate(g_fm.window->id);
}

int fm_picker_open(const char *path) {
  if (!picker.mode) return 0;
  if (picker.mode == FM_SAVE && fm_path_exists(path) && !kstreq(picker.confirm, path)) {
    kstrcpy(picker.confirm, sizeof(picker.confirm), path);
    picker.focus = ACCEPT;
    picker_error(APP_T("Já existe. Substituir o arquivo?", "Replace existing file?",
                         "¿Reemplazar el archivo existente?"));
    return 1;
  }
  if (picker.accept(path)) {
    picker_error(picker.mode == FM_AUDIO ?
        APP_T("Áudio inválido ou fila cheia", "Invalid audio or queue full", "Audio no válido o lista llena") :
        APP_T("Operação indisponível neste local", "Cannot use this location", "Ubicación no disponible"));
  } else picker_finish();
  return 1;
}

static int folder_selected(void) {
  return g_fm.selected >= 0 && g_fm.selected < g_fm.entry_count &&
         (g_fm.entries[g_fm.selected].mode & VFS_MODE_DIR);
}

static void picker_accept(void) {
  if (picker.mode != FM_SAVE || folder_selected()) {
    if (g_fm.selected >= 0) fm_open_entry(&g_fm, g_fm.selected);
    else picker_error(APP_T("Selecione um arquivo", "Select a file", "Selecciona un archivo"));
    return;
  }
  char path[FM_PATH_MAX];
  const char *name = picker.field.name, *start = name;
  while (*start == ' ') ++start;
  if (!*start || kstreq(name, ".") || kstreq(name, "..") || kstrlen(name) >= VFS_NAME_MAX ||
      kstrlen(g_fm.current_path) + kstrlen(name) + 2 > sizeof(path)) {
    picker_error(APP_T("Nome inválido ou longo demais", "Invalid or long name", "Nombre no válido o largo"));
    return;
  }
  fm_join_path(g_fm.current_path, name, path, sizeof(path));
  fm_picker_open(path);
}

static int picker_key(uint32_t key, uint8_t mods) {
  if (!picker.mode) return 0;
  if (key == 27) {
    if (!picker.confirm[0]) { picker_finish(); return 1; }
    picker.confirm[0] = g_fm.status_text[0] = 0;
    picker.focus = FILENAME;
    compositor_invalidate(g_fm.window->id);
    return 1;
  }
  if (key == '\t') {
    picker.focus = (picker.focus + 1) % 4;
    if (picker.focus == FILENAME && picker.mode != FM_SAVE) picker.focus = CANCEL;
    if (picker.focus == FILENAME) g_fm.selected = -1;
  } else if (key == '\r' || key == '\n' || (key == ' ' && picker.focus >= CANCEL)) {
    if (picker.focus == CANCEL) picker_finish();
    else picker_accept();
    return 1;
  } else if (picker.focus == FILENAME && key != KEY_UP && key != KEY_DOWN && key != KEY_F2) {
    name_type(&picker.field, sizeof(picker.field.name), key, mods);
    picker.confirm[0] = g_fm.status_text[0] = 0;
  } else return 0;
  compositor_invalidate(g_fm.window->id);
  return 1;
}

static struct gui_rect picker_rect(struct gui_surface *s, int focus) {
  int y = (int)s->height - 44;
  int right = (int)s->width - 16;
  if (focus == FILENAME) {
    int left = s->width >= FM_SIDEBAR_W + 360 ? FM_SIDEBAR_W + 16 : 16;
    return (struct gui_rect){left, y, s->width - (unsigned)left - 242, 32};
  }
  return (struct gui_rect){right - (focus == ACCEPT ? 112 : 216), y,
                           focus == ACCEPT ? 112u : 94u, 32};
}

int fm_picker_click(int x, int y) {
  struct gui_surface *s = &g_fm.window->surface;
  if (!picker.mode || x < picker_rect(s, FILENAME).x || y < (int)s->height - fm_picker_height()) return 0;
  for (int i = picker.mode == FM_SAVE ? FILENAME : CANCEL; i <= ACCEPT; ++i) {
    struct gui_rect r = picker_rect(s, i);
    if (x < r.x || x >= r.x + (int)r.width || y < r.y || y >= r.y + 32) continue;
    if (i == CANCEL) picker_finish();
    else if (i == ACCEPT) picker_accept();
    else {
      g_fm.selected = -1;
      picker.focus = FILENAME;
      compositor_invalidate(g_fm.window->id);
    }
    break;
  }
  return 1;
}

static void picker_paint(struct gui_surface *s) {
  const struct gui_theme_v2 *t = comp2_theme();
  struct gui_rect box = picker_rect(s, FILENAME);
  if (picker.mode == FM_SAVE) {
    if (picker.focus == FILENAME && !edit.active) {
      name_draw(&picker.field, s, NULL, box, g_fm.window->focused);
    } else {
      comp2_fill_rounded_rect(s, NULL, &box, 6, t->panel_bg, 255);
      comp2_draw_text_ellipsized(s, NULL, box.x + 6, box.y + 8, box.width - 12,
                                 CAPY_FONT_CAPTION, picker.field.name, t->text_primary, 255);
    }
  } else {
    const char *hint = picker.mode == FM_AUDIO ?
      APP_T("Adicionar à fila", "Add to queue", "Añadir a la lista") :
      APP_T("Abrir no Editor", "Open in Editor", "Abrir en el editor");
    comp2_draw_text_ellipsized(s, NULL, box.x, box.y + 8, box.width, CAPY_FONT_BODY,
        g_fm.selected >= 0 ? g_fm.entries[g_fm.selected].name : hint, t->text_primary, 255);
  }
  const char *action = APP_T("Abrir", "Open", "Abrir");
  if (picker.mode == FM_SAVE && !folder_selected())
    action = picker.confirm[0] ? APP_T("Substituir", "Replace", "Reemplazar")
                              : APP_T("Salvar", "Save", "Guardar");
  for (unsigned i = CANCEL; i <= ACCEPT; ++i) {
    const char *label = i == ACCEPT ? action : APP_T("Cancelar", "Cancel", "Cancelar");
    struct gui_rect r = picker_rect(s, i);
    if (picker.focus == i) {
      struct gui_rect ring = {r.x - 3, r.y - 3, r.width + 6, r.height + 6};
      comp2_stroke_rounded_rect(s, NULL, &ring, 11, 2, t->text_primary, 220);
    }
    comp2_fill_rounded_rect(s, NULL, &r, 9, i == ACCEPT ? t->accent : t->panel_bg, 255);
    int inset = ((int)r.width - (int)comp2_measure_text(CAPY_FONT_BODY, label)) / 2;
    comp2_draw_text(s, NULL, r.x + inset, r.y + 8, CAPY_FONT_BODY, label,
                    i == ACCEPT ? 0xFFFFFF : t->text_primary, 255);
  }
}
