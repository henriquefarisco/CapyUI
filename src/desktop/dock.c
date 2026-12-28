#include "internal/aguas_shell.h"

#include "arch/x86_64/timebase.h"
#include "core/system_init.h"
#include "gui/taskbar.h"
#include "util/kstring.h"

#include <stddef.h>

#define DOCK_PLAQUE_BASE 48
#define DOCK_PLAQUE_MAX  66
#define DOCK_GAP 12
#define DOCK_DIVIDER_GAP 16
#define DOCK_PAD_X 18
#define DOCK_RADIUS 26u
#define DOCK_MAX_ITEMS 12
#define DOCK_CTX_W 220u
#define DOCK_CTX_ROWS 7

extern struct system_settings g_shell_settings;

static void dock_init_default_pins(void) {
  for (int i = 0; i < (int)CAPY_PLAQUE_COUNT && i < 12; ++i) {
    g_shell_settings.dock_pins[i] = (uint8_t)i;
  }
  for (int i = (int)CAPY_PLAQUE_COUNT; i < 12; ++i) {
    g_shell_settings.dock_pins[i] = 0xFFu;
  }
}

static int dock_read_pinned(uint8_t out_pins[12]) {
  uint8_t seen[CAPY_PLAQUE_COUNT];
  int n = 0;
  for (int i = 0; i < (int)CAPY_PLAQUE_COUNT; ++i) seen[i] = 0u;
  for (int i = 0; i < 12; ++i) {
    uint8_t p = g_shell_settings.dock_pins[i];
    if (p == 0xFFu) break;
    if (p < CAPY_PLAQUE_COUNT && !seen[p]) {
      seen[p] = 1u;
      out_pins[n++] = p;
    }
  }
  if (n == 0) {
    dock_init_default_pins();
    for (int i = 0; i < (int)CAPY_PLAQUE_COUNT && i < 12; ++i) {
      out_pins[n++] = (uint8_t)i;
    }
  }
  for (int i = n; i < 12; ++i) out_pins[i] = 0xFFu;
  return n;
}

static void dock_write_pinned(const uint8_t pins[12], int n) {
  int i;
  for (i = 0; i < n && i < 12; ++i) g_shell_settings.dock_pins[i] = pins[i];
  for (; i < 12; ++i) g_shell_settings.dock_pins[i] = 0xFFu;
  (void)system_save_settings(&g_shell_settings);
  compositor_invalidate_all();
}

static int dock_build_items(uint8_t out_plaques[DOCK_MAX_ITEMS],
                            int *out_pinned_count) {
  uint8_t pinned[12];
  uint8_t in_dock[CAPY_PLAQUE_COUNT];
  int pn = dock_read_pinned(pinned);
  int count = 0;
  for (int i = 0; i < (int)CAPY_PLAQUE_COUNT; ++i) in_dock[i] = 0u;
  for (int i = 0; i < pn && count < DOCK_MAX_ITEMS; ++i) {
    out_plaques[count++] = pinned[i];
    in_dock[pinned[i]] = 1u;
  }
  if (out_pinned_count) *out_pinned_count = count;
  for (uint8_t p = 0u; p < CAPY_PLAQUE_COUNT && count < DOCK_MAX_ITEMS; ++p) {
    if (!in_dock[p] && aguas_shell_count_app_windows(p, NULL, 1) > 0) {
      out_plaques[count++] = p;
    }
  }
  return count;
}

int aguas_dock_is_pinned(uint8_t plaque_id) {
  uint8_t pinned[12];
  int pn = dock_read_pinned(pinned);
  for (int i = 0; i < pn; ++i) {
    if (pinned[i] == plaque_id) return 1;
  }
  return 0;
}

void aguas_dock_toggle_pin(uint8_t plaque_id) {
  uint8_t pinned[12];
  int pn;
  int found = -1;
  if (plaque_id >= CAPY_PLAQUE_COUNT) return;
  pn = dock_read_pinned(pinned);
  for (int i = 0; i < pn; ++i) {
    if (pinned[i] == plaque_id) { found = i; break; }
  }
  if (found >= 0) {
    if (pn <= 1) return; /* Keep at least one pinned shortcut on Dock. */
    for (int i = found; i < pn - 1; ++i) pinned[i] = pinned[i + 1];
    pn--;
  } else if (pn < 12) {
    pinned[pn++] = plaque_id;
  }
  dock_write_pinned(pinned, pn);
}

