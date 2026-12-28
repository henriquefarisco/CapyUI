#include "internal/text_editor_save_dialog.h"
#include "internal/file_manager_internal.h"

#include "auth/session.h"
#include "auth/user.h"
#include "drivers/input/keyboard_compose.h"
#include "drivers/input/keyboard_layout.h"
#include "fs/vfs.h"
#include "gui/compositor_assets_ids.h"
#include "gui/compositor_v2.h"
#include "gui/desktop_icons.h"
#include "lang/app_language.h"
#include "memory/kmem.h"
#include "util/kstring.h"

#include <stddef.h>
#include <stdint.h>

#define SD_CHIP_MAX 4
#define SD_DIR_MAX  128u
#define SD_NAME_MAX 64u
#define SD_ERR_MAX  96u

enum sd_field {
  SD_FIELD_NAME = 0,
  SD_FIELD_DIR = 1
};

enum sd_hover {
  SD_HOV_NONE = 0,
  SD_HOV_SAVE,
  SD_HOV_CANCEL,
  SD_HOV_CLOSE,
  SD_HOV_CHIP
};

struct sd_state {
  int open;
  int focus_field;
  int hover_zone;
  int hover_chip;
  char dir[SD_DIR_MAX];
  char name[SD_NAME_MAX];
  char error[SD_ERR_MAX];
  char chip_labels[SD_CHIP_MAX][24];
  char chip_paths[SD_CHIP_MAX][SD_DIR_MAX];
  int chip_count;
  ed_save_done_fn on_done;
};

static struct sd_state g_sd;

static int sd_in_rect(int32_t x, int32_t y, const struct gui_rect *r) {
  return x >= r->x && y >= r->y &&
         x < r->x + (int32_t)r->width &&
         y < r->y + (int32_t)r->height;
}

static const char *sd_basename(const char *path) {
  const char *base = path;
  if (!path || !path[0]) return "untitled.txt";
  for (const char *p = path; *p; ++p) {
    if (*p == '/' && p[1]) base = p + 1;
  }
  return base[0] ? base : "untitled.txt";
}

int ed_path_has_directory(const char *path) {
  if (!path || !path[0]) return 0;
  for (size_t i = 0u; path[i]; ++i) {
    if (path[i] == '/') return 1;
  }
  return 0;
}

static void sd_trim(char *s) {
  size_t len = kstrlen(s);
  size_t start = 0u;
  while (s[start] == ' ' || s[start] == '\t') start++;
  if (start > 0u) {
    size_t i = 0u;
    while (s[start + i]) { s[i] = s[start + i]; i++; }
    s[i] = '\0';
    len = i;
  }
  while (len > 0u && (s[len - 1u] == ' ' || s[len - 1u] == '\t')) {
    s[--len] = '\0';
  }
}

static int sd_valid_name(const char *name) {
  size_t len = 0u;
  if (!name || !name[0]) return 0;
  if (name[0] == '.' && (name[1] == '\0' || (name[1] == '.' && name[2] == '\0'))) {
    return 0;
  }
  while (name[len]) {
    unsigned char c = (unsigned char)name[len];
    if (c < 0x20u || c == 0x7Fu || c == '/' || c == '\\') return 0;
    len++;
  }
  return len < SD_NAME_MAX;
}

static void sd_join_path(const char *dir, const char *name, char *out,
                         size_t cap) {
  size_t dl;
  if (!out || cap == 0u) return;
  out[0] = '\0';
  if (!dir || !dir[0]) dir = "/";
  kstrcpy(out, cap, dir);
  dl = kstrlen(out);
  while (dl > 1u && out[dl - 1u] == '/') out[--dl] = '\0';
  if (dl == 0u) {
    kstrcpy(out, cap, "/");
    dl = 1u;
  }
  if (out[dl - 1u] != '/') kbuf_append(out, cap, "/");
  kbuf_append(out, cap, name);
}

