#include "apps/file_manager.h"
#include "auth/session.h"
#include "fs/vfs.h"
#include "gui/compositor.h"
#include "gui/compositor_assets_ids.h"
#include "gui/compositor_v2.h"
#include "internal/file_manager_internal.h"
#include "lang/app_language.h"
#include "util/kstring.h"

#include <stddef.h>
#include <stdint.h>

#define FM_SIDEBAR_W 168
#define FM_AGUAS_TOPBAR_H 52
#define FM_AGUAS_STATUS_H 24
#define FM_THUMB_W 60
#define FM_THUMB_H 42
#define FM_THUMB_SLOTS 4

struct fm_thumb_slot {
  char path[FM_PATH_MAX];
  int valid;
  uint32_t pixels[FM_THUMB_W * FM_THUMB_H];
};

static int g_fm_grid_mode = 1;
static struct fm_thumb_slot g_thumbs[FM_THUMB_SLOTS];
static uint32_t g_thumb_next = 0u;
static int g_fm_hover_zone = 0; /* 0=none, 1=sidebar, 2=toolbar, 3=entry */
static int g_fm_hover_idx = -1;

static uint32_t fm_hover_bg(uint32_t base, int hovered) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  if (!hovered) return base;
  return comp2_adjust_brightness(base, t2->dark_mode ? 118u : 94u);
}

static int fm_has_ext(const char *name, const char *ext) {
  size_t nl = kstrlen(name);
  size_t el = kstrlen(ext);
  if (nl < el) return 0;
  for (size_t i = 0u; i < el; ++i) {
    char a = name[nl - el + i];
    char b = ext[i];
    if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
    if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
    if (a != b) return 0;
  }
  return 1;
}

static int fm_is_image_name(const char *name) {
  return fm_has_ext(name, ".jpg") || fm_has_ext(name, ".jpeg") ||
         fm_has_ext(name, ".png") || fm_has_ext(name, ".bmp");
}

static int fm_is_audio_name(const char *name) {
  return fm_has_ext(name, ".wav") || fm_has_ext(name, ".ogg");
}

static int fm_is_video_name(const char *name) {
  return fm_has_ext(name, ".mp4") || fm_has_ext(name, ".mkv") ||
         fm_has_ext(name, ".webm") || fm_has_ext(name, ".avi") ||
         fm_has_ext(name, ".y4m") || fm_has_ext(name, ".capyv");
}

static const struct fm_thumb_slot *fm_find_thumb(const char *full_path) {
  for (int i = 0; i < FM_THUMB_SLOTS; ++i) {
    if (g_thumbs[i].valid && kstreq(g_thumbs[i].path, full_path)) {
      return &g_thumbs[i];
    }
  }
  return NULL;
}

void file_manager_aguas_prepare_thumbs(struct file_manager_app *app) {
  static uint8_t scratch_img[131072];
  int decoded = 0;
  if (!app) return;
  for (int i = 0; i < FM_THUMB_SLOTS; ++i) g_thumbs[i].valid = 0;

  for (int i = 0; i < app->entry_count && decoded < FM_THUMB_SLOTS; ++i) {
    char full[FM_PATH_MAX];
    struct vfs_stat st;
    struct file *f;
    long n;
    struct fm_thumb_slot *slot;
    if (app->entries[i].mode & VFS_MODE_DIR) continue;
    if (!fm_is_image_name(app->entries[i].name)) continue;
    fm_join_path(app->current_path, app->entries[i].name, full, sizeof(full));
    if (vfs_stat_path(full, &st) != VFS_OK || st.size == 0u ||
        st.size > sizeof(scratch_img)) {
      continue;
    }
    f = vfs_open(full, VFS_OPEN_READ);
    if (!f) continue;
    n = vfs_read(f, scratch_img, (size_t)st.size);
    vfs_close(f);
    if (n <= 0) continue;
    slot = &g_thumbs[g_thumb_next % FM_THUMB_SLOTS];
    g_thumb_next++;
    if (comp2_decode_thumbnail_xrgb(scratch_img, (size_t)n, slot->pixels,
                                    FM_THUMB_W, FM_THUMB_H) == 0) {
      kstrcpy(slot->path, sizeof(slot->path), full);
      slot->valid = 1;
      decoded++;
    }
  }
}