void aguas_dock_move_pin(uint8_t plaque_id, int dir) {
  uint8_t pinned[12];
  int pn = dock_read_pinned(pinned);
  int idx = -1;
  int target;
  for (int i = 0; i < pn; ++i) {
    if (pinned[i] == plaque_id) { idx = i; break; }
  }
  if (idx < 0) return;
  target = idx + (dir < 0 ? -1 : 1);
  if (target < 0 || target >= pn) return;
  pinned[idx] = pinned[target];
  pinned[target] = plaque_id;
  dock_write_pinned(pinned, pn);
}

void aguas_dock_reset_default_pins(void) {
  dock_init_default_pins();
  (void)system_save_settings(&g_shell_settings);
  compositor_invalidate_all();
}

static void dock_compute_layout(uint8_t out_plaques[DOCK_MAX_ITEMS],
                                int *out_count, int *out_pinned_count,
                                int *out_div_slot, struct gui_rect *out_dock,
                                struct gui_rect out_slots[DOCK_MAX_ITEMS]) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  uint32_t sw = g_aguas.ds ? g_aguas.ds->screen_w : 1280u;
  uint32_t sh = g_aguas.ds ? g_aguas.ds->screen_h : 720u;
  int pinned_n = 0;
  int count = dock_build_items(out_plaques, &pinned_n);
  int div_slot = -1;
  int sizes[DOCK_MAX_ITEMS];
  int32_t base_cx[DOCK_MAX_ITEMS];
  int mag_on = (t2->dock_magnification && !t2->reduce_motion &&
                !t2->max_performance && g_aguas.dock_hover_slot >= 0);
  int32_t total_base_w = DOCK_PAD_X * 2;
  int32_t total_w = DOCK_PAD_X * 2;
  int32_t start_x, cur_x;
  int32_t dock_bottom = (int32_t)sh - AGUAS_DOCK_BOTTOM_MARGIN;

  if (count > pinned_n) {
    div_slot = pinned_n;
  } else if (count >= 4 && out_plaques[count - 2] == CAPY_PLAQUE_SETTINGS) {
    div_slot = count - 2;
  }

  for (int i = 0; i < count; ++i) {
    if (i > 0) total_base_w += DOCK_GAP;
    if (i == div_slot) total_base_w += DOCK_DIVIDER_GAP;
    total_base_w += DOCK_PLAQUE_BASE;
  }
  int32_t base_x = (int32_t)(sw > (uint32_t)total_base_w ? (sw - (uint32_t)total_base_w) / 2u : 12u);
  cur_x = base_x + DOCK_PAD_X;
  for (int i = 0; i < count; ++i) {
    if (i == div_slot) cur_x += DOCK_DIVIDER_GAP;
    base_cx[i] = cur_x + DOCK_PLAQUE_BASE / 2;
    cur_x += DOCK_PLAQUE_BASE + DOCK_GAP;
  }

  for (int i = 0; i < count; ++i) {
    int32_t sz = DOCK_PLAQUE_BASE;
    if (mag_on) {
      int32_t dx = g_aguas.dock_hover_x - base_cx[i];
      if (dx < 0) dx = -dx;
      const int32_t radius = 140;
      if (dx < radius) {
        int32_t u = 1024 - (dx * dx * 1024) / (radius * radius);
        int32_t gain = (u * u) >> 10;
        sz = DOCK_PLAQUE_BASE + (((DOCK_PLAQUE_MAX - DOCK_PLAQUE_BASE) * gain) >> 10);
      }
    }
    sizes[i] = sz;
    if (i > 0) total_w += DOCK_GAP;
    if (i == div_slot) total_w += DOCK_DIVIDER_GAP;
    total_w += sz;
  }

  if (total_w + 24 > (int32_t)sw) total_w = (int32_t)sw - 24;
  start_x = (int32_t)(sw > (uint32_t)total_w ? (sw - (uint32_t)total_w) / 2u : 12u);
  if (out_dock) {
    out_dock->x = start_x;
    out_dock->y = dock_bottom - AGUAS_DOCK_H;
    out_dock->width = (uint32_t)total_w;
    out_dock->height = AGUAS_DOCK_H;
  }
  cur_x = start_x + DOCK_PAD_X;
  for (int i = 0; i < count; ++i) {
    if (i == div_slot) cur_x += DOCK_DIVIDER_GAP;
    if (out_slots) {
      int32_t sz = sizes[i];
      out_slots[i].x = cur_x;
      out_slots[i].y = dock_bottom - 12 - sz;
      out_slots[i].width = (uint32_t)sz;
      out_slots[i].height = (uint32_t)sz;
    }
    cur_x += sizes[i] + DOCK_GAP;
  }
  if (out_count) *out_count = count;
  if (out_pinned_count) *out_pinned_count = pinned_n;
  if (out_div_slot) *out_div_slot = div_slot;
}

