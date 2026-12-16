#include "apps/file_manager.h"
#include "auth/session.h"
#include "fs/capyfs_v3.h"
#include "fs/vfs.h"
#include "gui/compositor.h"
#include "gui/compositor_assets_ids.h"
#include "gui/compositor_v2.h"
#include "internal/file_manager_internal.h"
#include "lang/app_language.h"
#include "util/kstring.h"

#include <stddef.h>
#include <stdint.h>

#define FM_SIDEBAR_W 180
#define FM_AGUAS_TOPBAR_H 54
#define FM_AGUAS_STATUS_H 26
#define FM_THUMB_W 60
#define FM_THUMB_H 42
#define FM_THUMB_SLOTS 4

extern void file_manager_navigate_forward(struct file_manager_app *app);
extern int file_manager_can_go_back(const struct file_manager_app *app);
extern int file_manager_can_go_forward(void);

struct fm_thumb_slot {
  char path[FM_PATH_MAX];
  int valid;
  uint32_t pixels[FM_THUMB_W * FM_THUMB_H];
};

struct fm_tb_layout {
  struct gui_rect back;
  struct gui_rect fwd;
  struct gui_rect up;
  struct gui_rect path;
  struct gui_rect view;
  struct gui_rect new_file;
  struct gui_rect new_dir;
  struct gui_rect refresh;
  struct gui_rect del;
};

static int g_fm_grid_mode = 1;
static struct fm_thumb_slot g_thumbs[FM_THUMB_SLOTS];
static uint32_t g_thumb_next = 0u;
static int g_fm_hover_zone = 0; /* 0=none, 1=sidebar, 2=toolbar, 3=entry */
static int g_fm_hover_idx = -1;
static uint64_t g_fm_disk_used_bytes = 0u;
static uint64_t g_fm_disk_total_bytes = 0u;
static int g_fm_disk_valid = 0;

static int fm_pt_in_rect(const struct gui_rect *r, int32_t x, int32_t y) {
  return x >= r->x && x < r->x + (int32_t)r->width &&
         y >= r->y && y < r->y + (int32_t)r->height;
}

static uint32_t fm_hover_bg(uint32_t base, int hovered) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  if (!hovered) return base;
  return comp2_adjust_brightness(base, t2->dark_mode ? 118u : 104u);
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

static void fm_refresh_storage_stats(void) {
  struct super_block *root = vfs_root();
  if (!root || !root->bdev || root->bdev->block_count == 0u ||
      root->bdev->block_size == 0u) {
    return;
  }
  uint64_t total_bytes =
      (uint64_t)root->bdev->block_count * (uint64_t)root->bdev->block_size;
  uint64_t used_bytes = (total_bytes * 55u) / 100u;
  if (root->root && root->root->inode &&
      capyfs_v3_is_v3_inode(root->root->inode)) {
    uint64_t free_blks = 0u;
    if (capyfs_v3_free_blocks(root->root->inode, &free_blks) == 0) {
      uint64_t free_bytes = free_blks * (uint64_t)CAPYFS_V3_BLOCK_SIZE;
      used_bytes = (total_bytes > free_bytes) ? (total_bytes - free_bytes) : 0u;
    }
  }
  g_fm_disk_total_bytes = total_bytes;
  g_fm_disk_used_bytes = used_bytes;
  g_fm_disk_valid = 1;
}

