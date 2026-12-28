/* src/gui/desktop/desktop_icons_context.c
 *
 * Right-click context menu and validated create/rename prompts for the
 * desktop icons grid.
 */

#include "gui/desktop_icons.h"
#include "internal/desktop_icons_internal.h"
#include "gui/compositor.h"
#include "gui/context_menu.h"
#include "gui/inline_prompt.h"
#include "../file_interaction.h"
#include "../file_activity.h"
#include "apps/file_manager.h"
#include "apps/settings.h"
#include "core/system_init.h"
#include "gui/compositor_v2.h"
#include "lang/app_language.h"
#include "fs/vfs.h"
#include <stddef.h>

extern struct system_settings g_shell_settings;

static int di_has_suffix_ci(const char *s, const char *suf) {
  size_t sl = 0u, xl = 0u;
  if (!s || !suf) return 0;
  while (s[sl]) sl++;
  while (suf[xl]) xl++;
  if (sl < xl) return 0;
  for (size_t i = 0u; i < xl; ++i) {
    char a = s[sl - xl + i], b = suf[i];
    if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
    if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
    if (a != b) return 0;
  }
  return 1;
}

static int di_is_image(const char *name) {
  return di_has_suffix_ci(name, ".png") || di_has_suffix_ci(name, ".jpg") ||
         di_has_suffix_ci(name, ".jpeg") || di_has_suffix_ci(name, ".bmp");
}

static void di_rename_submit(const char *new_name, void *ctx);
static void di_create_submit(const char *new_name, void *ctx);

static void di_trim_name(const char *in, char *out, uint32_t cap) {
  uint32_t start = 0u, end = 0u, i = 0u;
  if (!out || cap == 0u) return;
  out[0] = '\0';
  if (!in) return;
  while (in[start] == ' ' || in[start] == '\t') start++;
  end = start;
  while (in[end]) end++;
  while (end > start && (in[end - 1u] == ' ' || in[end - 1u] == '\t')) end--;
  while (start + i < end && i + 1u < cap) {
    out[i] = in[start + i];
    i++;
  }
  out[i] = '\0';
}

static int di_valid_entry_name(const char *name) {
  uint32_t len = 0u;
  if (!name || !name[0]) return 0;
  if (name[0] == '.' && (name[1] == '\0' || (name[1] == '.' && name[2] == '\0'))) {
    return 0;
  }
  while (name[len]) {
    unsigned char c = (unsigned char)name[len];
    if (c < 0x20u || c == 0x7Fu || c == '/' || c == '\\') return 0;
    len++;
  }
  return len < DESKTOP_ICONS_NAME_MAX;
}

static int di_name_exists(const char *name, int ignore_idx) {
  for (uint32_t i = 0u; i < g_di.count; ++i) {
    const char *a = g_di.entries[i].name;
    const char *b = name;
    if ((int)i == ignore_idx) continue;
    while (*a && *a == *b) { a++; b++; }
    if (*a == '\0' && *b == '\0') return 1;
  }
  return 0;
}

static void di_clamp_prompt_pos(int32_t *x, int32_t *y) {
  uint32_t sw = 0u, sh = 0u;
  compositor_screen_size(&sw, &sh);
  if (*x < 12) *x = 12;
  if (*y < 42) *y = 42;
  if (sw > 280u && *x > (int32_t)(sw - 276u)) *x = (int32_t)(sw - 276u);
  if (sh > 160u && *y > (int32_t)(sh - 148u)) *y = (int32_t)(sh - 148u);
}

static struct name_edit edit;
static char original[DESKTOP_ICONS_NAME_MAX];

void di_edit_reset(void) { edit.active = 0; }

static void di_begin(int idx) {
  const struct di_entry *e = &g_di.entries[idx];
  g_di.selected = idx;
  di_strcpy(original, e->name, sizeof(original));
  name_begin(&edit, original, e->mode & VFS_MODE_DIR);
  compositor_invalidate_all();
}

