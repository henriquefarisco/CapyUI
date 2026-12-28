#include "gui/desktop_icons.h"
#include "gui/font.h"
#include "gui/compositor.h"
#include "gui/compositor_assets_ids.h"
#include "gui/compositor_v2.h"
#include "internal/desktop_icons_internal.h"

#include <stddef.h>
#include <stdint.h>

#if defined(CAPYOS_HAVE_CAPYUI_WIDGET)
#include "gui/capyui_display_adapter.h"
#include "capy_display_list.h"

#define DESKTOP_ICONS_DL_CMD_CAP 2304u
#define DESKTOP_ICONS_DL_TEXT_CAP 4096u

static struct capy_dl_cmd g_desktop_icons_dl_cmds[DESKTOP_ICONS_DL_CMD_CAP];
static char g_desktop_icons_dl_text[DESKTOP_ICONS_DL_TEXT_CAP];

static uint32_t di_dl_strlen(const char *s) {
  uint32_t n = 0u;
  while (s && s[n]) n++;
  return n;
}

static uint32_t di_dl_mix_color(uint32_t color, uint32_t target,
                                uint8_t amount) {
  uint32_t r = (color >> 16) & 0xFFu;
  uint32_t g = (color >> 8) & 0xFFu;
  uint32_t b = color & 0xFFu;
  uint32_t tr = (target >> 16) & 0xFFu;
  uint32_t tg = (target >> 8) & 0xFFu;
  uint32_t tb = target & 0xFFu;
  int32_t nr = (int32_t)r + (((int32_t)tr - (int32_t)r) * amount) / 255;
  int32_t ng = (int32_t)g + (((int32_t)tg - (int32_t)g) * amount) / 255;
  int32_t nb = (int32_t)b + (((int32_t)tb - (int32_t)b) * amount) / 255;
  if (nr < 0) nr = 0;
  if (ng < 0) ng = 0;
  if (nb < 0) nb = 0;
  if (nr > 255) nr = 255;
  if (ng > 255) ng = 255;
  if (nb > 255) nb = 255;
  return ((uint32_t)nr << 16) | ((uint32_t)ng << 8) | (uint32_t)nb;
}

static uint32_t di_dl_usable_height(void) {
  uint32_t reserved = g_di.taskbar_h + DESKTOP_ICON_PAD_BOTTOM;
  if (g_di.screen_h <= reserved) return 0u;
  return g_di.screen_h - reserved;
}

static uint32_t di_dl_usable_width(void) {
  if (g_di.screen_w <= DESKTOP_ICON_PAD_RIGHT) return g_di.screen_w;
  return g_di.screen_w - DESKTOP_ICON_PAD_RIGHT;
}

static int di_dl_rect_intersects(int32_t x,
                                 int32_t y,
                                 uint32_t width,
                                 uint32_t height,
                                 const struct gui_rect *rect) {
  int32_t x1;
  int32_t y1;
  int32_t rx1;
  int32_t ry1;
  if (!rect || width == 0u || height == 0u ||
      rect->width == 0u || rect->height == 0u) {
    return 0;
  }
  x1 = x + (int32_t)width;
  y1 = y + (int32_t)height;
  rx1 = rect->x + (int32_t)rect->width;
  ry1 = rect->y + (int32_t)rect->height;
  return x < rx1 && rect->x < x1 && y < ry1 && rect->y < y1;
}

static void desktop_icons_dl_prepare(struct capy_display_list *dl) {
  if (!dl) return;
  dl->cmds = g_desktop_icons_dl_cmds;
  dl->count = 0u;
  dl->capacity = DESKTOP_ICONS_DL_CMD_CAP;
  dl->text_pool = g_desktop_icons_dl_text;
  dl->text_used = 0u;
  dl->text_capacity = DESKTOP_ICONS_DL_TEXT_CAP;
  dl->version = CAPY_DISPLAY_LIST_SCHEMA_VERSION;
  dl->theme = 0;
  dl->dpi_scale_x256 = 256u;
  dl->reserved_dpi = 0u;
}