void aguas_dock_bounds(struct gui_rect *out) {
  uint8_t plaques[DOCK_MAX_ITEMS];
  dock_compute_layout(plaques, NULL, NULL, NULL, out, NULL);
}

int aguas_dock_slot_center_x(uint8_t plaque_id) {
  uint8_t plaques[DOCK_MAX_ITEMS];
  struct gui_rect dock;
  struct gui_rect slots[DOCK_MAX_ITEMS];
  int count = 0;
  dock_compute_layout(plaques, &count, NULL, NULL, &dock, slots);
  for (int i = 0; i < count; ++i) {
    if (plaques[i] == plaque_id) {
      return slots[i].x + (int32_t)slots[i].width / 2;
    }
  }
  return dock.x + (int32_t)dock.width / 2;
}

static int dock_hover_slot_at(int32_t x, int32_t y, uint8_t *out_plaque,
                              struct gui_rect *out_slot) {
  uint8_t plaques[DOCK_MAX_ITEMS];
  struct gui_rect dock;
  struct gui_rect slots[DOCK_MAX_ITEMS];
  int count = 0;
  int best = -1;
  int32_t best_dist = 0x7FFFFFFF;
  dock_compute_layout(plaques, &count, NULL, NULL, &dock, slots);
  if (count <= 0 ||
      x < dock.x - 10 || x >= dock.x + (int32_t)dock.width + 10 ||
      y < dock.y - 24 || y >= dock.y + (int32_t)dock.height + 4) {
    return -1;
  }
  for (int i = 0; i < count; ++i) {
    int32_t cx = slots[i].x + (int32_t)slots[i].width / 2;
    int32_t d = x - cx;
    if (d < 0) d = -d;
    if (d < best_dist) {
      best_dist = d;
      best = i;
    }
  }
  if (best >= 0) {
    if (out_plaque) *out_plaque = plaques[best];
    if (out_slot) *out_slot = slots[best];
  }
  return best;
}

static int dock_slot_at(int32_t x, int32_t y, uint8_t *out_plaque,
                        struct gui_rect *out_slot) {
  uint8_t plaques[DOCK_MAX_ITEMS];
  struct gui_rect dock;
  struct gui_rect slots[DOCK_MAX_ITEMS];
  int count = 0;
  dock_compute_layout(plaques, &count, NULL, NULL, &dock, slots);
  if (x < dock.x - 6 || x >= dock.x + (int32_t)dock.width + 6 ||
      y < dock.y - 24 || y >= dock.y + (int32_t)dock.height + 4) {
    return -1;
  }
  for (int i = 0; i < count; ++i) {
    struct gui_rect hit = {slots[i].x - DOCK_GAP / 2, slots[i].y - 8,
                           slots[i].width + (uint32_t)DOCK_GAP,
                           slots[i].height + 20u};
    if (aguas_pt_in_rect(x, y, &hit)) {
      if (out_plaque) *out_plaque = plaques[i];
      if (out_slot) *out_slot = slots[i];
      return i;
    }
  }
  return -1;
}

int aguas_dock_icon_at(int32_t x, int32_t y) {
  uint8_t p = 0u;
  if (dock_slot_at(x, y, &p, NULL) < 0) return -1;
  return (int)p;
}

