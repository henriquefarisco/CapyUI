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
#include "apps/text_editor.h"
#include "apps/file_manager.h"
#include "lang/app_language.h"
#include "fs/vfs.h"
#include <stddef.h>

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

static void di_ctx_pick(uint16_t action_id, void *ctx) {
  (void)ctx;
  switch (action_id) {
    case DI_CTX_OPEN: {
      if (g_di.selected < 0 || g_di.selected >= (int)g_di.count) return;
      char path[256];
      di_join(g_di.path, g_di.entries[g_di.selected].name, path,
              sizeof(path));
      if (g_di.entries[g_di.selected].mode & VFS_MODE_DIR) {
        file_manager_open_at(path);
      } else if (di_is_text(g_di.entries[g_di.selected].name)) {
        text_editor_open(path);
      }
      break;
    }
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
    items[n++].action_id = DI_CTX_NEW_FILE;
    di_strcpy(items[n].label,
              APP_T("Nova pasta", "New Folder", "Nueva carpeta"),
              CONTEXT_MENU_LABEL_MAX);
    items[n++].action_id = DI_CTX_NEW_DIR;
    items[n++].label[0] = '\0';
    di_strcpy(items[n].label, APP_T("Atualizar", "Refresh", "Actualizar"),
              CONTEXT_MENU_LABEL_MAX);
    items[n++].action_id = DI_CTX_REFRESH;
  }
  context_menu_show(items, n, sx, sy, di_ctx_pick, NULL);
}