static void fm_blit_thumb(struct gui_surface *s, int32_t x, int32_t y,
                          const struct fm_thumb_slot *slot) {
  uint32_t stride = s->pitch / 4u;
  for (uint32_t r = 0u; r < FM_THUMB_H; ++r) {
    int32_t py = y + (int32_t)r;
    uint32_t *line;
    if (py < 0 || (uint32_t)py >= s->height) continue;
    line = s->pixels + (size_t)py * stride;
    for (uint32_t c = 0u; c < FM_THUMB_W; ++c) {
      int32_t px = x + (int32_t)c;
      if (px < 0 || (uint32_t)px >= s->width) continue;
      line[px] = slot->pixels[r * FM_THUMB_W + c];
    }
  }
}

static void fm_sidebar_places(char out_paths[7][FM_PATH_MAX],
                              const char *out_labels[7], uint16_t out_icons[7]) {
  const char *home = fm_initial_path();
  kstrcpy(out_paths[0], FM_PATH_MAX, home);
  out_labels[0] = "In\xc3\xad" "cio";
  out_icons[0] = CAPY_ICON_HOME;

  fm_join_path(home, "Desktop", out_paths[1], FM_PATH_MAX);
  out_labels[1] = "Mesa";
  out_icons[1] = CAPY_ICON_MONITOR;

  fm_join_path(home, "Documentos", out_paths[2], FM_PATH_MAX);
  out_labels[2] = "Documentos";
  out_icons[2] = CAPY_ICON_FILE_TEXT;

  fm_join_path(home, "Downloads", out_paths[3], FM_PATH_MAX);
  out_labels[3] = "Downloads";
  out_icons[3] = CAPY_ICON_DOWNLOAD;

  fm_join_path(home, "Imagens", out_paths[4], FM_PATH_MAX);
  out_labels[4] = "Imagens";
  out_icons[4] = CAPY_ICON_IMAGE;

  fm_join_path(home, "Musicas", out_paths[5], FM_PATH_MAX);
  out_labels[5] = "M\xc3\xbasicas";
  out_icons[5] = CAPY_ICON_MUSIC;

  fm_join_path(home, "Videos", out_paths[6], FM_PATH_MAX);
  out_labels[6] = "V\xc3\xad" "deos";
  out_icons[6] = CAPY_ICON_VIDEO;
}

static void fm_grid_metrics(uint32_t surface_w, int32_t *out_x0, int32_t *out_cw,
                            int32_t *out_ch, int *out_cols) {
  int32_t cw = 104;
  int32_t ch = 96;
  int32_t avail = (int32_t)surface_w - FM_SIDEBAR_W - 24;
  int cols = avail / (cw + 10);
  if (cols < 2) cols = 2;
  if (out_x0) *out_x0 = FM_SIDEBAR_W + 14;
  if (out_cw) *out_cw = cw;
  if (out_ch) *out_ch = ch;
  if (out_cols) *out_cols = cols;
}