static void di_create(int folder) {
  char path[256], name[DESKTOP_ICONS_NAME_MAX];
  struct vfs_metadata meta = {0, 0, 0x1FF};
  if (!g_di.path[0] || g_di.count >= DESKTOP_ICONS_MAX) return;
  int32_t x, y;
  di_icon_position(g_di.count, &x, &y);
  if ((uint32_t)x + DESKTOP_ICON_CELL_W + DESKTOP_ICON_PAD_RIGHT > g_di.screen_w) {
    file_manager_open_at(g_di.path);
    return;
  }
  for (unsigned i = 0; i <= DESKTOP_ICONS_MAX; ++i) {
    kstrcpy(name, sizeof(name), folder ? APP_T("Nova pasta", "New folder", "Nueva carpeta")
                                       : APP_T("Arquivo", "File", "Archivo"));
    if (i) {
      kbuf_append(name, sizeof(name), "_");
      kbuf_append_u32(name, sizeof(name), i);
    }
    if (!folder) kbuf_append(name, sizeof(name), ".txt");
    if (di_name_exists(name, -1)) continue;
    if (kstrlen(g_di.path) + kstrlen(name) + 2 > sizeof(path)) return;
    di_join(g_di.path, name, path, sizeof(path));
    if (vfs_create(path, folder ? VFS_MODE_DIR : VFS_MODE_FILE, &meta) != 0) return;
    file_activity_note(path, FILE_CHANGED);
    desktop_icons_refresh();
    for (uint32_t j = 0; j < g_di.count; ++j)
      if (kstreq(g_di.entries[j].name, name)) { di_begin((int)j); break; }
    return;
  }
}

int di_edit_finish(void) {
  if (!edit.active) return 1;
  char clean[DESKTOP_ICONS_NAME_MAX], src[256], dst[256];
  di_trim_name(edit.name, clean, sizeof(clean));
  if (!kstreq(original, clean)) {
    if (!di_valid_entry_name(clean) || di_name_exists(clean, -1) ||
        kstrlen(g_di.path) + kstrlen(clean) + 2 > sizeof(dst) ||
        kstrlen(g_di.path) + kstrlen(original) + 2 > sizeof(src)) goto invalid;
    di_join(g_di.path, original, src, sizeof(src));
    di_join(g_di.path, clean, dst, sizeof(dst));
    if (fm_path_exists(dst) || vfs_rename(src, dst) != 0) goto invalid;
    file_activity_move(src, dst);
    desktop_icons_refresh();
    for (uint32_t i = 0; i < g_di.count; ++i)
      if (kstreq(g_di.entries[i].name, clean)) g_di.selected = (int)i;
  }
  di_edit_reset();
  compositor_invalidate_all();
  return 1;
invalid:
  edit.failed = 1;
  compositor_invalidate_all();
  return 0;
}

int di_edit_key(uint32_t key) {
  if (key == KEY_F2 && !edit.active && !g_di.drag_active &&
      g_di.selected >= 0 && g_di.selected < (int)g_di.count &&
      !compositor_focused_window() && !context_menu_is_open() && !inline_prompt_is_open()) {
    di_begin(g_di.selected);
    return 1;
  }
  if (!edit.active) return 0;
  if (key == KEY_SUPER || key == KEY_ALT_TAB || key == KEY_CLOSE_WIN) {
    di_edit_reset();
    compositor_invalidate_all();
    return 0;
  }
  if (key == '\r' || key == '\n') { di_edit_finish(); return 1; }
  if (key == 27u) di_edit_reset();
  else name_type(&edit, DESKTOP_ICONS_NAME_MAX, key, 0);
  compositor_invalidate_all();
  return 1;
}

int di_edit_tick(void) {
  if (!name_advance(&edit)) return 0;
  int32_t x, y;
  di_icon_position((uint32_t)g_di.selected, &x, &y);
  struct gui_rect box = {x, y + 43, DESKTOP_ICON_CELL_W, 26};
  compositor_invalidate_desktop_rect(&box);
  return 1;
}

int di_edit_paint(struct gui_surface *s, const struct gui_rect *clip, int idx, int x, int y) {
  if (!edit.active || idx != g_di.selected) return 0;
  struct gui_rect box = {x, y + 43, DESKTOP_ICON_CELL_W, 26};
  name_draw(&edit, s, clip, box, 1);
  return 1;
}