static struct capy_dl_cmd *desktop_icons_dl_push(struct capy_display_list *dl) {
  struct capy_dl_cmd *cmd;
  if (!dl || !dl->cmds || dl->count >= dl->capacity) return 0;
  cmd = &dl->cmds[dl->count++];
  cmd->op = 0;
  cmd->rect.x = 0;
  cmd->rect.y = 0;
  cmd->rect.width = 0u;
  cmd->rect.height = 0u;
  cmd->color = 0u;
  cmd->border_width = 0u;
  cmd->text_offset = 0u;
  cmd->text_len = 0u;
  cmd->font_size = 0u;
  return cmd;
}

static int desktop_icons_dl_emit_rect(struct capy_display_list *dl,
                                      int32_t x,
                                      int32_t y,
                                      uint32_t width,
                                      uint32_t height,
                                      uint32_t color) {
  struct capy_dl_cmd *cmd;
  if (width == 0u || height == 0u) return 0;
  cmd = desktop_icons_dl_push(dl);
  if (!cmd) return -1;
  cmd->op = CAPY_DL_RECT;
  cmd->rect.x = x;
  cmd->rect.y = y;
  cmd->rect.width = width;
  cmd->rect.height = height;
  cmd->color = color;
  return 0;
}

static int desktop_icons_dl_copy_text(struct capy_display_list *dl,
                                      const char *text,
                                      uint16_t *offset,
                                      uint16_t *len) {
  uint32_t n = 0u;
  if (!offset || !len) return -1;
  *offset = 0u;
  *len = 0u;
  if (!text || !text[0]) return 0;
  while (text[n] && n < 0xFFFFu) ++n;
  if (!dl || !dl->text_pool || dl->text_used + n > dl->text_capacity) return -1;
  *offset = (uint16_t)dl->text_used;
  *len = (uint16_t)n;
  for (uint32_t i = 0u; i < n; ++i) dl->text_pool[dl->text_used + i] = text[i];
  dl->text_used += n;
  return 0;
}

static int desktop_icons_dl_emit_text(struct capy_display_list *dl,
                                      int32_t x,
                                      int32_t y,
                                      uint32_t width,
                                      uint32_t height,
                                      const char *text,
                                      uint32_t color) {
  struct capy_dl_cmd *cmd;
  uint16_t text_offset = 0u;
  uint16_t text_len = 0u;
  if (!text || !text[0]) return 0;
  if (desktop_icons_dl_copy_text(dl, text, &text_offset, &text_len) != 0) return -1;
  cmd = desktop_icons_dl_push(dl);
  if (!cmd) return -1;
  cmd->op = CAPY_DL_TEXT;
  cmd->rect.x = x;
  cmd->rect.y = y;
  cmd->rect.width = width;
  cmd->rect.height = height;
  cmd->color = color;
  cmd->text_offset = text_offset;
  cmd->text_len = text_len;
  cmd->font_size = 16u;
  return 0;
}

static int desktop_icons_dl_draw_hline(struct capy_display_list *dl,
                                       int32_t x,
                                       int32_t y,
                                       uint32_t width,
                                       uint32_t color) {
  return desktop_icons_dl_emit_rect(dl, x, y, width, 1u, color);
}

static int desktop_icons_dl_draw_vline(struct capy_display_list *dl,
                                       int32_t x,
                                       int32_t y,
                                       uint32_t height,
                                       uint32_t color) {
  return desktop_icons_dl_emit_rect(dl, x, y, 1u, height, color);
}