static void paint_toolbar_btn(struct gui_surface *s, int32_t x, int32_t y,
                              uint32_t w, uint16_t icon, const char *txt,
                              uint32_t bg, uint32_t fg, int hovered,
                              int draw_up_glyph, int draw_refresh_glyph) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  struct gui_rect r = {x, y, w, 28u};
  comp2_fill_rounded_rect(s, NULL, &r, 8u, fm_hover_bg(bg, hovered), 255u);
  comp2_stroke_rounded_rect(s, NULL, &r, 8u, 1u,
                            hovered ? t2->accent : t2->border_subtle,
                            hovered ? 225u : 180u);
  if (draw_up_glyph) {
    int32_t cx = x + (int32_t)w / 2;
    int32_t cy = y + 14;
    comp2_draw_line_aa(s, NULL, cx - 5, cy + 2, cx, cy - 3, fg, 255u);
    comp2_draw_line_aa(s, NULL, cx, cy - 3, cx + 5, cy + 2, fg, 255u);
  } else if (draw_refresh_glyph) {
    int32_t cx = x + (int32_t)w / 2;
    int32_t cy = y + 14;
    comp2_draw_line_aa(s, NULL, cx - 5, cy, cx - 1, cy - 4, fg, 255u);
    comp2_draw_line_aa(s, NULL, cx - 1, cy - 4, cx + 4, cy - 2, fg, 255u);
    comp2_draw_line_aa(s, NULL, cx + 5, cy, cx + 1, cy + 4, fg, 255u);
    comp2_draw_line_aa(s, NULL, cx + 1, cy + 4, cx - 4, cy + 2, fg, 255u);
  } else if (icon != CAPY_ICON_COUNT) {
    comp2_draw_icon(s, NULL, x + (txt ? 7 : ((int32_t)w - 16) / 2), y + 6,
                    16u, icon, fg, 255u);
  }
  if (txt) {
    comp2_draw_text(s, NULL, x + (icon != CAPY_ICON_COUNT ? 25 : 8), y + 6,
                    CAPY_FONT_CAPTION, txt, fg, 255u);
  }
}