static int sd_dir_exists(const char *path) {
  struct vfs_stat st;
  if (!path || !path[0] || path[0] != '/') return 0;
  if (kstreq(path, "/")) return 1;
  if (vfs_stat_path(path, &st) != 0) return 0;
  return (st.mode & VFS_MODE_DIR) != 0;
}

static void sd_add_chip(const char *label, const char *path) {
  if (g_sd.chip_count >= SD_CHIP_MAX || !path || !path[0]) return;
  kstrcpy(g_sd.chip_labels[g_sd.chip_count],
          sizeof(g_sd.chip_labels[g_sd.chip_count]), label);
  kstrcpy(g_sd.chip_paths[g_sd.chip_count],
          sizeof(g_sd.chip_paths[g_sd.chip_count]), path);
  g_sd.chip_count++;
}

static void sd_build_chips(void) {
  struct session_context *sess = session_active();
  const struct user_record *user = sess ? session_user(sess) : NULL;
  const char *home = (user && user->home[0]) ? user->home : "";
  g_sd.chip_count = 0;
  if (home[0]) {
    char p[SD_DIR_MAX];
    sd_join_path(home, "Desktop", p, sizeof(p));
    sd_add_chip(APP_T("Mesa", "Desktop", "Escritorio"), p);
    sd_join_path(home, "Documents", p, sizeof(p));
    if (sd_dir_exists(p)) {
      sd_add_chip(APP_T("Documentos", "Documents", "Documentos"), p);
    } else {
      sd_join_path(home, "Documentos", p, sizeof(p));
      if (sd_dir_exists(p)) {
        sd_add_chip(APP_T("Documentos", "Documents", "Documentos"), p);
      } else {
        sd_add_chip(APP_T("In\xc3\xad" "cio", "Home", "Inicio"), home);
      }
    }
    sd_join_path(home, "Downloads", p, sizeof(p));
    if (sd_dir_exists(p)) {
      sd_add_chip("Downloads", p);
    } else if (g_sd.chip_count < SD_CHIP_MAX) {
      sd_add_chip(APP_T("In\xc3\xad" "cio", "Home", "Inicio"), home);
    }
  }
  sd_add_chip(APP_T("Raiz /", "Root /", "Ra\xc3\xadz /"), "/");
}

static void sd_layout(uint32_t sw, uint32_t sh,
                      struct gui_rect *card,
                      struct gui_rect *close_r,
                      struct gui_rect *dir_r,
                      struct gui_rect *name_r,
                      struct gui_rect *cancel_r,
                      struct gui_rect *save_r) {
  uint32_t cw = sw > 84u ? (sw - 64u) : (sw > 24u ? sw - 24u : sw);
  uint32_t ch = 266u;
  if (cw > 460u) cw = 460u;
  if (sh < ch + 24u && sh > 48u) ch = sh - 24u;
  *card = (struct gui_rect){
      (int32_t)(sw > cw ? (sw - cw) / 2u : 0u),
      (int32_t)(sh > ch ? (sh - ch) / 2u : 0u),
      cw, ch};
  if (close_r) {
    *close_r = (struct gui_rect){
        card->x + (int32_t)card->width - 36, card->y + 12, 24u, 24u};
  }
  if (dir_r) {
    *dir_r = (struct gui_rect){
        card->x + 18, card->y + 104, card->width - 36u, 30u};
  }
  if (name_r) {
    *name_r = (struct gui_rect){
        card->x + 18, card->y + 158, card->width - 36u, 30u};
  }
  if (cancel_r) {
    *cancel_r = (struct gui_rect){
        card->x + (int32_t)card->width - 216,
        card->y + (int32_t)card->height - 46,
        94u, 32u};
  }
  if (save_r) {
    *save_r = (struct gui_rect){
        card->x + (int32_t)card->width - 112,
        card->y + (int32_t)card->height - 46,
        94u, 32u};
  }
}