static void fm_format_storage_line(char *out, size_t cap, uint32_t *out_pct) {
  if (!g_fm_disk_valid) fm_refresh_storage_stats();
  if (!g_fm_disk_valid || g_fm_disk_total_bytes == 0u) {
    if (out_pct) *out_pct = 55u;
    kstrcpy(out, cap, "142 GB de 256 GB (55%)");
    return;
  }
  uint32_t pct = (uint32_t)((g_fm_disk_used_bytes * 100u +
                             g_fm_disk_total_bytes / 2u) /
                            g_fm_disk_total_bytes);
  if (g_fm_disk_used_bytes > 0u && pct == 0u) pct = 1u;
  if (pct > 100u) pct = 100u;
  if (out_pct) *out_pct = pct;

  out[0] = '\0';
  if (g_fm_disk_total_bytes >= (1024ULL * 1024ULL * 1024ULL)) {
    uint64_t used_gb = (g_fm_disk_used_bytes + (512ULL << 20)) >> 30;
    uint64_t tot_gb = (g_fm_disk_total_bytes + (512ULL << 20)) >> 30;
    if (tot_gb == 0u) tot_gb = 1u;
    kbuf_append_u64(out, cap, used_gb);
    kbuf_append(out, cap, " GB de ");
    kbuf_append_u64(out, cap, tot_gb);
    kbuf_append(out, cap, " GB (");
  } else if (g_fm_disk_total_bytes >= (1024ULL * 1024ULL)) {
    uint64_t used_mb = (g_fm_disk_used_bytes + (512ULL << 10)) >> 20;
    uint64_t tot_mb = (g_fm_disk_total_bytes + (512ULL << 10)) >> 20;
    if (tot_mb == 0u) tot_mb = 1u;
    kbuf_append_u64(out, cap, used_mb);
    kbuf_append(out, cap, " MB de ");
    kbuf_append_u64(out, cap, tot_mb);
    kbuf_append(out, cap, " MB (");
  } else {
    uint64_t used_kb = (g_fm_disk_used_bytes + 512ULL) >> 10;
    uint64_t tot_kb = (g_fm_disk_total_bytes + 512ULL) >> 10;
    if (tot_kb == 0u) tot_kb = 1u;
    kbuf_append_u64(out, cap, used_kb);
    kbuf_append(out, cap, " KB de ");
    kbuf_append_u64(out, cap, tot_kb);
    kbuf_append(out, cap, " KB (");
  }
  kbuf_append_u32(out, cap, pct);
  kbuf_append(out, cap, "%)");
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
  fm_refresh_storage_stats();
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

static uint32_t g_fm_folder_cache[48u * 38u];
static uint32_t g_fm_folder_cache_bg = 0xFFFFFFFFu;
static int g_fm_folder_cache_ready = 0;

static void fm_draw_blue_folder(struct gui_surface *s, int32_t x, int32_t y,
                                int compact) {
  if (compact) {
    struct gui_rect tab = {x, y, 9u, 5u};
    struct gui_rect back = {x, y + 2, 18u, 11u};
    struct gui_rect front = {x, y + 4, 18u, 11u};
    comp2_fill_rounded_rect(s, NULL, &tab, 2u, 0x002374E1u, 255u);
    comp2_fill_rounded_rect(s, NULL, &back, 2u, 0x002374E1u, 255u);
    comp2_fill_rounded_rect_vgrad(s, NULL, &front, 3u,
                                  0x004FA4FFu, 0x001E6EE0u, 255u);
    return;
  }
  const struct gui_theme_v2 *t2 = comp2_theme();
  uint32_t bg_hint = t2->dark_mode ? 0x001E2E40u : 0x00EEF6F7u;
  if (!g_fm_folder_cache_ready || g_fm_folder_cache_bg != bg_hint) {
    struct gui_surface cs = {g_fm_folder_cache, 48u, 38u, 48u * 4u};
    struct gui_rect tab = {0, 0, 22u, 12u};
    struct gui_rect back = {0, 5, 48u, 28u};
    struct gui_rect sheen = {4, 8, 40u, 4u};
    struct gui_rect front = {0, 10, 48u, 28u};
    struct gui_rect top_hi = {4, 11, 40u, 1u};
    struct gui_rect bot_rim = {5, 37, 38u, 1u};
    for (uint32_t i = 0u; i < 48u * 38u; ++i) {
      g_fm_folder_cache[i] = 0xFF000000u | bg_hint;
    }
    comp2_fill_rounded_rect(&cs, NULL, &tab, 4u, 0x002374E1u, 255u);
    comp2_fill_rounded_rect(&cs, NULL, &back, 5u, 0x002374E1u, 255u);
    comp2_fill_rounded_rect(&cs, NULL, &sheen, 2u, 0x0092CBFFu, 165u);
    comp2_fill_rounded_rect_vgrad(&cs, NULL, &front, 6u,
                                  0x004FA4FFu, 0x001E6EE0u, 255u);
    comp2_fill_rect_alpha(&cs, NULL, &top_hi, 0x00A8DCFFu, 175u);
    comp2_stroke_rounded_rect(&cs, NULL, &front, 6u, 1u, 0x00185BC0u, 130u);
    comp2_fill_rect_alpha(&cs, NULL, &bot_rim, 0x0013489Au, 180u);
    g_fm_folder_cache_bg = bg_hint;
    g_fm_folder_cache_ready = 1;
  }
  uint32_t pitch_px = s->pitch / 4u;
  for (int32_t r = 0; r < 38; ++r) {
    int32_t py = y + r;
    if (py < 0 || (uint32_t)py >= s->height) continue;
    uint32_t *dline = s->pixels + (size_t)py * pitch_px;
    const uint32_t *srow = g_fm_folder_cache + (size_t)r * 48u;
    for (int32_t c = 0; c < 48; ++c) {
      int32_t px = x + c;
      if (px < 0 || (uint32_t)px >= s->width) continue;
      uint32_t val = srow[c];
      if ((val & 0xFF000000u) == 0u) dline[px] = val;
    }
  }
}

static void fm_draw_drive_icon(struct gui_surface *s, int32_t x, int32_t y) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  struct gui_rect body = {x, y, 24u, 20u};
  struct gui_rect bay = {x + 3, y + 12, 18u, 5u};
  uint32_t fill = t2->dark_mode ? 0x002A3C4Fu : 0x00DCE7EAu;
  uint32_t stroke = t2->dark_mode ? 0x0056728Cu : 0x008FA6ACu;
  uint32_t slot = t2->dark_mode ? 0x001A2736u : 0x009FB4BAu;
  uint32_t led = t2->dark_mode ? 0x003EE0B8u : 0x000A8B6Cu;
  comp2_fill_rounded_rect(s, NULL, &body, 5u, fill, 255u);
  comp2_stroke_rounded_rect(s, NULL, &body, 5u, 1u, stroke, 210u);
  comp2_fill_rounded_rect(s, NULL, &bay, 2u, slot, 220u);
  comp2_draw_circle_aa(s, NULL, x + 7, y + 6, 2, stroke, 220u);
  comp2_draw_circle_aa(s, NULL, x + 12, y + 6, 2, stroke, 220u);
  comp2_draw_circle_aa(s, NULL, x + 18, y + 14, 1, led, 255u);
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

static void fm_compute_toolbar_layout(uint32_t sw, struct fm_tb_layout *tb) {
  int32_t tx = FM_SIDEBAR_W + 14;
  int32_t y = 13;
  uint32_t nf_w = sw >= 660u ? 84u : 68u;
  uint32_t nd_w = sw >= 660u ? 74u : 62u;
  uint32_t right_w = 28u + 6u + nf_w + 6u + nd_w + 6u + 28u + 6u + 30u;
  int32_t rx = (int32_t)sw - (int32_t)right_w - 14;
  int32_t path_x = tx + 98;
  uint32_t path_w = (rx > path_x + 76) ? (uint32_t)(rx - path_x - 8) : 68u;

  tb->back = (struct gui_rect){tx, y, 28u, 28u};
  tb->fwd = (struct gui_rect){tx + 32, y, 28u, 28u};
  tb->up = (struct gui_rect){tx + 64, y, 28u, 28u};
  tb->path = (struct gui_rect){path_x, y, path_w, 28u};
  tb->view = (struct gui_rect){rx, y, 28u, 28u};
  tb->new_file = (struct gui_rect){rx + 34, y, nf_w, 28u};
  tb->new_dir = (struct gui_rect){rx + 34 + (int32_t)nf_w + 6, y, nd_w, 28u};
  tb->refresh = (struct gui_rect){
      tb->new_dir.x + (int32_t)nd_w + 6, y, 28u, 28u};
  tb->del = (struct gui_rect){tb->refresh.x + 34, y, 30u, 28u};
}

static void fm_grid_metrics(uint32_t surface_w, int32_t *out_x0, int32_t *out_cw,
                            int32_t *out_ch, int *out_cols) {
  int32_t cw = 114;
  int32_t ch = 98;
  int32_t avail = (int32_t)surface_w - FM_SIDEBAR_W - 28;
  int cols = (avail + 12) / (cw + 12);
  if (cols < 2) cols = 2;
  if (out_x0) *out_x0 = FM_SIDEBAR_W + 16;
  if (out_cw) *out_cw = cw;
  if (out_ch) *out_ch = ch;
  if (out_cols) *out_cols = cols;
}

static void paint_toolbar_btn(struct gui_surface *s, const struct gui_rect *r,
                              uint16_t icon, const char *txt, uint32_t bg,
                              uint32_t fg, int hovered, int enabled,
                              int glyph_kind) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  uint32_t fill = enabled ? fm_hover_bg(bg, hovered) : bg;
  uint32_t rim = (enabled && hovered)
                     ? t2->accent
                     : (t2->dark_mode ? 0x00384E64u : 0x00FFFFFFu);
  uint8_t rim_a = (enabled && hovered) ? 215u : (t2->dark_mode ? 170u : 210u);
  uint8_t fg_a = enabled ? 255u : 115u;

  comp2_fill_rounded_rect(s, NULL, r, 10u, fill, enabled ? 245u : 185u);
  comp2_stroke_rounded_rect(s, NULL, r, 10u, 1u, rim, rim_a);

  if (glyph_kind == 1) { /* up chevron */
    int32_t cx = r->x + (int32_t)r->width / 2;
    int32_t cy = r->y + 14;
    comp2_draw_line_aa(s, NULL, cx - 5, cy + 2, cx, cy - 3, fg, fg_a);
    comp2_draw_line_aa(s, NULL, cx, cy - 3, cx + 5, cy + 2, fg, fg_a);
  } else if (glyph_kind == 2) { /* refresh arc */
    int32_t cx = r->x + (int32_t)r->width / 2;
    int32_t cy = r->y + 14;
    comp2_draw_line_aa(s, NULL, cx - 5, cy, cx - 2, cy - 4, fg, fg_a);
    comp2_draw_line_aa(s, NULL, cx - 2, cy - 4, cx + 4, cy - 3, fg, fg_a);
    comp2_draw_line_aa(s, NULL, cx + 5, cy, cx + 2, cy + 4, fg, fg_a);
    comp2_draw_line_aa(s, NULL, cx + 2, cy + 4, cx - 4, cy + 3, fg, fg_a);
    comp2_draw_line_aa(s, NULL, cx + 4, cy - 3, cx + 5, cy - 6, fg, fg_a);
  } else if (icon != CAPY_ICON_COUNT) {
    int32_t ix = txt ? (r->x + 8) : (r->x + ((int32_t)r->width - 14) / 2);
    comp2_draw_icon(s, NULL, ix, r->y + 7, 14u, icon, fg, fg_a);
  }
  if (txt) {
    int32_t tx = r->x + (icon != CAPY_ICON_COUNT ? 25 : 8);
    comp2_draw_text_ellipsized(s, NULL, tx, r->y + 6,
                               r->width > 28u ? r->width - 28u : 20u,
                               CAPY_FONT_CAPTION, txt, fg, fg_a);
  }
}