static void di_ctx_pick(uint16_t action_id, void *ctx) {
  (void)ctx;
  if (comp2_theme()->shell_mode == CAPY_SHELL_AGUAS) {
    if (action_id == DI_CTX_NEW_FILE || action_id == DI_CTX_NEW_DIR) {
      di_create(action_id == DI_CTX_NEW_DIR);
      return;
    }
    if (action_id == DI_CTX_RENAME && g_di.selected >= 0 && g_di.selected < (int)g_di.count) {
      di_begin(g_di.selected);
      return;
    }
  }
  switch (action_id) {
    case DI_CTX_OPEN:
      di_open_entry(g_di.selected);
      break;
    case DI_CTX_DELETE: {
      if (g_di.selected < 0 || g_di.selected >= (int)g_di.count) return;
      di_request_delete_selected();
      break;
    }
    case DI_CTX_RENAME: {
      int32_t ix = 0, iy = 0;
      if (g_di.selected < 0 || g_di.selected >= (int)g_di.count) return;
      g_di.pending_action = DI_CTX_RENAME;
      g_di.pending_target = g_di.selected;
      di_icon_position((uint32_t)g_di.selected, &ix, &iy);
      iy += (int32_t)DESKTOP_ICON_CELL_H + 4;
      di_clamp_prompt_pos(&ix, &iy);
      inline_prompt_show(APP_T("Renomear item:", "Rename item:",
                                "Renombrar elemento:"),
                         g_di.entries[g_di.selected].name,
                         ix, iy, di_rename_submit, NULL);
      break;
    }
    case DI_CTX_NEW_FILE: {
      int32_t px = (int32_t)DESKTOP_ICON_PAD_LEFT + 20;
      int32_t py = 72;
      g_di.pending_action = DI_CTX_NEW_FILE;
      g_di.pending_target = -1;
      di_clamp_prompt_pos(&px, &py);
      inline_prompt_show(APP_T("Nome do arquivo:", "New file name:",
                                "Nombre del archivo:"),
                         APP_T("novo_arquivo.txt", "new_file.txt",
                               "nuevo_archivo.txt"),
                         px, py, di_create_submit, NULL);
      break;
    }
    case DI_CTX_NEW_DIR: {
      int32_t px = (int32_t)DESKTOP_ICON_PAD_LEFT + 20;
      int32_t py = 72;
      g_di.pending_action = DI_CTX_NEW_DIR;
      g_di.pending_target = -1;
      di_clamp_prompt_pos(&px, &py);
      inline_prompt_show(APP_T("Nome da pasta:", "New folder name:",
                                "Nombre de la carpeta:"),
                         APP_T("nova_pasta", "new_folder", "nueva_carpeta"),
                         px, py, di_create_submit, NULL);
      break;
    }
    case DI_CTX_REFRESH:
      desktop_icons_refresh();
      break;
    case DI_CTX_CHANGE_WALLPAPER:
      settings_open_appearance();
      break;
    case DI_CTX_SET_WALLPAPER: {
      char img_path[256];
      if (g_di.selected < 0 || g_di.selected >= (int)g_di.count) return;
      di_join(g_di.path, g_di.entries[g_di.selected].name, img_path, sizeof(img_path));
      if (comp2_wallpaper_set_custom_file(img_path) == 0) {
        di_strcpy(g_shell_settings.wallpaper, img_path,
                  (uint32_t)sizeof(g_shell_settings.wallpaper));
        (void)system_save_settings(&g_shell_settings);
        compositor_invalidate_all();
      }
      break;
    }
    default: break;
  }
}

static void di_rename_submit(const char *new_name, void *ctx) {
  char clean[DESKTOP_ICONS_NAME_MAX];
  char src[256], dst[256];
  int target = g_di.pending_target;
  (void)ctx;
  g_di.pending_action = 0;
  g_di.pending_target = -1;
  if (target < 0 || target >= (int)g_di.count) return;
  di_trim_name(new_name, clean, sizeof(clean));
  if (!di_valid_entry_name(clean)) return;
  if (di_name_exists(clean, target)) return;
  di_join(g_di.path, g_di.entries[target].name, src, sizeof(src));
  di_join(g_di.path, clean, dst, sizeof(dst));
  (void)vfs_rename(src, dst);
  desktop_icons_refresh();
  for (uint32_t i = 0u; i < g_di.count; ++i) {
    const char *a = g_di.entries[i].name;
    const char *b = clean;
    while (*a && *a == *b) { a++; b++; }
    if (*a == '\0' && *b == '\0') {
      g_di.selected = (int)i;
      break;
    }
  }
  compositor_invalidate_all();
}