static int desktop_icons_dl_draw_folder(struct capy_display_list *dl,
                                        int32_t x,
                                        int32_t y,
                                        const struct gui_theme_palette *theme) {
  uint32_t fill = di_dl_mix_color(theme->accent, theme->wallpaper, 18u);
  uint32_t lip = di_dl_mix_color(theme->accent, 0x00FFFFFFu, 38u);
  uint32_t outline = theme->window_border;
  uint32_t shade = di_dl_mix_color(theme->accent, 0x00000000u, 34u);
  if (desktop_icons_dl_emit_rect(dl, x + 3, y + 5, 10u, 4u, lip) != 0) return -1;
  if (desktop_icons_dl_emit_rect(dl, x + 13, y + 7, 16u, 2u, lip) != 0) return -1;
  if (desktop_icons_dl_emit_rect(dl, x + 2, y + 9, 28u, 18u, fill) != 0) return -1;
  if (desktop_icons_dl_emit_rect(dl, x + 4, y + 24, 24u, 2u, shade) != 0) return -1;
  if (desktop_icons_dl_emit_rect(dl, x + 5, y + 11, 22u, 2u,
                                 di_dl_mix_color(fill, 0x00FFFFFFu, 62u)) != 0) return -1;
  if (desktop_icons_dl_draw_hline(dl, x + 3, y + 4, 10u, outline) != 0) return -1;
  if (desktop_icons_dl_draw_hline(dl, x + 13, y + 6, 16u, outline) != 0) return -1;
  if (desktop_icons_dl_draw_hline(dl, x + 2, y + 8, 28u, outline) != 0) return -1;
  if (desktop_icons_dl_draw_hline(dl, x + 2, y + 27, 28u, outline) != 0) return -1;
  if (desktop_icons_dl_draw_vline(dl, x + 2, y + 9, 19u, outline) != 0) return -1;
  if (desktop_icons_dl_draw_vline(dl, x + 30, y + 9, 18u, outline) != 0) return -1;
  return desktop_icons_dl_draw_vline(dl, x + 13, y + 5, 3u, outline);
}

static int desktop_icons_dl_draw_file(struct capy_display_list *dl,
                                      int32_t x,
                                      int32_t y,
                                      const struct gui_theme_palette *theme) {
  uint32_t fill = di_dl_mix_color(theme->window_bg, theme->accent_alt, 14u);
  uint32_t fold = di_dl_mix_color(theme->accent_alt, theme->window_bg, 34u);
  uint32_t outline = theme->window_border;
  uint32_t ink = di_dl_mix_color(theme->accent_alt, theme->text, 64u);
  if (desktop_icons_dl_emit_rect(dl, x + 6, y + 2, 16u, 27u, fill) != 0) return -1;
  if (desktop_icons_dl_emit_rect(dl, x + 22, y + 8, 4u, 21u, fill) != 0) return -1;
  if (desktop_icons_dl_emit_rect(dl, x + 22, y + 3, 1u, 5u, fold) != 0) return -1;
  if (desktop_icons_dl_emit_rect(dl, x + 23, y + 4, 1u, 4u, fold) != 0) return -1;
  if (desktop_icons_dl_emit_rect(dl, x + 24, y + 5, 1u, 3u, fold) != 0) return -1;
  if (desktop_icons_dl_emit_rect(dl, x + 25, y + 6, 1u, 2u, fold) != 0) return -1;
  if (desktop_icons_dl_emit_rect(dl, x + 9, y + 14, 14u, 2u, ink) != 0) return -1;
  if (desktop_icons_dl_emit_rect(dl, x + 9, y + 19, 12u, 2u, ink) != 0) return -1;
  if (desktop_icons_dl_emit_rect(dl, x + 9, y + 24, 9u, 2u, ink) != 0) return -1;
  if (desktop_icons_dl_draw_hline(dl, x + 7, y + 2, 15u, outline) != 0) return -1;
  if (desktop_icons_dl_draw_hline(dl, x + 6, y + 29, 20u, outline) != 0) return -1;
  if (desktop_icons_dl_draw_vline(dl, x + 6, y + 3, 26u, outline) != 0) return -1;
  if (desktop_icons_dl_draw_vline(dl, x + 26, y + 8, 21u, outline) != 0) return -1;
  if (desktop_icons_dl_draw_hline(dl, x + 22, y + 8, 5u, outline) != 0) return -1;
  if (desktop_icons_dl_draw_vline(dl, x + 22, y + 3, 5u, outline) != 0) return -1;
  if (desktop_icons_dl_draw_hline(dl, x + 23, y + 4, 1u, outline) != 0) return -1;
  if (desktop_icons_dl_draw_hline(dl, x + 24, y + 5, 1u, outline) != 0) return -1;
  return desktop_icons_dl_draw_hline(dl, x + 25, y + 6, 1u, outline);
}

