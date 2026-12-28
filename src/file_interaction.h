/* Shared by the native desktop and Files. No VFS operations here. */
#pragma once
#include "arch/x86_64/timebase.h"
#include "drivers/input/keyboard_compose.h"
#include "drivers/input/keyboard_layout.h"
#include "gui/compositor_v2.h"
#include "util/kstring.h"

struct name_edit {
  int active, select, failed;
  size_t cursor;
  char name[64];
  uint64_t start;
  unsigned phase;
};

static inline void name_begin(struct name_edit *ed, const char *name,
                              int folder) {
  kmemzero(ed, sizeof(*ed));
  kstrcpy(ed->name, sizeof(ed->name), name);
  ed->cursor = kstrlen(ed->name);
  if (!folder) {
    for (size_t i = 1; ed->name[i]; ++i)
      if (ed->name[i] == '.')
        ed->cursor = i;
  }
  ed->active = ed->select = 1;
  ed->start = x64_timebase_now_us();
  if (comp2_theme()->reduce_motion || comp2_theme()->max_performance)
    ed->phase = 8;
}

static inline int name_advance(struct name_edit *ed) {
  if (!ed->active || ed->phase >= 8u)
    return 0;
  uint64_t phase = (x64_timebase_now_us() - ed->start) / 15000u;
  if (phase == ed->phase)
    return 0;
  ed->phase = phase < 8u ? (unsigned)phase : 8u;
  return 1;
}

static inline size_t name_prev(const char *name, size_t n) {
  if (n)
    --n;
  while (n && (name[n] & 0xc0) == 0x80)
    --n;
  return n;
}

static inline size_t name_next(const char *name, size_t n) {
  if (name[n])
    ++n;
  while ((name[n] & 0xc0) == 0x80)
    ++n;
  return n;
}

static inline void name_type(struct name_edit *ed, size_t cap, uint32_t key,
                             uint8_t mods) {
  if (cap > sizeof(ed->name))
    cap = sizeof(ed->name);
  size_t len = kstrlen(ed->name);
  if (key == KEY_LEFT)
    ed->cursor = ed->select ? 0 : name_prev(ed->name, ed->cursor);
  else if (key == KEY_RIGHT)
    ed->cursor = ed->select ? ed->cursor : name_next(ed->name, ed->cursor);
  else if (key == KEY_HOME)
    ed->cursor = 0;
  else if (key == KEY_END)
    ed->cursor = len;
  else if (key == 1 || ((mods & 1) && (key == 'a' || key == 'A'))) {
    ed->select = 1;
    ed->cursor = len;
    return;
  } else {
    size_t a = ed->select ? 0 : ed->cursor, b = ed->cursor;
    char buf[4];
    unsigned n = 0;
    if (key == '\b')
      a = name_prev(ed->name, a);
    else if (key == KEY_DELETE || key == 127) {
      if (!ed->select)
        b = name_next(ed->name, b);
    } else if (key >= 32 && key <= 255 && key != '/' && key != '\\') {
      n = keyboard_compose_cp850_to_utf8((unsigned char)key, buf);
    } else
      return;
    if (len - (b - a) + n >= cap)
      return;
    char tail[sizeof(ed->name)];
    kstrcpy(tail, sizeof(tail), ed->name + b);
    for (unsigned j = 0; j < n; ++j)
      ed->name[a + j] = buf[j];
    ed->cursor = a + n;
    kstrcpy(ed->name + ed->cursor, cap - ed->cursor, tail);
  }
  ed->select = ed->failed = 0;
}

static inline void name_draw(const struct name_edit *ed, struct gui_surface *s,
                             const struct gui_rect *damage, struct gui_rect box,
                             int focused) {
  const struct gui_theme_v2 *t = comp2_theme();
  char prefix[sizeof(ed->name)];
  kstrcpy(prefix, sizeof(prefix), ed->name);
  prefix[ed->cursor] = 0;
  size_t first = 0;
  while (first < ed->cursor &&
         comp2_measure_text(CAPY_FONT_CAPTION, prefix + first) > box.width - 12)
    first = name_next(ed->name, first);
  uint32_t width = comp2_measure_text(CAPY_FONT_CAPTION, prefix + first);
  uint32_t accent = ed->failed ? 0x00D34040u : t->accent;
  comp2_fill_rounded_rect(s, damage, &box, 6, t->panel_bg, 255);
  comp2_stroke_rounded_rect(s, damage, &box, 6, 2, accent, 255);
  struct gui_rect clip = {box.x + 5, box.y + 4, box.width - 10, 18};
  if (ed->select) {
    struct gui_rect sel = {clip.x, clip.y, width * ed->phase / 8, 18};
    comp2_fill_rect_alpha(s, damage, &sel, accent, 85);
  } else if (focused) {
    struct gui_rect caret = {clip.x + (int)width, clip.y, 1, 18};
    comp2_fill_rect_alpha(s, damage, &caret, t->text_primary, 255);
  }
  int32_t x = clip.x, y = clip.y + 1;
  if (damage) {
    int32_t right = clip.x + (int32_t)clip.width,
            bottom = clip.y + (int32_t)clip.height;
    if (clip.x < damage->x)
      clip.x = damage->x;
    if (clip.y < damage->y)
      clip.y = damage->y;
    if (right > damage->x + (int32_t)damage->width)
      right = damage->x + (int32_t)damage->width;
    if (bottom > damage->y + (int32_t)damage->height)
      bottom = damage->y + (int32_t)damage->height;
    if (right <= clip.x || bottom <= clip.y)
      return;
    clip.width = (uint32_t)(right - clip.x);
    clip.height = (uint32_t)(bottom - clip.y);
  }
  comp2_draw_text(s, &clip, x, y, CAPY_FONT_CAPTION, ed->name + first,
                  t->text_primary, 255);
}

int fm_path_exists(const char *path);
int fm_edit_tick(void);
void file_drag_update(int32_t x, int32_t y, const char *name, int folder,
                      int valid);
void file_drag_end(void);
void file_drag_paint(struct gui_surface *s, const struct gui_rect *clip);