static void di_create_submit(const char *new_name, void *ctx) {
  char clean[DESKTOP_ICONS_NAME_MAX];
  char path[256];
  int action = g_di.pending_action;
  (void)ctx;
  g_di.pending_action = 0;
  g_di.pending_target = -1;
  di_trim_name(new_name, clean, sizeof(clean));
  if (!di_valid_entry_name(clean)) return;
  if (di_name_exists(clean, -1)) return;
  di_join(g_di.path, clean, path, sizeof(path));
  if (action == DI_CTX_NEW_FILE) {
    struct vfs_metadata meta = {0, 0, 0x1FF};
    (void)vfs_create(path, VFS_MODE_FILE, &meta);
  } else if (action == DI_CTX_NEW_DIR) {
    struct vfs_metadata meta = {0, 0, 0x1FF};
    (void)vfs_create(path, VFS_MODE_DIR, &meta);
  }
  desktop_icons_refresh();
  for (uint32_t i = 0u; i < g_di.count; ++i) {
    const char *a = g_di.entries[i].name;
    const char *b = clean;
    while (*a && *a == *b) { a++; b++; }
    if (*a == '\0' && *b == '\0') {
      g_di.selected = (int)i;
      break;
    }
  }
  compositor_invalidate_all();
}

void desktop_icons_handle_context(int32_t sx, int32_t sy) {
  int hit = desktop_icons_hit_test(sx, sy);
  if (hit >= 0) g_di.selected = hit;
  else g_di.selected = -1;

  struct context_menu_item items[CONTEXT_MENU_MAX_ITEMS];
  for (uint32_t i = 0; i < CONTEXT_MENU_MAX_ITEMS; ++i) {
    items[i].label[0] = '\0';
    items[i].action_id = 0;
    items[i].enabled = 1;
    items[i].reserved = 0;
  }
  uint32_t n = 0;
  if (hit >= 0) {
    di_strcpy(items[n].label, APP_T("Abrir", "Open", "Abrir"),
              CONTEXT_MENU_LABEL_MAX);
    items[n++].action_id = DI_CTX_OPEN;
    if (!(g_di.entries[hit].mode & VFS_MODE_DIR) &&
        di_is_image(g_di.entries[hit].name)) {
      di_strcpy(items[n].label,
                APP_T("Definir como papel de parede", "Set as Wallpaper",
                      "Establecer como fondo"),
                CONTEXT_MENU_LABEL_MAX);
      items[n++].action_id = DI_CTX_SET_WALLPAPER;
    }
    di_strcpy(items[n].label, APP_T("Renomear", "Rename", "Renombrar"),
              CONTEXT_MENU_LABEL_MAX);
    items[n++].action_id = DI_CTX_RENAME;
    di_strcpy(items[n].label, APP_T("Apagar", "Delete", "Borrar"),
              CONTEXT_MENU_LABEL_MAX);
    items[n++].action_id = DI_CTX_DELETE;
    items[n++].label[0] = '\0';
    di_strcpy(items[n].label, APP_T("Atualizar", "Refresh", "Actualizar"),
              CONTEXT_MENU_LABEL_MAX);
    items[n++].action_id = DI_CTX_REFRESH;
  } else {
    di_strcpy(items[n].label,
              APP_T("Novo arquivo", "New File", "Nuevo archivo"),
              CONTEXT_MENU_LABEL_MAX);
    items[n].enabled = g_di.path[0] != 0;
    items[n++].action_id = DI_CTX_NEW_FILE;
    di_strcpy(items[n].label,
              APP_T("Nova pasta", "New Folder", "Nueva carpeta"),
              CONTEXT_MENU_LABEL_MAX);
    items[n].enabled = g_di.path[0] != 0;
    items[n++].action_id = DI_CTX_NEW_DIR;
    items[n++].label[0] = '\0';
    di_strcpy(items[n].label, APP_T("Atualizar", "Refresh", "Actualizar"),
              CONTEXT_MENU_LABEL_MAX);
    items[n++].action_id = DI_CTX_REFRESH;
    items[n++].label[0] = '\0';
    di_strcpy(items[n].label,
              APP_T("Alterar papel de parede...", "Change Wallpaper...",
                    "Cambiar fondo de pantalla..."),
              CONTEXT_MENU_LABEL_MAX);
    items[n++].action_id = DI_CTX_CHANGE_WALLPAPER;
  }
  context_menu_show(items, n, sx, sy, di_ctx_pick, NULL);
}