static int desktop_icons_dl_emit_wallpaper(struct capy_display_list *dl,
                                           struct gui_surface *s,
                                           const struct gui_theme_palette *theme) {
  uint32_t usable_h = di_dl_usable_height();
  uint32_t bands = 8u;
  uint32_t top;
  uint32_t bottom;
  if (!s || !theme || usable_h == 0u) return 0;
  top = di_dl_mix_color(theme->wallpaper, theme->accent_alt, 18u);
  bottom = di_dl_mix_color(theme->wallpaper, 0x00000000u, 32u);
  for (uint32_t band = 0u; band < bands; band++) {
    uint32_t y0 = (usable_h * band) / bands;
    uint32_t y1 = (usable_h * (band + 1u)) / bands;
    uint8_t amount = (bands > 1u) ? (uint8_t)((band * 255u) / (bands - 1u)) : 0u;
    if (desktop_icons_dl_emit_rect(dl, 0, (int32_t)y0, s->width, y1 - y0,
                                   di_dl_mix_color(top, bottom, amount)) != 0) return -1;
  }
  return 0;
}

static void desktop_icons_dl_split_name(const char *name,
                                        uint32_t chars_per_line,
                                        char *line1,
                                        char *line2) {
  uint32_t nlen = di_dl_strlen(name);
  uint32_t split = nlen <= chars_per_line ? nlen : chars_per_line;
  line1[0] = '\0';
  line2[0] = '\0';
  for (uint32_t k = 0u; k < split && k < 15u; k++) line1[k] = name[k];
  line1[split < 15u ? split : 15u] = '\0';
  if (nlen > chars_per_line) {
    uint32_t rem = nlen - chars_per_line;
    uint32_t rs = rem <= chars_per_line ? rem : chars_per_line;
    for (uint32_t k = 0u; k < rs && k < 15u; k++) line2[k] = name[chars_per_line + k];
    if (rem > chars_per_line && rs >= 3u) {
      line2[rs - 3u] = '.';
      line2[rs - 2u] = '.';
      line2[rs - 1u] = '.';
    }
    line2[rs < 15u ? rs : 15u] = '\0';
  }
}