static int dock_intersect_rect(const struct gui_rect *a,
                               const struct gui_rect *b,
                               struct gui_rect *out) {
  if (!b || !out || b->width == 0u || b->height == 0u) return 0;
  if (!a) {
    *out = *b;
    return 1;
  }
  int32_t x0 = a->x > b->x ? a->x : b->x;
  int32_t y0 = a->y > b->y ? a->y : b->y;
  int32_t ax1 = a->x + (int32_t)a->width;
  int32_t ay1 = a->y + (int32_t)a->height;
  int32_t bx1 = b->x + (int32_t)b->width;
  int32_t by1 = b->y + (int32_t)b->height;
  int32_t x1 = ax1 < bx1 ? ax1 : bx1;
  int32_t y1 = ay1 < by1 ? ay1 : by1;
  if (x0 >= x1 || y0 >= y1) return 0;
  out->x = x0;
  out->y = y0;
  out->width = (uint32_t)(x1 - x0);
  out->height = (uint32_t)(y1 - y0);
  return 1;
}

void aguas_dock_paint(struct gui_surface *s) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  const struct gui_rect *clip = comp2_render_clip();
  uint32_t app_count = 0u;
  const struct aguas_app_entry *apps = aguas_shell_apps(&app_count);
  uint8_t plaques[DOCK_MAX_ITEMS];
  struct gui_rect dock;
  struct gui_rect slots[DOCK_MAX_ITEMS];
  struct gui_rect hover_sr = {0, 0, 0u, 0u};
  int hover_pid = -1;
  int count = 0;
  int pinned_n = 0;
  int div_slot = -1;
  int opaque = (t2->reduce_transparency || t2->max_performance) ? 1 : 0;
  int default_teal = (t2->accent == 0u || t2->accent == 0x00006B60u ||
                      t2->accent == 0x0066EDD2u || t2->accent == 0x000D8A74u);
  uint32_t active_ring = default_teal ? 0x0064F7D9u
                                      : comp2_adjust_brightness(t2->accent, 145u);
  uint32_t active_halo = default_teal ? 0x002FA27Cu : t2->accent;

  dock_compute_layout(plaques, &count, &pinned_n, &div_slot, &dock, slots);
  (void)pinned_n;
  if (!opaque) {
    struct gui_rect inner = {dock.x + 1, dock.y + 1,
                             dock.width > 2u ? dock.width - 2u : dock.width,
                             dock.height > 2u ? dock.height - 2u : dock.height};
    struct gui_rect gloss = {dock.x + 3, dock.y + 2,
                             dock.width > 6u ? dock.width - 6u : dock.width,
                             18u};
    struct gui_rect top_band = {dock.x, dock.y, dock.width, 18u};
    struct gui_rect top_clip;

    comp2_draw_shadow(s, clip, &dock, DOCK_RADIUS, 6, 10u, 0x00020B12u,
                      t2->dark_mode ? 105u : 95u);
    comp2_backdrop_blur_region(
        s, clip, &dock, 12u,
        t2->dark_mode ? 0x000A1620u : 0x000E1F28u,
        t2->dark_mode ? 184u : 176u, 0u, 0u, DOCK_RADIUS);
    comp2_fill_rounded_rect(s, clip, &gloss, 18u, 0x00FFFFFFu, 14u);
    comp2_stroke_rounded_rect(s, clip, &inner, DOCK_RADIUS - 1u, 1u,
                              0x00FFFFFFu, 28u);
    comp2_draw_glass_rim(s, clip, &dock, DOCK_RADIUS, 0x00CBEAE6u,
                         t2->dark_mode ? 136u : 148u, 52u);
    if (dock_intersect_rect(clip, &top_band, &top_clip)) {
      comp2_stroke_rounded_rect(s, &top_clip, &dock, DOCK_RADIUS, 1u,
                                0x00F0FCFAu, 68u);
      comp2_stroke_rounded_rect(s, &top_clip, &inner, DOCK_RADIUS - 1u, 1u,
                                0x00FFFFFFu, 38u);
    }
  } else {
    comp2_fill_rounded_rect(s, clip, &dock, DOCK_RADIUS, 0x0011202Bu, 255u);
    comp2_stroke_rounded_rect(s, clip, &dock, DOCK_RADIUS, 1u,
                              0x008BB8B0u, 220u);
  }

  for (int i = 0; i < count; ++i) {
    uint8_t pid = plaques[i];
    if (pid >= app_count) continue;
    struct gui_rect sr = slots[i];
    struct gui_rect draw_sr = sr;
    struct gui_window *wins[4];
    int nwin = aguas_shell_count_app_windows(pid, wins, 4);
    int is_focused = 0;
    int hovered = (g_aguas.dock_hover_idx == (int)pid);
    int pressed = (g_aguas.dock_press_plaque == (int)pid);
    uint32_t pr;
    for (int k = 0; k < nwin; ++k) {
      if (wins[k]->focused) { is_focused = 1; break; }
    }

    if (i == div_slot) {
      struct gui_rect div_d = {sr.x - 7, dock.y + 16, 1u,
                               (uint32_t)AGUAS_DOCK_H - 32u};
      struct gui_rect div_l = {sr.x - 6, dock.y + 16, 1u,
                               (uint32_t)AGUAS_DOCK_H - 32u};
      comp2_fill_rect_alpha(s, clip, &div_d, 0x00000000u, 48u);
      comp2_fill_rect_alpha(s, clip, &div_l, 0x00FFFFFFu, 68u);
    }

    if (pressed) {
      draw_sr.y += 1;
    } else if (hovered && !t2->reduce_motion && !t2->max_performance) {
      draw_sr.y -= t2->dock_magnification ? 1 : 2;
    }
    pr = (draw_sr.width * 25u + 50u) / 100u;

    /* Luminous focus halo or soft hover halo behind plaque. */
    if (is_focused) {
      struct gui_rect halo_out = {draw_sr.x - 4, draw_sr.y - 4,
                                  draw_sr.width + 8u, draw_sr.height + 8u};
      struct gui_rect halo_mid = {draw_sr.x - 3, draw_sr.y - 3,
                                  draw_sr.width + 6u, draw_sr.height + 6u};
      comp2_fill_rounded_rect(s, clip, &halo_out, pr + 4u, active_halo, 62u);
      comp2_stroke_rounded_rect(s, clip, &halo_mid, pr + 3u, 2u,
                                active_halo, 92u);
    } else if (hovered) {
      struct gui_rect halo = {draw_sr.x - 3, draw_sr.y - 3,
                              draw_sr.width + 6u, draw_sr.height + 6u};
      comp2_fill_rounded_rect(s, clip, &halo, pr + 3u, 0x00FFFFFFu, 34u);
    }

    comp2_draw_app_plaque(s, clip, draw_sr.x, draw_sr.y, draw_sr.width,
                          apps[pid].plaque_id, 255u);

    if (pressed) {
      comp2_fill_rounded_rect(s, clip, &draw_sr, pr, 0x00000000u, 64u);
      comp2_stroke_rounded_rect(s, clip, &draw_sr, pr, 1u, 0x00000000u, 96u);
    }

    /* 2px luminous cyan-mint squircle ring on focused app; crisp white rim on hover. */
    if (is_focused) {
      struct gui_rect ring_r = {draw_sr.x - 2, draw_sr.y - 2,
                                draw_sr.width + 4u, draw_sr.height + 4u};
      struct gui_rect top_band = {ring_r.x, ring_r.y, ring_r.width, 14u};
      struct gui_rect top_clip;
      comp2_stroke_rounded_rect(s, clip, &ring_r, pr + 2u, 2u,
                                active_ring, 235u);
      if (dock_intersect_rect(clip, &top_band, &top_clip)) {
        comp2_stroke_rounded_rect(s, &top_clip, &ring_r, pr + 2u, 1u,
                                  0x00E8FFFAu, 128u);
      }
    } else if (hovered) {
      struct gui_rect rim_r = {draw_sr.x - 1, draw_sr.y - 1,
                               draw_sr.width + 2u, draw_sr.height + 2u};
      comp2_stroke_rounded_rect(s, clip, &rim_r, pr + 1u, 1u,
                                0x00FFFFFFu, 145u);
    }

    /* Glowing bottom pill (18x4) for focused app; crisp 3px white dot for running apps. */
    if (is_focused) {
      struct gui_rect pill = {sr.x + ((int32_t)sr.width - 18) / 2,
                              dock.y + AGUAS_DOCK_H - 8, 18u, 4u};
      struct gui_rect glow1 = {pill.x - 3, pill.y - 2, 24u, 8u};
      struct gui_rect glow2 = {pill.x - 1, pill.y - 1, 20u, 6u};
      struct gui_rect core = {pill.x + 3, pill.y + 1, 12u, 1u};
      if (!opaque) {
        comp2_fill_rounded_rect(s, clip, &glow1, 4u, active_halo, 88u);
        comp2_fill_rounded_rect(s, clip, &glow2, 3u, active_ring, 112u);
      }
      comp2_fill_rounded_rect(s, clip, &pill, 2u, active_ring, 255u);
      comp2_fill_rect_alpha(s, clip, &core, 0x00E8FFFAu, 175u);
    } else if (nwin > 0) {
      int32_t cx = sr.x + (int32_t)sr.width / 2;
      int32_t cy = dock.y + AGUAS_DOCK_H - 6;
      if (!opaque) {
        comp2_draw_circle_aa(s, clip, cx, cy, 4, 0x00FFFFFFu, 44u);
      }
      comp2_draw_circle_aa(s, clip, cx, cy, 3, 0x00FFFFFFu, 238u);
    }

    if (hovered) {
      hover_pid = (int)pid;
      hover_sr = draw_sr;
    }
  }

  /* Paint hovered icon tooltip above all icons so neighbors never clip it. */
  if (hover_pid >= 0 && (uint32_t)hover_pid < app_count &&
      !g_aguas.dock_preview_open && g_aguas.overlay == AGUAS_OV_NONE) {
    uint32_t tw = comp2_measure_text(CAPY_FONT_CAPTION, apps[hover_pid].label) + 20u;
    int32_t cap_h = (int32_t)comp2_text_line_height(CAPY_FONT_CAPTION);
    struct gui_rect tip = {hover_sr.x + ((int32_t)hover_sr.width - (int32_t)tw) / 2,
                           hover_sr.y - 32, tw, 24u};
    if (tip.x < 8) tip.x = 8;
    if (tip.x + (int32_t)tip.width > (int32_t)s->width - 8) {
      tip.x = (int32_t)s->width - (int32_t)tip.width - 8;
    }
    aguas_draw_glass_panel(s, &tip, 9u, t2->dark_mode ? 208u : 196u);
    if (!opaque) {
      comp2_draw_glass_rim(s, clip, &tip, 9u,
                           t2->dark_mode ? 0x009AF2F5u : 0x00F0FCFBu,
                           t2->dark_mode ? 135u : 195u,
                           t2->dark_mode ? 42u : 110u);
    }
    comp2_draw_text(s, clip, tip.x + 10, tip.y + (24 - cap_h) / 2,
                    CAPY_FONT_CAPTION, apps[hover_pid].label,
                    t2->text_primary, 255u);
  }
}