int file_manager_aguas_paint(struct file_manager_app *app) {
  struct gui_surface *s;
  const struct gui_theme_v2 *t2 = comp2_theme();
  char place_paths[7][FM_PATH_MAX];
  const char *place_labels[7];
  uint16_t place_icons[7];
  if (!app || !app->window || t2->shell_mode != CAPY_SHELL_AGUAS ||
      app->window->surface.width < 360u) {
    return -1;
  }
  s = &app->window->surface;

  /* Background + Sidebar */
  {
    struct gui_rect bg = {0, 0, s->width, s->height};
    struct gui_rect sb = {0, 0, FM_SIDEBAR_W, s->height};
    struct gui_rect div_r = {FM_SIDEBAR_W, 0, 1u, s->height};
    comp2_fill_rect_alpha(s, NULL, &bg, t2->card_bg, 255u);
    comp2_fill_rect_alpha(s, NULL, &sb, t2->sidebar_bg, 255u);
    comp2_fill_rect_alpha(s, NULL, &div_r, t2->border_subtle, 220u);
  }

  fm_sidebar_places(place_paths, place_labels, place_icons);
  comp2_draw_text(s, NULL, 16, 14, CAPY_FONT_CAPTION, "Locais",
                  t2->text_secondary, 255u);
  for (int i = 0; i < 7; ++i) {
    struct gui_rect pr = {10, 34 + i * 32, FM_SIDEBAR_W - 20u, 28u};
    int active = fm_path_equal(app->current_path, place_paths[i]);
    int hov = (g_fm_hover_zone == 1 && g_fm_hover_idx == i);
    if (active) comp2_fill_rounded_rect(s, NULL, &pr, 9u, t2->selection_bg, 255u);
    else if (hov) comp2_fill_rounded_rect(s, NULL, &pr, 9u, fm_hover_bg(t2->card_bg, 1), 200u);
    comp2_draw_icon(s, NULL, pr.x + 10, pr.y + 6, 16u, place_icons[i],
                    active ? t2->accent : t2->text_secondary, 255u);
    comp2_draw_text(s, NULL, pr.x + 32, pr.y + 6, CAPY_FONT_BODY,
                    place_labels[i],
                    active ? t2->selection_fg : t2->text_primary, 255u);
  }

  /* Bottom storage card in sidebar (01-arquivos.png) */
  if (s->height > 290u) {
    struct gui_rect scard = {12, (int32_t)s->height - 76, FM_SIDEBAR_W - 24u, 62u};
    struct gui_rect m_bg = {scard.x + 10, scard.y + 42, scard.width - 20u, 6u};
    struct gui_rect m_fg = {m_bg.x, m_bg.y, (m_bg.width * 62u) / 100u, 6u};
    comp2_fill_rounded_rect(s, NULL, &scard, 12u, t2->card_bg, 235u);
    comp2_stroke_rounded_rect(s, NULL, &scard, 12u, 1u, t2->border_subtle, 180u);
    comp2_draw_text(s, NULL, scard.x + 10, scard.y + 8, CAPY_FONT_CAPTION,
                    "Disco CapyOS", t2->text_primary, 255u);
    comp2_draw_text(s, NULL, scard.x + 10, scard.y + 24, CAPY_FONT_CAPTION,
                    "Sistema nativo", t2->text_secondary, 255u);
    comp2_fill_rounded_rect(s, NULL, &m_bg, 3u, t2->sidebar_bg, 255u);
    comp2_fill_rounded_rect(s, NULL, &m_fg, 3u, t2->accent, 255u);
  }

  /* Top breadcrumb & toolbar */
  {
    int32_t tx = FM_SIDEBAR_W + 14;
    int32_t rx = (int32_t)s->width - 236;
    struct gui_rect path_pill = {tx + 70, 12,
                                 rx > tx + 80 ? (uint32_t)(rx - (tx + 78)) : 90u,
                                 28u};
    struct gui_rect tsep = {FM_SIDEBAR_W + 1, FM_AGUAS_TOPBAR_H - 1,
                            s->width - FM_SIDEBAR_W - 1u, 1u};

    paint_toolbar_btn(s, tx, 12, 30u, CAPY_ICON_CHEVRON_LEFT, NULL,
                      t2->sidebar_bg,
                      app->previous_path[0] ? t2->text_primary
                                            : t2->text_secondary,
                      g_fm_hover_zone == 2 && g_fm_hover_idx == 0, 0, 0);
    paint_toolbar_btn(s, tx + 34, 12, 30u, CAPY_ICON_COUNT, NULL,
                      t2->sidebar_bg, t2->text_primary,
                      g_fm_hover_zone == 2 && g_fm_hover_idx == 1, 1, 0);

    comp2_fill_rounded_rect(s, NULL, &path_pill, 9u, t2->sidebar_bg, 255u);
    comp2_stroke_rounded_rect(s, NULL, &path_pill, 9u, 1u, t2->border_subtle,
                              180u);
    comp2_draw_text_ellipsized(s, NULL, path_pill.x + 10, path_pill.y + 6,
                               path_pill.width - 20u, CAPY_FONT_BODY,
                               app->current_path, t2->text_primary, 255u);

    paint_toolbar_btn(s, rx, 12, 30u,
                      g_fm_grid_mode ? CAPY_ICON_LIST : CAPY_ICON_GRID, NULL,
                      t2->sidebar_bg, t2->text_primary,
                      g_fm_hover_zone == 2 && g_fm_hover_idx == 2, 0, 0);
    paint_toolbar_btn(s, rx + 34, 12, 54u, CAPY_ICON_PLUS, "Arq",
                      t2->sidebar_bg, t2->text_primary,
                      g_fm_hover_zone == 2 && g_fm_hover_idx == 3, 0, 0);
    paint_toolbar_btn(s, rx + 92, 12, 62u, CAPY_ICON_PLUS, "Pasta",
                      t2->sidebar_bg, t2->text_primary,
                      g_fm_hover_zone == 2 && g_fm_hover_idx == 4, 0, 0);
    paint_toolbar_btn(s, rx + 158, 12, 30u, CAPY_ICON_COUNT, NULL,
                      t2->sidebar_bg, t2->text_primary,
                      g_fm_hover_zone == 2 && g_fm_hover_idx == 5, 0, 1);
    paint_toolbar_btn(s, rx + 192, 12, 34u, CAPY_ICON_TRASH, NULL,
                      app->selected >= 0 ? t2->danger_bg : t2->sidebar_bg,
                      app->selected >= 0 ? t2->danger_fg : t2->text_secondary,
                      g_fm_hover_zone == 2 && g_fm_hover_idx == 6, 0, 0);
    comp2_fill_rect_alpha(s, NULL, &tsep, t2->border_subtle, 180u);
  }

  /* File Grid or List */
  {
    int32_t body_y = FM_AGUAS_TOPBAR_H + 10;
    int32_t body_bot = (int32_t)s->height - FM_AGUAS_STATUS_H;
    if (g_fm_grid_mode) {
      int32_t gx0 = 0, cw = 0, ch = 0;
      int cols = 0;
      fm_grid_metrics(s->width, &gx0, &cw, &ch, &cols);
      for (int i = app->scroll_offset; i < app->entry_count; ++i) {
        int rel = i - app->scroll_offset;
        int col = rel % cols;
        int row = rel / cols;
        struct gui_rect card = {gx0 + col * (cw + 10), body_y + row * (ch + 10),
                                (uint32_t)cw, (uint32_t)ch};
        struct fm_entry *e = &app->entries[i];
        int sel = (i == app->selected);
        int hov = (g_fm_hover_zone == 3 && g_fm_hover_idx == i);
        const struct fm_thumb_slot *thumb = NULL;
        char full[FM_PATH_MAX];
        if (card.y + (int32_t)card.height > body_bot) break;

        if (sel || hov) {
          comp2_draw_shadow(s, NULL, &card, 14u, 3, 8u, t2->shadow_rgb,
                            t2->dark_mode ? 54u : 28u);
        }
        comp2_fill_rounded_rect(s, NULL, &card, 14u,
                                sel ? t2->selection_bg
                                    : fm_hover_bg(t2->sidebar_bg, hov),
                                (sel || hov) ? 255u : 195u);
        comp2_stroke_rounded_rect(s, NULL, &card, 14u, sel ? 2u : 1u,
                                  (sel || hov) ? t2->accent : t2->border_subtle,
                                  220u);

        fm_join_path(app->current_path, e->name, full, sizeof(full));
        if (!(e->mode & VFS_MODE_DIR) && fm_is_image_name(e->name)) {
          thumb = fm_find_thumb(full);
        }
        if (thumb) {
          fm_blit_thumb(s, card.x + (cw - FM_THUMB_W) / 2, card.y + 12, thumb);
        } else {
          uint16_t ic = (e->mode & VFS_MODE_DIR)
                            ? CAPY_ICON_FOLDER
                            : (fm_is_image_name(e->name)
                                   ? CAPY_ICON_IMAGE
                                   : (fm_is_video_name(e->name)
                                          ? CAPY_ICON_VIDEO
                                          : (fm_is_audio_name(e->name)
                                                 ? CAPY_ICON_MUSIC
                                                 : CAPY_ICON_FILE_TEXT)));
          uint32_t ic_col = (e->mode & VFS_MODE_DIR)
                                ? (t2->dark_mode ? 0x0066EDD2u : 0x001E6FD9u)
                                : t2->text_secondary;
          comp2_draw_icon(s, NULL, card.x + (cw - 32) / 2, card.y + 18, 32u,
                          ic, ic_col, 255u);
        }
        comp2_draw_text_ellipsized(s, NULL, card.x + 8, card.y + ch - 26,
                                   (uint32_t)cw - 16u, CAPY_FONT_CAPTION,
                                   e->name, t2->text_primary, 255u);
      }
    } else {
      int32_t y = body_y;
      uint32_t rw = s->width > (uint32_t)(FM_SIDEBAR_W + 28)
                        ? s->width - (uint32_t)(FM_SIDEBAR_W + 28)
                        : 120u;
      for (int i = app->scroll_offset;
           i < app->entry_count && y + 30 <= body_bot; ++i) {
        struct fm_entry *e = &app->entries[i];
        struct gui_rect row_r = {FM_SIDEBAR_W + 14, y, rw, 28u};
        int sel = (i == app->selected);
        int hov = (g_fm_hover_zone == 3 && g_fm_hover_idx == i);
        if (sel) comp2_fill_rounded_rect(s, NULL, &row_r, 8u, t2->selection_bg, 255u);
        else if (hov) comp2_fill_rounded_rect(s, NULL, &row_r, 8u, fm_hover_bg(t2->sidebar_bg, 1), 220u);
        comp2_draw_icon(s, NULL, row_r.x + 8, row_r.y + 6, 16u,
                        (e->mode & VFS_MODE_DIR)
                            ? CAPY_ICON_FOLDER
                            : (fm_is_image_name(e->name)
                                   ? CAPY_ICON_IMAGE
                                   : (fm_is_video_name(e->name)
                                          ? CAPY_ICON_VIDEO
                                          : (fm_is_audio_name(e->name)
                                                 ? CAPY_ICON_MUSIC
                                                 : CAPY_ICON_FILE_TEXT))),
                        (e->mode & VFS_MODE_DIR) ? t2->accent
                                                 : t2->text_secondary,
                        255u);
        comp2_draw_text_ellipsized(s, NULL, row_r.x + 32, row_r.y + 6,
                                   rw - 44u, CAPY_FONT_BODY, e->name,
                                   t2->text_primary, 255u);
        y += 32;
      }
    }
  }

  /* Status bar */
  {
    int32_t sy = (int32_t)s->height - FM_AGUAS_STATUS_H;
    struct gui_rect ssep = {FM_SIDEBAR_W + 1, sy, s->width - FM_SIDEBAR_W - 1u, 1u};
    comp2_fill_rect_alpha(s, NULL, &ssep, t2->border_subtle, 180u);
    comp2_draw_text_ellipsized(s, NULL, FM_SIDEBAR_W + 14, sy + 5,
                               s->width - FM_SIDEBAR_W - 28u, CAPY_FONT_CAPTION,
                               app->status_text[0] ? app->status_text
                                                   : app->current_path,
                               t2->text_secondary, 255u);
  }
  return 0;
}