static int desktop_icons_dl_emit_icon(struct capy_display_list *dl,
                                      const struct font *f,
                                      const struct gui_theme_palette *theme,
                                      uint32_t index,
                                      uint32_t usable_w,
                                      uint32_t usable_h) {
  int32_t x = 0;
  int32_t y = 0;
  int32_t ix;
  int32_t iy;
  int is_dir;
  int sel;
  int drop;
  uint32_t shadow;
  char line1[16];
  char line2[16];
  uint32_t gw;
  uint32_t text_area;
  uint32_t chars_per_line;
  int32_t name_y;
  uint32_t chip_h;
  int32_t lw1;
  int32_t name_x1;
  di_icon_position(index, &x, &y);
  if (x + (int32_t)DESKTOP_ICON_CELL_W > (int32_t)usable_w) return 1;
  if (y + (int32_t)DESKTOP_ICON_CELL_H > (int32_t)usable_h) return 1;
  sel = ((int)index == g_di.selected);
  drop = ((int)index == g_di.drag_over);
  if (sel || drop) {
    uint32_t sel_bg = drop ? di_dl_mix_color(theme->accent, theme->wallpaper, 42u)
                           : di_dl_mix_color(theme->accent_alt, theme->wallpaper, 58u);
    if (desktop_icons_dl_emit_rect(dl, x - 3, y - 3, DESKTOP_ICON_CELL_W,
                                   DESKTOP_ICON_CELL_H - 2u, sel_bg) != 0) return -1;
    if (desktop_icons_dl_emit_rect(dl, x - 3, y - 3, DESKTOP_ICON_CELL_W,
                                   1u, theme->accent) != 0) return -1;
    if (desktop_icons_dl_emit_rect(dl, x - 3,
                                   y + (int32_t)DESKTOP_ICON_CELL_H - 5,
                                   DESKTOP_ICON_CELL_W, 1u,
                                   theme->accent) != 0) return -1;
  }
  ix = x + (int32_t)((DESKTOP_ICON_CELL_W - 32u) / 2u);
  iy = y + 5;
  is_dir = (g_di.entries[index].mode & VFS_MODE_DIR) != 0;
  shadow = di_dl_mix_color(theme->wallpaper, 0x00000000u, 55u);
  if (desktop_icons_dl_emit_rect(dl, ix + 2, iy + 3, 32u, 32u, shadow) != 0) return -1;
  if (is_dir) {
    if (desktop_icons_dl_draw_folder(dl, ix, iy, theme) != 0) return -1;
  } else {
    if (desktop_icons_dl_draw_file(dl, ix, iy, theme) != 0) return -1;
  }
  gw = f->glyph_width ? f->glyph_width : 8u;
  text_area = DESKTOP_ICON_CELL_W - 10u;
  chars_per_line = text_area / gw;
  if (chars_per_line < 3u) chars_per_line = 3u;
  if (chars_per_line > 15u) chars_per_line = 15u;
  desktop_icons_dl_split_name(g_di.entries[index].name, chars_per_line, line1, line2);
  name_y = y + 43;
  chip_h = line2[0] ? 27u : 15u;
  if (sel && desktop_icons_dl_emit_rect(dl, x + 4, name_y - 2,
                                        text_area, chip_h,
                                        di_dl_mix_color(theme->accent_alt,
                                                        theme->wallpaper, 38u)) != 0) return -1;
  lw1 = (int32_t)(di_dl_strlen(line1) * gw);
  name_x1 = x + 5;
  if ((uint32_t)lw1 < text_area) name_x1 += (int32_t)((text_area - (uint32_t)lw1) / 2u);
  if (desktop_icons_dl_emit_text(dl, name_x1, name_y, text_area,
                                 f->glyph_height, line1,
                                 sel ? theme->accent_text : theme->text) != 0) return -1;
  if (line2[0]) {
    int32_t lw2 = (int32_t)(di_dl_strlen(line2) * gw);
    int32_t name_x2 = x + 5;
    if ((uint32_t)lw2 < text_area) name_x2 += (int32_t)((text_area - (uint32_t)lw2) / 2u);
    if (desktop_icons_dl_emit_text(dl, name_x2, name_y + 12, text_area,
                                   f->glyph_height, line2,
                                   sel ? theme->accent_text : theme->text) != 0) return -1;
  }
  return 0;
}

static int di_has_ext_ci(const char *name, const char *ext) {
  uint32_t nl = di_dl_strlen(name);
  uint32_t el = di_dl_strlen(ext);
  if (nl <= el) return 0;
  for (uint32_t i = 0u; i < el; ++i) {
    char a = name[nl - el + i];
    char b = ext[i];
    if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
    if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
    if (a != b) return 0;
  }
  return 1;
}

static uint16_t di_aguas_file_icon_id(const char *name, uint32_t *out_tint) {
  if (di_has_ext_ci(name, ".ogg") || di_has_ext_ci(name, ".wav") ||
      di_has_ext_ci(name, ".mp3") || di_has_ext_ci(name, ".flac")) {
    if (out_tint) *out_tint = 0x00D84C72u;
    return CAPY_ICON_MUSIC;
  }
  if (di_has_ext_ci(name, ".png") || di_has_ext_ci(name, ".jpg") ||
      di_has_ext_ci(name, ".jpeg") || di_has_ext_ci(name, ".bmp") ||
      di_has_ext_ci(name, ".webp")) {
    if (out_tint) *out_tint = 0x003B82C4u;
    return CAPY_ICON_IMAGE;
  }
  if (di_has_ext_ci(name, ".mp4") || di_has_ext_ci(name, ".webm") ||
      di_has_ext_ci(name, ".mkv")) {
    if (out_tint) *out_tint = 0x007C55D0u;
    return CAPY_ICON_VIDEO;
  }
  if (out_tint) *out_tint = 0x000A7F6Eu;
  return CAPY_ICON_FILE_TEXT;
}