int aguas_dock_handle_mouse_down(int32_t x, int32_t y) {
  int idx = aguas_dock_icon_at(x, y);
  if (idx < 0) return 0;
  g_aguas.dock_press_plaque = idx;
  struct gui_window *win = aguas_shell_find_app_window((uint8_t)idx);
  aguas_shell_close_overlays();
  if (win) {
    if (win->minimized || !win->visible) compositor_show_window(win->id);
    if (win->workspace_id != compositor_active_workspace()) {
      compositor_set_active_workspace(win->workspace_id);
    }
    compositor_focus_window(win->id);
    if (g_aguas.ds) taskbar_set_focused(&g_aguas.ds->taskbar, win->id);
    compositor_invalidate_all();
    return 1;
  }
  aguas_shell_launch_app_by_plaque((uint8_t)idx);
  return 1;
}

int aguas_dock_handle_right_click(int32_t x, int32_t y) {
  uint8_t pid = 0u;
  struct gui_rect dock, sr;
  if (dock_slot_at(x, y, &pid, &sr) < 0) return 0;
  aguas_dock_bounds(&dock);
  g_aguas.dock_preview_open = 0;
  g_aguas.dock_context_idx = (int)pid;
  g_aguas.dock_ctx_x = sr.x + (int32_t)sr.width / 2 - (int32_t)DOCK_CTX_W / 2;
  if (g_aguas.dock_ctx_x < 10) g_aguas.dock_ctx_x = 10;
  if (g_aguas.dock_ctx_x + (int32_t)DOCK_CTX_W >
      (int32_t)(g_aguas.ds ? g_aguas.ds->screen_w : 1280u) - 10) {
    g_aguas.dock_ctx_x =
        (int32_t)(g_aguas.ds ? g_aguas.ds->screen_w : 1280u) - (int32_t)DOCK_CTX_W - 10;
  }
  g_aguas.dock_ctx_y = dock.y - (DOCK_CTX_ROWS * 28 + 26);
  g_aguas.hover_dock_ctx_row = -1;
  g_aguas.overlay = AGUAS_OV_DOCK_CONTEXT;
  compositor_invalidate_all();
  return 1;
}