static void sd_chip_rect(const struct gui_rect *card, int idx,
                         struct gui_rect *out) {
  int32_t gap = 8;
  uint32_t avail = card->width > 36u ? card->width - 36u : 120u;
  uint32_t cnt = g_sd.chip_count > 0 ? (uint32_t)g_sd.chip_count : 1u;
  uint32_t w = (avail - gap * (cnt - 1u)) / cnt;
  if (w > 110u) w = 110u;
  *out = (struct gui_rect){
      card->x + 18 + idx * ((int32_t)w + gap),
      card->y + 52,
      w, 26u};
}

int ed_save_dialog_write_file(struct text_editor_app *app, const char *path) {
  const struct user_record *user = session_user(session_active());
  struct vfs_stat st;
  uint64_t length = 0;
  struct file *f;
  if (!app || !path || path[0] != '/') return -1;
  if (vfs_stat_path(path, &st) != 0) {
    if (!user) return -1;
    struct vfs_metadata meta = {user->uid, user->gid, 0600};
    if (vfs_create(path, VFS_MODE_FILE, &meta)) return -1;
    st.size = 0;
  } else if (!(st.mode & VFS_MODE_FILE)) return -1;
  f = vfs_open(path, VFS_OPEN_WRITE);
  if (!f) return -1;
  for (int i = 0; i < app->line_count; ++i) {
    size_t ll = kstrlen(app->lines[i]);
    length += ll + 1u;
    if (ll > 0u && vfs_write(f, app->lines[i], ll) != (long)ll) {
      vfs_close(f);
      return -1;
    }
    if (vfs_write(f, "\n", 1u) != 1) {
      vfs_close(f);
      return -1;
    }
  }
  vfs_close(f);
  return length < st.size ? vfs_truncate(path, length) : 0;
}

static struct text_editor_app *save_owner;
static int save_pick(const char *path) {
  const struct user_record *user = session_user(session_active());
  if (!user || !fm_path_inside_or_same(path, user->home) ||
      ed_save_dialog_write_file(save_owner, path)) return -1;
  if (g_sd.on_done) g_sd.on_done(save_owner, path);
  desktop_icons_refresh();
  return 0;
}

int ed_save_dialog_is_open(void) {
  return g_sd.open;
}

void ed_save_dialog_open(struct text_editor_app *app, ed_save_done_fn on_done) {
  kmemzero(&g_sd, sizeof(g_sd));
  if (app && comp2_theme()->shell_mode == CAPY_SHELL_AGUAS) {
    char dir[FM_PATH_MAX];
    kstrcpy(dir, sizeof(dir), fm_initial_path());
    if (ed_path_has_directory(app->path)) {
      kstrcpy(dir, sizeof(dir), app->path);
      size_t n = (size_t)(sd_basename(app->path) - app->path);
      if (n) dir[n - 1] = 0;
    }
    save_owner = app;
    g_sd.on_done = on_done;
    fm_picker_start(app->window, FM_SAVE, dir, sd_basename(app->path), save_pick);
    return;
  }
  g_sd.open = 1;
  g_sd.focus_field = SD_FIELD_NAME;
  g_sd.hover_chip = -1;
  g_sd.on_done = on_done;
  sd_build_chips();
  if (app && ed_path_has_directory(app->path)) {
    size_t last_slash = 0u;
    for (size_t i = 0u; app->path[i]; ++i) {
      if (app->path[i] == '/') last_slash = i;
    }
    if (last_slash == 0u) {
      kstrcpy(g_sd.dir, sizeof(g_sd.dir), "/");
    } else {
      size_t n = last_slash < sizeof(g_sd.dir) - 1u ? last_slash : sizeof(g_sd.dir) - 1u;
      kmemcpy(g_sd.dir, app->path, n);
      g_sd.dir[n] = '\0';
    }
    kstrcpy(g_sd.name, sizeof(g_sd.name), sd_basename(app->path));
  } else {
    if (g_sd.chip_count > 1 && sd_dir_exists(g_sd.chip_paths[1])) {
      kstrcpy(g_sd.dir, sizeof(g_sd.dir), g_sd.chip_paths[1]);
    } else if (g_sd.chip_count > 0 && sd_dir_exists(g_sd.chip_paths[0])) {
      kstrcpy(g_sd.dir, sizeof(g_sd.dir), g_sd.chip_paths[0]);
    } else {
      kstrcpy(g_sd.dir, sizeof(g_sd.dir), "/");
    }
    kstrcpy(g_sd.name, sizeof(g_sd.name),
            (app && app->path[0]) ? sd_basename(app->path) : "untitled.txt");
  }
}