static void di_aguas_split_utf8(const char *name, uint32_t max_w,
                                char *line1, size_t cap1,
                                char *line2, size_t cap2) {
  uint32_t len = di_dl_strlen(name);
  line1[0] = '\0';
  line2[0] = '\0';
  if (len == 0u) return;
  if (comp2_measure_text(CAPY_FONT_CAPTION, name) <= max_w) {
    uint32_t k = 0u;
    while (k + 1u < cap1 && name[k]) { line1[k] = name[k]; k++; }
    line1[k] = '\0';
    return;
  }
  uint32_t pos = 0u;
  uint32_t last_good = 0u;
  uint32_t last_space = 0u;
  while (pos < len && pos + 1u < cap1) {
    uint32_t adv = 1u;
    uint8_t c = (uint8_t)name[pos];
    if ((c & 0xE0u) == 0xC0u && pos + 1u < len) adv = 2u;
    else if ((c & 0xF0u) == 0xE0u && pos + 2u < len) adv = 3u;
    if (pos + adv >= cap1) break;
    for (uint32_t j = 0u; j < adv; ++j) line1[pos + j] = name[pos + j];
    line1[pos + adv] = '\0';
    if (comp2_measure_text(CAPY_FONT_CAPTION, line1) > max_w) {
      line1[last_good] = '\0';
      break;
    }
    if (name[pos] == ' ' || name[pos] == '_' || name[pos] == '-') {
      last_space = pos + adv;
    }
    pos += adv;
    last_good = pos;
  }
  uint32_t split = (last_space > 3u && last_space < len) ? last_space : last_good;
  if (split == 0u) split = 1u;
  if (split >= cap1) split = (uint32_t)(cap1 - 1u);
  for (uint32_t k = 0u; k < split; ++k) line1[k] = name[k];
  line1[split] = '\0';
  while (split < len && name[split] == ' ') split++;
  if (split < len) {
    uint32_t r = 0u;
    while (split + r < len && r + 1u < cap2) {
      line2[r] = name[split + r];
      r++;
    }
    line2[r] = '\0';
    if (comp2_measure_text(CAPY_FONT_CAPTION, line2) > max_w && r >= 4u) {
      while (r > 3u && comp2_measure_text(CAPY_FONT_CAPTION, line2) > max_w) {
        r--;
        while (r > 0u && ((uint8_t)line2[r] & 0xC0u) == 0x80u) r--;
        if (r + 3u < cap2) {
          line2[r] = '.';
          line2[r + 1u] = '.';
          line2[r + 2u] = '.';
          line2[r + 3u] = '\0';
        }
      }
    }
  }
}

static void di_paint_aguas_folder(struct gui_surface *s,
                                  const struct gui_rect *clip,
                                  int32_t x, int32_t y,
                                  const struct gui_theme_v2 *t2) {
  uint32_t accent = t2->accent ? t2->accent : 0x000A7F6Eu;
  uint32_t top_c = di_dl_mix_color(accent, 0x00FFFFFFu, 72u);
  uint32_t bot_c = di_dl_mix_color(accent, 0x00083344u, 38u);
  uint32_t tab_c = di_dl_mix_color(accent, 0x000E4D5Au, 64u);
  struct gui_rect sh = {x + 2, y + 8, 40u, 28u};
  struct gui_rect back = {x + 2, y + 6, 40u, 28u};
  struct gui_rect tab = {x + 2, y + 2, 18u, 10u};
  struct gui_rect sheet = {x + 6, y + 9, 32u, 10u};
  struct gui_rect front = {x + 1, y + 11, 42u, 25u};
  struct gui_rect sheen = {x + 3, y + 13, 38u, 2u};
  comp2_draw_shadow(s, clip, &sh, 7u, 2, 6u, 0x0005141Eu, 96u);
  comp2_fill_rounded_rect(s, clip, &tab, 4u, tab_c, 255u);
  comp2_fill_rounded_rect(s, clip, &back, 6u, tab_c, 255u);
  comp2_fill_rounded_rect(s, clip, &sheet, 3u, 0x00F4FAF8u, 230u);
  comp2_fill_rounded_rect_vgrad(s, clip, &front, 7u, top_c, bot_c, 255u);
  comp2_fill_rounded_rect(s, clip, &sheen, 1u, 0x00FFFFFFu, 96u);
  comp2_stroke_rounded_rect(s, clip, &front, 7u, 1u, 0x00FFFFFFu, 120u);
}