int aguas_dock_handle_mouse_move(int32_t x, int32_t y) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  uint8_t pid = 0u;
  int slot = dock_hover_slot_at(x, y, &pid, NULL);
  int idx = slot >= 0 ? (int)pid : -1;
  int prev_idx = g_aguas.dock_hover_idx;
  int prev_slot = g_aguas.dock_hover_slot;
  int32_t dx = x - g_aguas.dock_hover_x;
  if (dx < 0) dx = -dx;

  g_aguas.dock_hover_x = x;
  g_aguas.dock_hover_slot = slot;
  if (idx != prev_idx) {
    g_aguas.dock_hover_idx = idx;
    g_aguas.dock_hover_since_us = idx >= 0 ? x64_timebase_now_us() : 0u;
    if (g_aguas.dock_preview_open && idx >= 0 && idx != g_aguas.dock_preview_idx) {
      if (aguas_shell_count_app_windows((uint8_t)idx, NULL, 1) > 0) {
        g_aguas.dock_preview_idx = idx;
      } else {
        g_aguas.dock_preview_open = 0;
        g_aguas.dock_preview_idx = -1;
      }
    }
    compositor_invalidate_all();
  } else if (slot != prev_slot ||
             (slot >= 0 && t2->dock_magnification && !t2->reduce_motion &&
              !t2->max_performance && dx >= 2)) {
    compositor_invalidate_all();
  }
  return idx >= 0;
}