int file_manager_aguas_handle_click(struct file_manager_app *app, int32_t x,
                                    int32_t y) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  char place_paths[7][FM_PATH_MAX];
  const char *place_labels[7];
  uint16_t place_icons[7];
  uint32_t sw;
  if (!app || !app->window || t2->shell_mode != CAPY_SHELL_AGUAS ||
      app->window->surface.width < 360u) {
    return -1;
  }
  sw = app->window->surface.width;

  /* Sidebar quick places */
  if (x < FM_SIDEBAR_W) {
    fm_sidebar_places(place_paths, place_labels, place_icons);
    for (int i = 0; i < 7; ++i) {
      if (y >= 34 + i * 32 && y < 62 + i * 32) {
        file_manager_navigate(app, place_paths[i]);
        return 0;
      }
    }
    return 0;
  }

  /* Toolbar actions */
  if (y < FM_AGUAS_TOPBAR_H) {
    int32_t tx = FM_SIDEBAR_W + 14;
    int32_t rx = (int32_t)sw - 236;
    if (x >= tx && x < tx + 30 && y >= 12 && y < 40) {
      file_manager_navigate_back(app);
      return 0;
    }
    if (x >= tx + 34 && x < tx + 64 && y >= 12 && y < 40) {
      file_manager_navigate_up(app);
      return 0;
    }
    if (x >= rx && x < rx + 30 && y >= 12 && y < 40) {
      g_fm_grid_mode = !g_fm_grid_mode;
      compositor_invalidate(app->window->id);
      return 0;
    }
    if (x >= rx + 34 && x < rx + 88 && y >= 12 && y < 40) {
      char path[FM_PATH_MAX];
      if (fm_unique_path(app, "novo_arquivo", ".txt", path, sizeof(path)) == 0 &&
          vfs_create(path, VFS_MODE_FILE, NULL) == 0) {
        fm_set_ok_status(app, "Arquivo criado");
        file_manager_load_path(app, app->current_path, 1);
      }
      return 0;
    }
    if (x >= rx + 92 && x < rx + 154 && y >= 12 && y < 40) {
      char path[FM_PATH_MAX];
      if (fm_unique_path(app, "nova_pasta", NULL, path, sizeof(path)) == 0 &&
          vfs_create(path, VFS_MODE_DIR, NULL) == 0) {
        fm_set_ok_status(app, "Pasta criada");
        file_manager_load_path(app, app->current_path, 1);
      }
      return 0;
    }
    if (x >= rx + 158 && x < rx + 188 && y >= 12 && y < 40) {
      file_manager_load_path(app, app->current_path, 1);
      return 0;
    }
    if (x >= rx + 192 && x < rx + 226 && y >= 12 && y < 40 && app->selected >= 0) {
      fm_request_delete_selected(app);
      return 0;
    }
    return 0;
  }

  /* Entry hit-test */
  {
    int32_t body_y = FM_AGUAS_TOPBAR_H + 10;
    int hit = -1;
    if (g_fm_grid_mode) {
      int32_t gx0 = 0, cw = 0, ch = 0;
      int cols = 0;
      fm_grid_metrics(sw, &gx0, &cw, &ch, &cols);
      for (int i = app->scroll_offset; i < app->entry_count; ++i) {
        int rel = i - app->scroll_offset;
        int col = rel % cols;
        int row = rel / cols;
        int32_t cx = gx0 + col * (cw + 10);
        int32_t cy = body_y + row * (ch + 10);
        if (x >= cx && x < cx + cw && y >= cy && y < cy + ch) {
          hit = i;
          break;
        }
      }
    } else {
      if (y >= body_y) {
        int idx = app->scroll_offset + (y - body_y) / 32;
        if (idx >= 0 && idx < app->entry_count) hit = idx;
      }
    }
    if (hit >= 0) {
      int same = (app->selected == hit);
      app->selected = hit;
      compositor_invalidate(app->window->id);
      if (same) fm_open_entry(app, hit);
    } else {
      app->selected = -1;
      compositor_invalidate(app->window->id);
    }
  }
  return 0;
}