static void di_paint_aguas_file(struct gui_surface *s,
                                const struct gui_rect *clip,
                                int32_t x, int32_t y,
                                const char *name) {
  uint32_t tint = 0x000A7F6Eu;
  uint16_t icon_id = di_aguas_file_icon_id(name, &tint);
  struct gui_rect sh = {x + 7, y + 3, 30u, 36u};
  struct gui_rect body = {x + 6, y + 1, 32u, 37u};
  struct gui_rect fold = {x + 27, y + 1, 11u, 11u};
  struct gui_rect bar = {x + 11, y + 29, 22u, 3u};
  comp2_draw_shadow(s, clip, &sh, 6u, 2, 6u, 0x0005141Eu, 96u);
  comp2_fill_rounded_rect_vgrad(s, clip, &body, 6u, 0x00FFFFFFu, 0x00E7F1EFu, 255u);
  comp2_fill_rounded_rect(s, clip, &fold, 4u, di_dl_mix_color(tint, 0x00FFFFFFu, 180u), 255u);
  comp2_stroke_rounded_rect(s, clip, &body, 6u, 1u, 0x00B8D0CCu, 215u);
  comp2_draw_icon(s, clip, x + 13, y + 10, 18u, icon_id, tint, 255u);
  comp2_fill_rounded_rect(s, clip, &bar, 1u, tint, 180u);
}

static void desktop_icons_paint_aguas(struct gui_surface *s,
                                      const struct gui_rect *clip) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  uint32_t usable_h = di_dl_usable_height();
  uint32_t usable_w = di_dl_usable_width();
  uint32_t line_h = comp2_text_line_height(CAPY_FONT_CAPTION);
  if (line_h < 12u) line_h = 13u;
  if (usable_h == 0u) return;

  for (uint32_t i = 0u; i < g_di.count; ++i) {
    int32_t x = 0, y = 0;
    char line1[48], line2[48];
    int sel = ((int)i == g_di.selected);
    int drop = ((int)i == g_di.drag_over);
    int is_dir = (g_di.entries[i].mode & VFS_MODE_DIR) != 0;
    uint32_t text_max_w = DESKTOP_ICON_CELL_W - 6u;

    di_icon_position(i, &x, &y);
    if (x + (int32_t)DESKTOP_ICON_CELL_W > (int32_t)usable_w) break;
    if (y + (int32_t)DESKTOP_ICON_CELL_H > (int32_t)usable_h) break;
    if (clip && !di_dl_rect_intersects(x - 6, y - 6,
                                       DESKTOP_ICON_CELL_W + 12u,
                                       DESKTOP_ICON_CELL_H + 12u,
                                       clip)) {
      continue;
    }

    if (sel || drop) {
      struct gui_rect card = {x - 2, y - 2,
                              DESKTOP_ICON_CELL_W + 2u,
                              DESKTOP_ICON_CELL_H - 2u};
      uint32_t bg = drop ? t2->accent : (t2->dark_mode ? 0x001D4648u : 0x00DDF5EEu);
      uint32_t rim = drop ? 0x00FFFFFFu : t2->accent;
      comp2_fill_rounded_rect(s, clip, &card, 12u, bg, drop ? 150u : 138u);
      comp2_stroke_rounded_rect(s, clip, &card, 12u, 1u, rim, drop ? 210u : 68u);
    }

    {
      int32_t ix = x + (int32_t)((DESKTOP_ICON_CELL_W - 44u) / 2u);
      int32_t iy = y + 3;
      if (is_dir) {
        di_paint_aguas_folder(s, clip, ix, iy, t2);
      } else {
        di_paint_aguas_file(s, clip, ix, iy, g_di.entries[i].name);
      }
    }

    if (di_edit_paint(s, clip, (int)i, x, y)) continue;
    di_aguas_split_utf8(g_di.entries[i].name, text_max_w - 6u,
                        line1, sizeof(line1), line2, sizeof(line2));
    {
      int32_t w1 = (int32_t)comp2_measure_text(CAPY_FONT_CAPTION, line1);
      int32_t w2 = line2[0] ? (int32_t)comp2_measure_text(CAPY_FONT_CAPTION, line2) : 0;
      int32_t max_lw = w1 > w2 ? w1 : w2;
      int32_t name_y = y + 45;
      uint32_t pill_w = (uint32_t)(max_lw + 10);
      uint32_t pill_h = line2[0] ? (line_h * 2u + 3u) : (line_h + 4u);
      struct gui_rect pill;
      if (pill_w > DESKTOP_ICON_CELL_W) pill_w = DESKTOP_ICON_CELL_W;
      pill = (struct gui_rect){
          x + (int32_t)(DESKTOP_ICON_CELL_W - pill_w) / 2,
          name_y - 2, pill_w, pill_h};
      comp2_fill_rounded_rect(s, clip, &pill, 6u,
                              sel ? t2->accent : 0x00071A24u,
                              sel ? 238u : 122u);
      comp2_draw_text(s, clip,
                      x + (int32_t)(DESKTOP_ICON_CELL_W - (uint32_t)w1) / 2,
                      name_y, CAPY_FONT_CAPTION, line1, 0x00FFFFFFu, 255u);
      if (line2[0]) {
        comp2_draw_text(s, clip,
                        x + (int32_t)(DESKTOP_ICON_CELL_W - (uint32_t)w2) / 2,
                        name_y + (int32_t)line_h, CAPY_FONT_CAPTION,
                        line2, 0x00FFFFFFu, 255u);
      }
    }
  }
}