void aguas_dock_context_paint(struct gui_surface *s) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  const struct gui_rect *clip = comp2_render_clip();
  int opaque = (t2->reduce_transparency || t2->max_performance) ? 1 : 0;
  int pinned = (g_aguas.dock_context_idx >= 0)
                   ? aguas_dock_is_pinned((uint8_t)g_aguas.dock_context_idx)
                   : 1;
  const char *opts[DOCK_CTX_ROWS] = {
      "Abrir / Focar",
      "Minimizar / Restaurar",
      "Mover para esquerda",
      "Mover para direita",
      pinned ? "Remover da Dock" : "Fixar na Dock",
      "Restaurar padr\xc3\xa3" "o",
      "Fechar aplicativo"};
  static const uint16_t icons[DOCK_CTX_ROWS] = {
      CAPY_ICON_APP_WINDOW, CAPY_ICON_WINDOW_MINIMIZE, CAPY_ICON_CHEVRON_LEFT,
      CAPY_ICON_CHEVRON_RIGHT, CAPY_ICON_PLUS, CAPY_ICON_SETTINGS,
      CAPY_ICON_WINDOW_CLOSE};
  uint32_t h = (uint32_t)(16 + DOCK_CTX_ROWS * 28);
  struct gui_rect r = {g_aguas.dock_ctx_x, g_aguas.dock_ctx_y, DOCK_CTX_W, h};
  int32_t body_h = (int32_t)comp2_text_line_height(CAPY_FONT_BODY);
  aguas_draw_glass_panel(s, &r, 14u, t2->dark_mode ? 208u : 196u);
  if (!opaque) {
    struct gui_rect inner = {r.x + 1, r.y + 1, r.width - 2u, r.height - 2u};
    comp2_stroke_rounded_rect(s, clip, &inner, 13u, 1u, 0x00FFFFFFu,
                              t2->dark_mode ? 34u : 72u);
  }
  for (int i = 0; i < DOCK_CTX_ROWS; ++i) {
    struct gui_rect rr = {r.x + 8, r.y + 8 + i * 28, r.width - 16u, 26u};
    int hov = (g_aguas.hover_dock_ctx_row == i);
    uint16_t ic = (i == 4 && pinned) ? CAPY_ICON_TRASH : icons[i];
    uint32_t fg = (i == 6) ? (hov ? t2->danger_fg : t2->danger_bg)
                           : (hov ? (t2->dark_mode ? 0x00D8FCF3u : t2->selection_fg)
                                  : t2->text_primary);
    if (i == 6) {
      struct gui_rect sep = {r.x + 12, rr.y - 1, r.width - 24u, 1u};
      comp2_fill_rect_alpha(s, clip, &sep, t2->border_subtle, 140u);
    }
    if (hov) {
      uint32_t hbg = (i == 6) ? t2->danger_bg
                              : (t2->dark_mode ? 0x001D4245u : t2->selection_bg);
      uint32_t hrim = (i == 6) ? 0x00FF8A92u
                               : (t2->dark_mode ? 0x0064F7D9u : t2->accent);
      comp2_fill_rounded_rect(s, clip, &rr, 8u, hbg, 232u);
      comp2_stroke_rounded_rect(s, clip, &rr, 8u, 1u, hrim, 130u);
    }
    comp2_draw_icon(s, clip, rr.x + 8, rr.y + 5, 15u, ic, fg, 255u);
    comp2_draw_text(s, clip, rr.x + 30, rr.y + (26 - body_h) / 2,
                    CAPY_FONT_BODY, opts[i], fg, 255u);
  }
}