void ed_save_dialog_close(void) {
  g_sd.open = 0;
  g_sd.error[0] = '\0';
  g_sd.on_done = NULL;
  comp2_blur_cache_invalidate_all();
  compositor_invalidate_all();
}

static void sd_confirm(struct text_editor_app *app) {
  char full_path[EDITOR_PATH_MAX];
  char dir_clean[SD_DIR_MAX];
  char name_clean[SD_NAME_MAX];
  if (!app) return;
  kstrcpy(dir_clean, sizeof(dir_clean), g_sd.dir);
  kstrcpy(name_clean, sizeof(name_clean), g_sd.name);
  sd_trim(dir_clean);
  sd_trim(name_clean);
  if (!dir_clean[0] || dir_clean[0] != '/') {
    kstrcpy(g_sd.error, sizeof(g_sd.error),
            APP_T("A pasta deve come\xc3\xa7" "ar com /.",
                  "Folder must start with /.",
                  "La carpeta debe empezar con /."));
    return;
  }
  if (!sd_dir_exists(dir_clean)) {
    kstrcpy(g_sd.error, sizeof(g_sd.error),
            APP_T("Pasta n\xc3\xa3" "o encontrada.",
                  "Folder not found.",
                  "Carpeta no encontrada."));
    return;
  }
  if (!sd_valid_name(name_clean)) {
    kstrcpy(g_sd.error, sizeof(g_sd.error),
            APP_T("Nome de arquivo inv\xc3\xa1" "lido.",
                  "Invalid file name.",
                  "Nombre de archivo inv\xc3\xa1" "lido."));
    return;
  }
  sd_join_path(dir_clean, name_clean, full_path, sizeof(full_path));
  if (ed_save_dialog_write_file(app, full_path) != 0) {
    kstrcpy(g_sd.error, sizeof(g_sd.error),
            APP_T("N\xc3\xa3" "o foi poss\xc3\xad" "vel gravar neste local.",
                  "Unable to write to this location.",
                  "No se pudo guardar en esta ubicaci\xc3\xb3" "n."));
    return;
  }
  {
    ed_save_done_fn done = g_sd.on_done;
    ed_save_dialog_close();
    if (done) done(app, full_path);
    desktop_icons_refresh();
  }
}