int desktop_icons_render_display_list(struct gui_surface *s) {
  struct capy_display_list dl;
  struct gui_rect damage_clip;
  const struct gui_rect *clip = NULL;
  const struct gui_theme_palette *theme = compositor_theme();
  const struct font *f = font_default();
  uint32_t usable_h;
  uint32_t usable_w;
  if (!s || !theme) return -1;
  g_di.screen_w = s->width;
  g_di.screen_h = s->height;
  if (compositor_current_render_clip(&damage_clip)) clip = &damage_clip;
  if (comp2_theme()->shell_mode == CAPY_SHELL_AGUAS) {
    desktop_icons_paint_aguas(s, clip);
    return 0;
  }
  usable_h = di_dl_usable_height();
  usable_w = di_dl_usable_width();
  desktop_icons_dl_prepare(&dl);
  if (comp2_theme()->shell_mode != CAPY_SHELL_AGUAS) {
    if (desktop_icons_dl_emit_wallpaper(&dl, s, theme) != 0) return -1;
  }
  if (!f || usable_h == 0u) return capyui_display_adapter_render(&dl, s, clip, 0);
  for (uint32_t i = 0u; i < g_di.count; i++) {
    int32_t x = 0;
    int32_t y = 0;
    int rc;
    di_icon_position(i, &x, &y);
    if (x + (int32_t)DESKTOP_ICON_CELL_W > (int32_t)usable_w) break;
    if (y + (int32_t)DESKTOP_ICON_CELL_H > (int32_t)usable_h) break;
    if (clip && !di_dl_rect_intersects(x - 4, y - 4,
                                       DESKTOP_ICON_CELL_W + 8u,
                                       DESKTOP_ICON_CELL_H + 8u,
                                       clip)) {
      continue;
    }
    rc = desktop_icons_dl_emit_icon(&dl, f, theme, i, usable_w, usable_h);
    if (rc < 0) return -1;
    if (rc > 0) break;
  }
  return capyui_display_adapter_render(&dl, s, clip, 0);
}
#endif