int aguas_dock_context_handle_mouse_down(int32_t x, int32_t y) {
  uint32_t h = (uint32_t)(16 + DOCK_CTX_ROWS * 28);
  struct gui_rect r = {g_aguas.dock_ctx_x, g_aguas.dock_ctx_y, DOCK_CTX_W, h};
  int idx = g_aguas.dock_context_idx;
  if (!aguas_pt_in_rect(x, y, &r)) return 0;
  for (int i = 0; i < DOCK_CTX_ROWS; ++i) {
    struct gui_rect rr = {r.x + 8, r.y + 8 + i * 28, r.width - 16u, 26u};
    if (aguas_pt_in_rect(x, y, &rr)) {
      struct gui_window *win = aguas_shell_find_app_window((uint8_t)idx);
      aguas_shell_close_overlays();
      if (i == 0) {
        if (win) {
          compositor_show_window(win->id);
          compositor_focus_window(win->id);
        } else {
          aguas_shell_launch_app_by_plaque((uint8_t)idx);
        }
      } else if (i == 1 && win) {
        if (win->minimized || !win->visible) {
          compositor_show_window(win->id);
          compositor_focus_window(win->id);
        } else {
          compositor_minimize_window(win->id);
        }
      } else if (i == 2 && idx >= 0) {
        aguas_dock_move_pin((uint8_t)idx, -1);
      } else if (i == 3 && idx >= 0) {
        aguas_dock_move_pin((uint8_t)idx, +1);
      } else if (i == 4 && idx >= 0) {
        aguas_dock_toggle_pin((uint8_t)idx);
      } else if (i == 5) {
        aguas_dock_reset_default_pins();
      } else if (i == 6 && win) {
        desktop_close_window(g_aguas.ds, win);
      }
      return 1;
    }
  }
  return 1;
}

int aguas_dock_context_handle_mouse_move(int32_t x, int32_t y) {
  uint32_t h = (uint32_t)(16 + DOCK_CTX_ROWS * 28);
  struct gui_rect r = {g_aguas.dock_ctx_x, g_aguas.dock_ctx_y, DOCK_CTX_W, h};
  int next = -1;
  if (aguas_pt_in_rect(x, y, &r)) {
    for (int i = 0; i < DOCK_CTX_ROWS; ++i) {
      struct gui_rect rr = {r.x + 8, r.y + 8 + i * 28, r.width - 16u, 26u};
      if (aguas_pt_in_rect(x, y, &rr)) { next = i; break; }
    }
  }
  if (next != g_aguas.hover_dock_ctx_row) {
    g_aguas.hover_dock_ctx_row = next;
    compositor_invalidate_all();
  }
  return next >= 0;
}