static uint16_t fm_entry_icon(const struct fm_entry *e) {
  if (e->mode & VFS_MODE_DIR) return CAPY_ICON_FOLDER;
  if (fm_is_image_name(e->name)) return CAPY_ICON_IMAGE;
  if (fm_is_video_name(e->name)) return CAPY_ICON_VIDEO;
  if (fm_is_audio_name(e->name)) return CAPY_ICON_MUSIC;
  return CAPY_ICON_FILE_TEXT;
}

int file_manager_aguas_paint(struct file_manager_app *app) {
  struct gui_surface *s;
  const struct gui_theme_v2 *t2 = comp2_theme();
  char place_paths[7][FM_PATH_MAX];
  const char *place_labels[7];
  uint16_t place_icons[7];
  struct fm_tb_layout tb;
  uint32_t pill_bg;
  uint32_t card_fill;
  uint32_t card_rim;

  if (!app || !app->window || t2->shell_mode != CAPY_SHELL_AGUAS ||
      app->window->surface.width < 360u) {
    return -1;
  }
  app->window->glass_style = CAPY_GLASS_LIGHT;
  app->window->bg_color = t2->dark_mode ? t2->panel_bg : 0x00EBF4F3u;
  s = &app->window->surface;
  pill_bg = t2->dark_mode ? 0x00223244u : 0x00F2F9F9u;
  card_fill = t2->dark_mode ? 0x001E2E40u : 0x00EEF6F7u;
  card_rim = t2->dark_mode ? 0x00384E66u : 0x00FFFFFFu;

  /* Translucent glass canvas + sidebar (keys match comp2_blit_glass_window_body) */
  {
    struct gui_rect bg = {0, 0, s->width, s->height};
    struct gui_rect sb = {0, 0, FM_SIDEBAR_W, s->height};
    struct gui_rect div_r = {FM_SIDEBAR_W, 0, 1u, s->height};
    comp2_fill_rect_alpha(s, NULL, &bg, app->window->bg_color, 255u);
    comp2_fill_rect_alpha(s, NULL, &sb, t2->sidebar_bg, 255u);
    comp2_fill_rect_alpha(s, NULL, &div_r, t2->border_subtle, 185u);
  }

  /* Sidebar "Locais" */
  fm_sidebar_places(place_paths, place_labels, place_icons);
  comp2_draw_text(s, NULL, 18, 14, CAPY_FONT_CAPTION, "Locais",
                  t2->text_secondary, 255u);
  for (int i = 0; i < 7; ++i) {
    struct gui_rect pr = {10, 34 + i * 32, FM_SIDEBAR_W - 20u, 29u};
    int active = fm_path_equal(app->current_path, place_paths[i]);
    int hov = (g_fm_hover_zone == 1 && g_fm_hover_idx == i);
    uint32_t fg = t2->text_primary;
    uint32_t ic_col = t2->text_secondary;
    if (active) {
      if (t2->dark_mode) {
        comp2_fill_rounded_rect_vgrad(s, NULL, &pr, 11u,
                                      0x001D6056u, 0x00154842u, 255u);
        comp2_stroke_rounded_rect(s, NULL, &pr, 11u, 1u, 0x00379B88u, 170u);
        fg = 0x00ECFFF9u;
        ic_col = 0x0064F7D9u;
      } else {
        comp2_fill_rounded_rect_vgrad(s, NULL, &pr, 11u,
                                      0x008EE7C1u, 0x00A8EDD0u, 255u);
        comp2_stroke_rounded_rect(s, NULL, &pr, 11u, 1u, 0x00B8F5DBu, 190u);
        fg = 0x000D2E2Cu;
        ic_col = 0x000D2E2Cu;
      }
    } else if (hov) {
      comp2_fill_rounded_rect(s, NULL, &pr, 11u,
                              t2->dark_mode ? 0x0025374Bu : 0x00FFFFFFu,
                              t2->dark_mode ? 185u : 155u);
    }
    comp2_draw_icon(s, NULL, pr.x + 11, pr.y + 6, 16u, place_icons[i],
                    ic_col, 255u);
    comp2_draw_text(s, NULL, pr.x + 34, pr.y + 6, CAPY_FONT_BODY,
                    place_labels[i], fg, 255u);
  }

  /* Bottom "Disco CapyOS" storage card with drive icon, bar & % */
  if (s->height > 316u) {
    uint32_t pct = 55u;
    char usage[48];
    struct gui_rect scard = {12, (int32_t)s->height - 92,
                             FM_SIDEBAR_W - 24u, 78u};
    struct gui_rect m_bg = {scard.x + 10, scard.y + 44,
                            scard.width - 20u, 7u};
    uint32_t fill_w;
    fm_format_storage_line(usage, sizeof(usage), &pct);
    fill_w = (m_bg.width * pct) / 100u;
    if (pct > 0u && fill_w < 6u) fill_w = 6u;
    struct gui_rect m_fg = {m_bg.x, m_bg.y, fill_w, 7u};

    comp2_fill_rounded_rect(s, NULL, &scard, 14u, card_fill, 240u);
    comp2_stroke_rounded_rect(s, NULL, &scard, 14u, 1u, card_rim, 210u);
    fm_draw_drive_icon(s, scard.x + 10, scard.y + 11);
    comp2_draw_text(s, NULL, scard.x + 40, scard.y + 9, CAPY_FONT_CAPTION,
                    "Disco CapyOS", t2->text_primary, 255u);
    comp2_draw_text(s, NULL, scard.x + 40, scard.y + 23, CAPY_FONT_CAPTION,
                    "Sistema nativo", t2->text_secondary, 255u);
    comp2_fill_rounded_rect(s, NULL, &m_bg, 3u,
                            t2->dark_mode ? 0x002A3C4Eu : 0x00C8D9DCu, 255u);
    if (fill_w > 0u) {
      comp2_fill_rounded_rect(s, NULL, &m_fg, 3u,
                              t2->dark_mode ? 0x0024C99Eu : 0x000A8B6Cu, 255u);
    }
    comp2_draw_text_ellipsized(s, NULL, scard.x + 10, scard.y + 56,
                               scard.width - 18u, CAPY_FONT_CAPTION, usage,
                               t2->text_primary, 255u);
  }

  /* Top toolbar: < > ^ [path] [view] [+ Arquivo] [+ Pasta] [refresh] [trash] */
  fm_compute_toolbar_layout(s->width, &tb);
  {
    struct gui_rect tsep = {FM_SIDEBAR_W + 1, FM_AGUAS_TOPBAR_H - 1,
                            s->width - FM_SIDEBAR_W - 1u, 1u};
    int can_back = file_manager_can_go_back(app);
    int can_fwd = file_manager_can_go_forward();
    int can_del = (app->selected >= 0 && app->selected < app->entry_count);

    paint_toolbar_btn(s, &tb.back, CAPY_ICON_CHEVRON_LEFT, NULL, pill_bg,
                      t2->text_primary,
                      g_fm_hover_zone == 2 && g_fm_hover_idx == 0, can_back, 0);
    paint_toolbar_btn(s, &tb.fwd, CAPY_ICON_CHEVRON_RIGHT, NULL, pill_bg,
                      t2->text_primary,
                      g_fm_hover_zone == 2 && g_fm_hover_idx == 1, can_fwd, 0);
    paint_toolbar_btn(s, &tb.up, CAPY_ICON_COUNT, NULL, pill_bg,
                      t2->text_primary,
                      g_fm_hover_zone == 2 && g_fm_hover_idx == 2, 1, 1);

    /* Elevated frosted path pill */
    comp2_fill_rounded_rect(s, NULL, &tb.path, 10u,
                            t2->dark_mode ? 0x001A2838u : 0x00EFF6F6u, 245u);
    comp2_stroke_rounded_rect(s, NULL, &tb.path, 10u, 1u, card_rim, 210u);
    comp2_draw_text_ellipsized(s, NULL, tb.path.x + 12, tb.path.y + 6,
                               tb.path.width > 20u ? tb.path.width - 20u : 24u,
                               CAPY_FONT_BODY, app->current_path,
                               t2->text_primary, 255u);

    paint_toolbar_btn(s, &tb.view,
                      g_fm_grid_mode ? CAPY_ICON_LIST : CAPY_ICON_GRID, NULL,
                      pill_bg, t2->text_primary,
                      g_fm_hover_zone == 2 && g_fm_hover_idx == 3, 1, 0);
    paint_toolbar_btn(s, &tb.new_file, CAPY_ICON_PLUS, "Arquivo", pill_bg,
                      t2->text_primary,
                      g_fm_hover_zone == 2 && g_fm_hover_idx == 4, 1, 0);
    paint_toolbar_btn(s, &tb.new_dir, CAPY_ICON_PLUS, "Pasta", pill_bg,
                      t2->text_primary,
                      g_fm_hover_zone == 2 && g_fm_hover_idx == 5, 1, 0);
    paint_toolbar_btn(s, &tb.refresh, CAPY_ICON_COUNT, NULL, pill_bg,
                      t2->text_primary,
                      g_fm_hover_zone == 2 && g_fm_hover_idx == 6, 1, 2);
    paint_toolbar_btn(s, &tb.del, CAPY_ICON_TRASH, NULL,
                      can_del ? t2->danger_bg : pill_bg,
                      can_del ? t2->danger_fg : t2->text_secondary,
                      g_fm_hover_zone == 2 && g_fm_hover_idx == 7, can_del, 0);
    comp2_fill_rect_alpha(s, NULL, &tsep, t2->border_subtle, 175u);
  }

  /* File Grid, List, or Empty State */
  {
    int32_t body_y = FM_AGUAS_TOPBAR_H + 14;
    int32_t body_bot = (int32_t)s->height - FM_AGUAS_STATUS_H;
    if (app->entry_count == 0) {
      int32_t avail_w = (int32_t)s->width - FM_SIDEBAR_W;
      int32_t avail_h = body_bot - body_y;
      uint32_t ew = avail_w > 280 ? 256u : (uint32_t)(avail_w - 24);
      uint32_t eh = 122u;
      struct gui_rect ec = {FM_SIDEBAR_W + (avail_w - (int32_t)ew) / 2,
                            body_y + (avail_h > (int32_t)eh
                                          ? (avail_h - (int32_t)eh) / 2
                                          : 12),
                            ew, eh};
      const char *t_empty = "Pasta vazia";
      const char *t_hint = "Use + Arquivo ou + Pasta para criar itens.";
      uint32_t tw1 = comp2_measure_text(CAPY_FONT_HEADING, t_empty);
      uint32_t tw2 = comp2_measure_text(CAPY_FONT_CAPTION, t_hint);
      comp2_fill_rounded_rect(s, NULL, &ec, 14u, card_fill, 230u);
      comp2_stroke_rounded_rect(s, NULL, &ec, 14u, 1u, card_rim, 200u);
      fm_draw_blue_folder(s, ec.x + ((int32_t)ew - 48) / 2, ec.y + 16, 0);
      comp2_draw_text(s, NULL, ec.x + ((int32_t)ew - (int32_t)tw1) / 2,
                      ec.y + 64, CAPY_FONT_HEADING, t_empty, t2->text_primary,
                      255u);
      if (tw2 + 16u <= ew) {
        comp2_draw_text(s, NULL, ec.x + ((int32_t)ew - (int32_t)tw2) / 2,
                        ec.y + 88, CAPY_FONT_CAPTION, t_hint,
                        t2->text_secondary, 255u);
      } else {
        comp2_draw_text_ellipsized(s, NULL, ec.x + 12, ec.y + 88, ew - 24u,
                                   CAPY_FONT_CAPTION, t_hint,
                                   t2->text_secondary, 255u);
      }
    } else if (g_fm_grid_mode) {
      int32_t gx0 = 0, cw = 0, ch = 0;
      int cols = 0;
      fm_grid_metrics(s->width, &gx0, &cw, &ch, &cols);
      for (int i = app->scroll_offset; i < app->entry_count; ++i) {
        int rel = i - app->scroll_offset;
        int col = rel % cols;
        int row = rel / cols;
        struct gui_rect card = {gx0 + col * (cw + 12), body_y + row * (ch + 12),
                                (uint32_t)cw, (uint32_t)ch};
        struct fm_entry *e = &app->entries[i];
        int sel = (i == app->selected);
        int hov = (g_fm_hover_zone == 3 && g_fm_hover_idx == i);
        const struct fm_thumb_slot *thumb = NULL;
        char full[FM_PATH_MAX];
        uint32_t c_bg = sel ? (t2->dark_mode ? 0x001B4641u : 0x00CBEFE0u)
                            : fm_hover_bg(card_fill, hov);
        uint32_t c_rim = sel ? (t2->dark_mode ? 0x0064F7D9u : 0x000D876Eu)
                             : (hov ? t2->accent : card_rim);
        if (card.y + (int32_t)card.height > body_bot) break;

        comp2_fill_rounded_rect(s, NULL, &card, 14u, c_bg,
                                (sel || hov) ? 250u : 232u);
        comp2_stroke_rounded_rect(s, NULL, &card, 14u, sel ? 2u : 1u, c_rim,
                                  (sel || hov) ? 230u : 205u);

        fm_join_path(app->current_path, e->name, full, sizeof(full));
        if (!(e->mode & VFS_MODE_DIR) && fm_is_image_name(e->name)) {
          thumb = fm_find_thumb(full);
        }
        if (thumb) {
          struct gui_rect tf = {card.x + (cw - FM_THUMB_W) / 2 - 2,
                                card.y + 12, FM_THUMB_W + 4u, FM_THUMB_H + 4u};
          comp2_fill_rounded_rect(s, NULL, &tf, 6u, card_rim, 220u);
          fm_blit_thumb(s, card.x + (cw - FM_THUMB_W) / 2, card.y + 14, thumb);
        } else if (e->mode & VFS_MODE_DIR) {
          fm_draw_blue_folder(s, card.x + (cw - 48) / 2, card.y + 16, 0);
        } else {
          comp2_draw_icon(s, NULL, card.x + (cw - 32) / 2, card.y + 20, 32u,
                          fm_entry_icon(e), t2->text_secondary, 255u);
        }

        {
          uint32_t tw = comp2_measure_text(CAPY_FONT_CAPTION, e->name);
          int32_t ly = card.y + ch - 25;
          uint32_t lcol = sel ? (t2->dark_mode ? 0x00ECFFF9u : 0x000B332Eu)
                              : t2->text_primary;
          if (tw + 14u <= (uint32_t)cw) {
            comp2_draw_text(s, NULL, card.x + (cw - (int32_t)tw) / 2, ly,
                            CAPY_FONT_CAPTION, e->name, lcol, 255u);
          } else {
            comp2_draw_text_ellipsized(s, NULL, card.x + 8, ly,
                                       (uint32_t)cw - 16u, CAPY_FONT_CAPTION,
                                       e->name, lcol, 255u);
          }
        }
      }
    } else {
      int32_t y = body_y;
      uint32_t rw = s->width > (uint32_t)(FM_SIDEBAR_W + 32)
                        ? s->width - (uint32_t)(FM_SIDEBAR_W + 32)
                        : 120u;
      for (int i = app->scroll_offset;
           i < app->entry_count && y + 32 <= body_bot; ++i) {
        struct fm_entry *e = &app->entries[i];
        struct gui_rect row_r = {FM_SIDEBAR_W + 16, y, rw, 30u};
        int sel = (i == app->selected);
        int hov = (g_fm_hover_zone == 3 && g_fm_hover_idx == i);
        uint32_t rbg = sel ? (t2->dark_mode ? 0x001B4641u : 0x00CBEFE0u)
                           : fm_hover_bg(card_fill, hov);
        comp2_fill_rounded_rect(s, NULL, &row_r, 10u, rbg,
                                (sel || hov) ? 248u : 220u);
        if (sel || hov) {
          comp2_stroke_rounded_rect(s, NULL, &row_r, 10u, 1u,
                                    sel ? t2->accent : card_rim, 220u);
        }
        if (e->mode & VFS_MODE_DIR) {
          fm_draw_blue_folder(s, row_r.x + 10, row_r.y + 7, 1);
        } else {
          comp2_draw_icon(s, NULL, row_r.x + 10, row_r.y + 7, 16u,
                          fm_entry_icon(e), t2->text_secondary, 255u);
        }
        comp2_draw_text_ellipsized(s, NULL, row_r.x + 36, row_r.y + 7,
                                   rw - 48u, CAPY_FONT_BODY, e->name,
                                   t2->text_primary, 255u);
        y += 34;
      }
    }
  }

  /* Bottom status bar with path/status + item count */
  {
    int32_t sy = (int32_t)s->height - FM_AGUAS_STATUS_H;
    struct gui_rect ssep = {FM_SIDEBAR_W + 1, sy,
                            s->width - FM_SIDEBAR_W - 1u, 1u};
    char count_buf[24];
    uint32_t cw_txt;
    count_buf[0] = '\0';
    kbuf_append_u32(count_buf, sizeof(count_buf), (uint32_t)app->entry_count);
    kbuf_append(count_buf, sizeof(count_buf),
                app->entry_count == 1 ? " item" : " itens");
    cw_txt = comp2_measure_text(CAPY_FONT_CAPTION, count_buf);
    comp2_fill_rect_alpha(s, NULL, &ssep, t2->border_subtle, 165u);
    comp2_draw_text_ellipsized(
        s, NULL, FM_SIDEBAR_W + 16, sy + 6,
        s->width > (uint32_t)FM_SIDEBAR_W + cw_txt + 44u
            ? s->width - (uint32_t)FM_SIDEBAR_W - cw_txt - 44u
            : 80u,
        CAPY_FONT_CAPTION,
        app->status_text[0] ? app->status_text : app->current_path,
        t2->text_secondary, 255u);
    comp2_draw_text(s, NULL, (int32_t)s->width - (int32_t)cw_txt - 16, sy + 6,
                    CAPY_FONT_CAPTION, count_buf, t2->text_secondary, 255u);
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
      if (y >= 34 + i * 32 && y < 63 + i * 32) {
        file_manager_navigate(app, place_paths[i]);
        return 0;
      }
    }
    return 0;
  }

  /* Toolbar actions */
  if (y < FM_AGUAS_TOPBAR_H) {
    struct fm_tb_layout tb;
    fm_compute_toolbar_layout(sw, &tb);
    if (fm_pt_in_rect(&tb.back, x, y)) {
      file_manager_navigate_back(app);
      return 0;
    }
    if (fm_pt_in_rect(&tb.fwd, x, y)) {
      file_manager_navigate_forward(app);
      return 0;
    }
    if (fm_pt_in_rect(&tb.up, x, y)) {
      file_manager_navigate_up(app);
      return 0;
    }
    if (fm_pt_in_rect(&tb.view, x, y)) {
      g_fm_grid_mode = !g_fm_grid_mode;
      compositor_invalidate(app->window->id);
      return 0;
    }
    if (fm_pt_in_rect(&tb.new_file, x, y)) {
      char path[FM_PATH_MAX];
      if (fm_unique_path(app, "novo_arquivo", ".txt", path, sizeof(path)) == 0 &&
          vfs_create(path, VFS_MODE_FILE, NULL) == 0) {
        fm_set_ok_status(app, "Arquivo criado");
        file_manager_load_path(app, app->current_path, 1);
      }
      return 0;
    }
    if (fm_pt_in_rect(&tb.new_dir, x, y)) {
      char path[FM_PATH_MAX];
      if (fm_unique_path(app, "nova_pasta", NULL, path, sizeof(path)) == 0 &&
          vfs_create(path, VFS_MODE_DIR, NULL) == 0) {
        fm_set_ok_status(app, "Pasta criada");
        file_manager_load_path(app, app->current_path, 1);
      }
      return 0;
    }
    if (fm_pt_in_rect(&tb.refresh, x, y)) {
      file_manager_load_path(app, app->current_path, 1);
      return 0;
    }
    if (fm_pt_in_rect(&tb.del, x, y) && app->selected >= 0) {
      fm_request_delete_selected(app);
      return 0;
    }
    return 0;
  }

  /* Entry hit-test */
  {
    int32_t body_y = FM_AGUAS_TOPBAR_H + 14;
    int hit = -1;
    if (g_fm_grid_mode) {
      int32_t gx0 = 0, cw = 0, ch = 0;
      int cols = 0;
      fm_grid_metrics(sw, &gx0, &cw, &ch, &cols);
      for (int i = app->scroll_offset; i < app->entry_count; ++i) {
        int rel = i - app->scroll_offset;
        int col = rel % cols;
        int row = rel / cols;
        int32_t cx = gx0 + col * (cw + 12);
        int32_t cy = body_y + row * (ch + 12);
        if (x >= cx && x < cx + cw && y >= cy && y < cy + ch) {
          hit = i;
          break;
        }
      }
    } else if (y >= body_y) {
      int idx = app->scroll_offset + (y - body_y) / 34;
      if (idx >= 0 && idx < app->entry_count) hit = idx;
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
      if (y >= 34 + i * 32 && y < 63 + i * 32) {
        next_zone = 1;
        next_idx = i;
        break;
      }
    }
  } else if (y < FM_AGUAS_TOPBAR_H) {
    struct fm_tb_layout tb;
    fm_compute_toolbar_layout(sw, &tb);
    if (fm_pt_in_rect(&tb.back, x, y)) { next_zone = 2; next_idx = 0; }
    else if (fm_pt_in_rect(&tb.fwd, x, y)) { next_zone = 2; next_idx = 1; }
    else if (fm_pt_in_rect(&tb.up, x, y)) { next_zone = 2; next_idx = 2; }
    else if (fm_pt_in_rect(&tb.view, x, y)) { next_zone = 2; next_idx = 3; }
    else if (fm_pt_in_rect(&tb.new_file, x, y)) { next_zone = 2; next_idx = 4; }
    else if (fm_pt_in_rect(&tb.new_dir, x, y)) { next_zone = 2; next_idx = 5; }
    else if (fm_pt_in_rect(&tb.refresh, x, y)) { next_zone = 2; next_idx = 6; }
    else if (fm_pt_in_rect(&tb.del, x, y)) { next_zone = 2; next_idx = 7; }
  } else {
    int32_t body_y = FM_AGUAS_TOPBAR_H + 14;
    if (g_fm_grid_mode) {
      int32_t gx0 = 0, cw = 0, ch = 0;
      int cols = 0;
      fm_grid_metrics(sw, &gx0, &cw, &ch, &cols);
      for (int i = app->scroll_offset; i < app->entry_count; ++i) {
        int rel = i - app->scroll_offset;
        int32_t cx = gx0 + (rel % cols) * (cw + 12);
        int32_t cy = body_y + (rel / cols) * (ch + 12);
        if (x >= cx && x < cx + cw && y >= cy && y < cy + ch) {
          next_zone = 3;
          next_idx = i;
          break;
        }
      }
    } else if (y >= body_y) {
      int idx = app->scroll_offset + (y - body_y) / 34;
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