void ed_save_dialog_paint(struct text_editor_app *app) {
  struct gui_surface *s;
  struct gui_rect scrim, card, close_r, dir_r, name_r, cancel_r, save_r;
  char preview[EDITOR_PATH_MAX];
  int32_t body_h, cap_h;
  if (!g_sd.open || !app || !app->window) return;
  s = &app->window->surface;
  scrim = (struct gui_rect){0, 0, s->width, s->height};
  body_h = (int32_t)comp2_text_line_height(CAPY_FONT_BODY);
  cap_h = (int32_t)comp2_text_line_height(CAPY_FONT_CAPTION);
  sd_layout(s->width, s->height, &card, &close_r, &dir_r, &name_r,
            &cancel_r, &save_r);

  comp2_fill_rect_alpha(s, NULL, &scrim, 0x00040A12u, 150u);
  comp2_draw_shadow(s, NULL, &card, 16u, 8, 18u, 0x00000000u, 120u);
  comp2_fill_rounded_rect(s, NULL, &card, 16u, 0x00152230u, 250u);
  comp2_stroke_rounded_rect(s, NULL, &card, 16u, 1u, 0x0040627Cu, 225u);

  comp2_draw_icon(s, NULL, card.x + 18, card.y + 15, 16u,
                  CAPY_ICON_FOLDER, 0x0066EDD2u, 255u);
  comp2_draw_text(s, NULL, card.x + 42, card.y + 13, CAPY_FONT_HEADING,
                  APP_T("Salvar arquivo como", "Save file as",
                        "Guardar archivo como"),
                  0x00F2F7FCu, 255u);
  if (g_sd.hover_zone == SD_HOV_CLOSE) {
    comp2_fill_rounded_rect(s, NULL, &close_r, 6u, 0x002C4257u, 255u);
  }
  comp2_draw_icon(s, NULL, close_r.x + 5, close_r.y + 5, 14u,
                  CAPY_ICON_WINDOW_CLOSE, 0x00B8CADBu, 255u);

  for (int i = 0; i < g_sd.chip_count; ++i) {
    struct gui_rect cr;
    int active = kstreq(g_sd.dir, g_sd.chip_paths[i]);
    int hov = (g_sd.hover_zone == SD_HOV_CHIP && g_sd.hover_chip == i);
    sd_chip_rect(&card, i, &cr);
    comp2_fill_rounded_rect(s, NULL, &cr, 8u,
                            active ? 0x00187262u : (hov ? 0x00253A4Eu : 0x001C2C3Cu),
                            255u);
    comp2_stroke_rounded_rect(s, NULL, &cr, 8u, 1u,
                              active ? 0x005EEAD4u : 0x00344C64u, 210u);
    comp2_draw_text_ellipsized(s, NULL, cr.x + 8,
                               cr.y + ((int32_t)cr.height - cap_h) / 2,
                               cr.width > 16u ? cr.width - 16u : 24u,
                               CAPY_FONT_CAPTION, g_sd.chip_labels[i],
                               active ? 0x00FFFFFFu : 0x00D0DFECu, 255u);
  }

  comp2_draw_text(s, NULL, dir_r.x, dir_r.y - 17, CAPY_FONT_CAPTION,
                  APP_T("Pasta de destino", "Destination folder",
                        "Carpeta de destino"),
                  0x009DB4C9u, 255u);
  comp2_fill_rounded_rect(s, NULL, &dir_r, 8u, 0x000B1520u, 255u);
  comp2_stroke_rounded_rect(s, NULL, &dir_r, 8u, 1u,
                            (g_sd.focus_field == SD_FIELD_DIR) ? 0x005EEAD4u : 0x00334A60u,
                            235u);
  comp2_draw_text_ellipsized(s, &dir_r, dir_r.x + 10,
                             dir_r.y + ((int32_t)dir_r.height - body_h) / 2,
                             dir_r.width > 20u ? dir_r.width - 20u : 60u,
                             CAPY_FONT_BODY, g_sd.dir, 0x00EEF5FAu, 255u);

  comp2_draw_text(s, NULL, name_r.x, name_r.y - 17, CAPY_FONT_CAPTION,
                  APP_T("Nome do arquivo", "File name", "Nombre del archivo"),
                  0x009DB4C9u, 255u);
  comp2_fill_rounded_rect(s, NULL, &name_r, 8u, 0x000B1520u, 255u);
  comp2_stroke_rounded_rect(s, NULL, &name_r, 8u, 1u,
                            (g_sd.focus_field == SD_FIELD_NAME) ? 0x005EEAD4u : 0x00334A60u,
                            235u);
  comp2_draw_text_ellipsized(s, &name_r, name_r.x + 10,
                             name_r.y + ((int32_t)name_r.height - body_h) / 2,
                             name_r.width > 20u ? name_r.width - 20u : 60u,
                             CAPY_FONT_BODY, g_sd.name, 0x00FFFFFFu, 255u);
  {
    const char *txt = (g_sd.focus_field == SD_FIELD_NAME) ? g_sd.name : g_sd.dir;
    const struct gui_rect *fr = (g_sd.focus_field == SD_FIELD_NAME) ? &name_r : &dir_r;
    int32_t cx = fr->x + 10 + (int32_t)comp2_measure_text(CAPY_FONT_BODY, txt);
    if (cx > fr->x + (int32_t)fr->width - 8) cx = fr->x + (int32_t)fr->width - 8;
    struct gui_rect caret = {cx, fr->y + 6, 2u, fr->height - 12u};
    comp2_fill_rect_alpha(s, fr, &caret, 0x005EEAD4u, 255u);
  }

  if (g_sd.error[0]) {
    comp2_draw_text_ellipsized(s, NULL, card.x + 18, card.y + 196,
                               card.width - 36u, CAPY_FONT_CAPTION,
                               g_sd.error, 0x00FF8A92u, 255u);
  } else {
    sd_join_path(g_sd.dir, g_sd.name, preview, sizeof(preview));
    comp2_draw_text_ellipsized(s, NULL, card.x + 18, card.y + 196,
                               card.width - 36u, CAPY_FONT_CAPTION,
                               preview, 0x007C95AEu, 255u);
  }

  comp2_fill_rounded_rect(s, NULL, &cancel_r, 9u,
                          (g_sd.hover_zone == SD_HOV_CANCEL) ? 0x002B4054u : 0x001D2D3Eu,
                          255u);
  comp2_stroke_rounded_rect(s, NULL, &cancel_r, 9u, 1u, 0x003D5670u, 210u);
  {
    const char *cl = APP_T("Cancelar", "Cancel", "Cancelar");
    int32_t lw = (int32_t)comp2_measure_text(CAPY_FONT_BODY, cl);
    comp2_draw_text(s, NULL, cancel_r.x + ((int32_t)cancel_r.width - lw) / 2,
                    cancel_r.y + ((int32_t)cancel_r.height - body_h) / 2,
                    CAPY_FONT_BODY, cl, 0x00DCE8F4u, 255u);
  }

  comp2_fill_rounded_rect(s, NULL, &save_r, 9u,
                          (g_sd.hover_zone == SD_HOV_SAVE) ? 0x0020BC72u : 0x0018A964u,
                          255u);
  {
    const char *sl = APP_T("Salvar", "Save", "Guardar");
    int32_t lw = (int32_t)comp2_measure_text(CAPY_FONT_BODY, sl);
    comp2_draw_text(s, NULL, save_r.x + ((int32_t)save_r.width - lw) / 2,
                    save_r.y + ((int32_t)save_r.height - body_h) / 2,
                    CAPY_FONT_BODY, sl, 0x00FFFFFFu, 255u);
  }
}