void file_manager_aguas_handle_hover(struct file_manager_app *app, int32_t x,
                                     int32_t y) {
  int next_zone = 0;
  int next_idx = -1;
  uint32_t sw;
  if (!app || !app->window || comp2_theme()->shell_mode != CAPY_SHELL_AGUAS) {
    return;
  }
  sw = app->window->surface.width;
  if (x < FM_SIDEBAR_W) {
    for (int i = 0; i < 7; ++i) {
      if (y >= 34 + i * 32 && y < 62 + i * 32) {
        next_zone = 1;
        next_idx = i;
        break;
      }
    }
  } else if (y < FM_AGUAS_TOPBAR_H && y >= 12 && y < 40) {
    int32_t tx = FM_SIDEBAR_W + 14;
    int32_t rx = (int32_t)sw - 236;
    if (x >= tx && x < tx + 30) { next_zone = 2; next_idx = 0; }
    else if (x >= tx + 34 && x < tx + 64) { next_zone = 2; next_idx = 1; }
    else if (x >= rx && x < rx + 30) { next_zone = 2; next_idx = 2; }
    else if (x >= rx + 34 && x < rx + 88) { next_zone = 2; next_idx = 3; }
    else if (x >= rx + 92 && x < rx + 154) { next_zone = 2; next_idx = 4; }
    else if (x >= rx + 158 && x < rx + 188) { next_zone = 2; next_idx = 5; }
    else if (x >= rx + 192 && x < rx + 226) { next_zone = 2; next_idx = 6; }
  } else {
    int32_t body_y = FM_AGUAS_TOPBAR_H + 10;
    if (g_fm_grid_mode) {
      int32_t gx0 = 0, cw = 0, ch = 0;
      int cols = 0;
      fm_grid_metrics(sw, &gx0, &cw, &ch, &cols);
      for (int i = app->scroll_offset; i < app->entry_count; ++i) {
        int rel = i - app->scroll_offset;
        int32_t cx = gx0 + (rel % cols) * (cw + 10);
        int32_t cy = body_y + (rel / cols) * (ch + 10);
        if (x >= cx && x < cx + cw && y >= cy && y < cy + ch) {
          next_zone = 3;
          next_idx = i;
          break;
        }
      }
    } else if (y >= body_y) {
      int idx = app->scroll_offset + (y - body_y) / 32;
      if (idx >= 0 && idx < app->entry_count) {
        next_zone = 3;
        next_idx = idx;
      }
    }
  }
  if (next_zone != g_fm_hover_zone || next_idx != g_fm_hover_idx) {
    g_fm_hover_zone = next_zone;
    g_fm_hover_idx = next_idx;
    compositor_invalidate(app->window->id);
  }
}