int ed_save_dialog_handle_key(struct text_editor_app *app, uint32_t keycode,
                              char ch) {
  char *buf;
  size_t cap;
  if (!g_sd.open) return 0;
  if (keycode == 27u || ch == 0x1B) {
    ed_save_dialog_close();
    return 1;
  }
  if (ch == '\t' || keycode == KEY_UP || keycode == KEY_DOWN) {
    g_sd.focus_field = (g_sd.focus_field == SD_FIELD_NAME) ? SD_FIELD_DIR : SD_FIELD_NAME;
    g_sd.error[0] = '\0';
    return 1;
  }
  if (ch == '\n' || ch == '\r') {
    sd_confirm(app);
    return 1;
  }
  buf = (g_sd.focus_field == SD_FIELD_NAME) ? g_sd.name : g_sd.dir;
  cap = (g_sd.focus_field == SD_FIELD_NAME) ? sizeof(g_sd.name) : sizeof(g_sd.dir);
  if (ch == '\b' || keycode == '\b') {
    size_t len = kstrlen(buf);
    while (len > 0u) {
      uint8_t prev = (uint8_t)buf[--len];
      if ((prev & 0xC0u) != 0x80u) break;
    }
    buf[len] = '\0';
    g_sd.error[0] = '\0';
    return 1;
  }
  if (ch == 0x15) {
    buf[0] = '\0';
    g_sd.error[0] = '\0';
    return 1;
  }
  if (keycode < 0x100u && ch != 0) {
    char u8[4];
    unsigned n = keyboard_compose_cp850_to_utf8((unsigned char)ch, u8);
    if (n > 0u) {
      size_t len = kstrlen(buf);
      if (len + n < cap) {
        for (unsigned k = 0u; k < n; ++k) buf[len + k] = u8[k];
        buf[len + n] = '\0';
        g_sd.error[0] = '\0';
      }
    }
  }
  return 1;
}

int ed_save_dialog_handle_mouse(struct text_editor_app *app, int32_t lx,
                                int32_t ly, uint8_t btns) {
  struct gui_rect card, close_r, dir_r, name_r, cancel_r, save_r;
  if (!g_sd.open || !app || !app->window) return 0;
  if (!(btns & 1u)) return 1;
  sd_layout(app->window->surface.width, app->window->surface.height,
            &card, &close_r, &dir_r, &name_r, &cancel_r, &save_r);
  if (sd_in_rect(lx, ly, &close_r) || sd_in_rect(lx, ly, &cancel_r)) {
    ed_save_dialog_close();
    return 1;
  }
  if (sd_in_rect(lx, ly, &save_r)) {
    sd_confirm(app);
    return 1;
  }
  if (sd_in_rect(lx, ly, &dir_r)) {
    g_sd.focus_field = SD_FIELD_DIR;
    g_sd.error[0] = '\0';
    return 1;
  }
  if (sd_in_rect(lx, ly, &name_r)) {
    g_sd.focus_field = SD_FIELD_NAME;
    g_sd.error[0] = '\0';
    return 1;
  }
  for (int i = 0; i < g_sd.chip_count; ++i) {
    struct gui_rect cr;
    sd_chip_rect(&card, i, &cr);
    if (sd_in_rect(lx, ly, &cr)) {
      kstrcpy(g_sd.dir, sizeof(g_sd.dir), g_sd.chip_paths[i]);
      g_sd.error[0] = '\0';
      return 1;
    }
  }
  return 1;
}

int ed_save_dialog_handle_hover(uint32_t sw, uint32_t sh, int32_t lx,
                                int32_t ly) {
  struct gui_rect card, close_r, dir_r, name_r, cancel_r, save_r;
  int nz = SD_HOV_NONE;
  int nc = -1;
  if (!g_sd.open) return 0;
  sd_layout(sw, sh, &card, &close_r, &dir_r, &name_r, &cancel_r, &save_r);
  if (sd_in_rect(lx, ly, &close_r)) nz = SD_HOV_CLOSE;
  else if (sd_in_rect(lx, ly, &cancel_r)) nz = SD_HOV_CANCEL;
  else if (sd_in_rect(lx, ly, &save_r)) nz = SD_HOV_SAVE;
  else {
    for (int i = 0; i < g_sd.chip_count; ++i) {
      struct gui_rect cr;
      sd_chip_rect(&card, i, &cr);
      if (sd_in_rect(lx, ly, &cr)) { nz = SD_HOV_CHIP; nc = i; break; }
    }
  }
  if (nz != g_sd.hover_zone || nc != g_sd.hover_chip) {
    g_sd.hover_zone = nz;
    g_sd.hover_chip = nc;
    return 1;
  }
  return 0;
}
