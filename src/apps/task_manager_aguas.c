#include "apps/task_manager.h"
#include "gui/compositor.h"
#include "gui/compositor_assets_ids.h"
#include "gui/compositor_v2.h"
#include "kernel/container.h"
#include "kernel/process.h"
#include "kernel/process_iter.h"
#include "kernel/task.h"
#include "kernel/task_iter.h"
#include "services/service_manager.h"
#include "task_manager_containers.h"
#include "util/kstring.h"

#include <stddef.h>
#include <stdint.h>

static int g_tm_details_open = 0;
static int g_tm_hover_zone = 0; /* 0=none, 1=tab, 2=row, 3=footer */
static int g_tm_hover_idx = -1;

static uint32_t tm_hover_bg(uint32_t base, int hovered) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  if (!hovered) return base;
  return comp2_adjust_brightness(base, t2->dark_mode ? 118u : 94u);
}

static void tm_append_u64(char *buf, size_t cap, uint64_t val) {
  kbuf_append_u64(buf, cap, val);
}

static const enum task_manager_view k_tab_views[4] = {
    TASK_MANAGER_VIEW_CONTAINERS,
    TASK_MANAGER_VIEW_PROCESSES,
    TASK_MANAGER_VIEW_TASKS,
    TASK_MANAGER_VIEW_SERVICES};

static const char *const k_tab_titles[4] = {
    "Cont\xc3\xaa" "ineres", "Processos", "Tarefas", "Servi\xc3\xa7" "os"};

static int tm_selected_protected(const struct task_manager_app *app) {
  struct capy_container_stats st;
  if (!app || app->selected < 0) return 0;
  if (app->view != TASK_MANAGER_VIEW_CONTAINERS) return 0;
  if (task_manager_container_for_row(app->selected, &st) != 0) return 0;
  return st.tier < CAPY_TIER_APP_CONTAINER ? 1 : 0;
}

int task_manager_aguas_paint(struct task_manager_app *app) {
  struct gui_surface *s;
  const struct gui_theme_v2 *t2 = comp2_theme();
  struct capy_system_qos_summary sum;
  uint32_t sw, sh;
  int32_t list_y = 104;
  int32_t footer_y;
  int row = 0;
  if (!app || !app->window || t2->shell_mode != CAPY_SHELL_AGUAS ||
      app->window->surface.width < 360u) {
    return -1;
  }
  s = &app->window->surface;
  sw = s->width;
  sh = s->height;
  footer_y = (int32_t)sh - 48;

  {
    struct gui_rect bg = {0, 0, sw, sh};
    comp2_fill_rect_alpha(s, NULL, &bg, t2->card_bg, 255u);
  }

  /* Segmented view selector pill (06-tarefas.png) */
  {
    struct gui_rect seg = {16, 12, sw - 32u, 34u};
    uint32_t tab_w = (seg.width - 8u) / 4u;
    comp2_fill_rounded_rect(s, NULL, &seg, 11u, t2->sidebar_bg, 255u);
    comp2_stroke_rounded_rect(s, NULL, &seg, 11u, 1u, t2->border_subtle, 160u);
    for (int i = 0; i < 4; ++i) {
      int active = (app->view == k_tab_views[i]);
      int hov = (g_tm_hover_zone == 1 && g_tm_hover_idx == i);
      struct gui_rect tr = {seg.x + 4 + i * (int32_t)tab_w, seg.y + 4,
                            tab_w - 2u, 26u};
      if (active || hov) {
        comp2_fill_rounded_rect(s, NULL, &tr, 8u,
                                active ? t2->card_bg : tm_hover_bg(t2->sidebar_bg, 1),
                                255u);
        if (active) {
          comp2_stroke_rounded_rect(s, NULL, &tr, 8u, 1u, t2->border_subtle, 180u);
        }
      }
      comp2_draw_text(s, NULL, tr.x + 14, tr.y + 5, CAPY_FONT_BODY,
                      k_tab_titles[i],
                      active ? t2->accent : t2->text_secondary, 255u);
    }
  }

  /* Reservas protegidas banner */
  container_system_summary_get(&sum);
  {
    struct gui_rect ban = {16, 56, sw - 32u, 36u};
    char line[128];
    kstrcpy(line, sizeof(line), "Reservas protegidas \xc2\xb7 N\xc3\xba" "cleo ");
    tm_append_u64(line, sizeof(line), sum.core_reserve_kib / 1024u);
    kbuf_append(line, sizeof(line), " MiB \xc2\xb7 Desktop ");
    tm_append_u64(line, sizeof(line), sum.desktop_reserve_kib / 1024u);
    kbuf_append(line, sizeof(line), " MiB \xc2\xb7 Livre ");
    tm_append_u64(line, sizeof(line), sum.free_ram_kib / 1024u);
    kbuf_append(line, sizeof(line), " MiB \xc2\xb7 ");
    tm_append_u64(line, sizeof(line), sum.online_cpus);
    kbuf_append(line, sizeof(line), " CPUs");

    comp2_fill_rounded_rect(s, NULL, &ban, 10u, t2->selection_bg, 255u);
    comp2_stroke_rounded_rect(s, NULL, &ban, 10u, 1u, t2->border_subtle, 180u);
    comp2_draw_icon(s, NULL, ban.x + 12, ban.y + 10, 16u, CAPY_ICON_SHIELD,
                    t2->accent, 255u);
    comp2_draw_text_ellipsized(s, NULL, ban.x + 34, ban.y + 10, ban.width - 48u,
                               CAPY_FONT_CAPTION, line, t2->text_primary, 255u);
  }

  /* Main table container */
  {
    int32_t tbl_h = footer_y - list_y - (g_tm_details_open ? 44 : 8);
    if (tbl_h < 40) tbl_h = 40;
    struct gui_rect tbl = {16, list_y, sw - 32u, (uint32_t)tbl_h};
    comp2_fill_rounded_rect(s, NULL, &tbl, 12u, t2->sidebar_bg, 255u);
    comp2_stroke_rounded_rect(s, NULL, &tbl, 12u, 1u, t2->border_subtle, 180u);
    if (app->view == TASK_MANAGER_VIEW_CONTAINERS) {
      comp2_draw_text(s, NULL, tbl.x + 16, tbl.y + 8, CAPY_FONT_CAPTION,
                      "Nome", t2->text_secondary, 255u);
      comp2_draw_text(s, NULL, tbl.x + 230, tbl.y + 8, CAPY_FONT_CAPTION,
                      "Camada", t2->text_secondary, 255u);
      comp2_draw_text(s, NULL, tbl.x + 356, tbl.y + 8, CAPY_FONT_CAPTION,
                      "Estado", t2->text_secondary, 255u);
      comp2_draw_text(s, NULL, tbl.x + 468, tbl.y + 8, CAPY_FONT_CAPTION,
                      "RAM", t2->text_secondary, 255u);
    } else {
      comp2_draw_text(s, NULL, tbl.x + 14, tbl.y + 8, CAPY_FONT_CAPTION,
                      "ID    Estado          Detalhes", t2->text_secondary, 255u);
    }

    int32_t ry = tbl.y + 30;
    if (app->view == TASK_MANAGER_VIEW_CONTAINERS) {
      struct container_iter it;
      struct capy_container_stats c;
      int dyn_rows = 0;
      for (int ok = container_iter_first(&it, &c); ok;
           ok = container_iter_next(&it, &c)) {
        char ram_buf[24], cpu_buf[20];
        dyn_rows++;
        if (row < app->scroll_offset) { row++; continue; }
        if (ry + 30 > tbl.y + tbl_h - 4) break;
        struct gui_rect rr = {tbl.x + 6, ry, tbl.width - 12u, 28u};
        int sel = (row == app->selected);
        int hov = (g_tm_hover_zone == 2 && g_tm_hover_idx == row);
        int prot = (c.tier < CAPY_TIER_APP_CONTAINER);
        uint32_t rbg = c.unresponsive
                           ? t2->warning_bg
                           : (sel ? t2->selection_bg
                                  : tm_hover_bg(t2->card_bg, hov));
        comp2_fill_rounded_rect(s, NULL, &rr, 8u, rbg, 255u);
        if (sel || hov) {
          comp2_stroke_rounded_rect(s, NULL, &rr, 8u, 1u, t2->accent,
                                    sel ? 235u : 150u);
        }
        if (prot) {
          comp2_draw_icon(s, NULL, rr.x + 8, rr.y + 6, 15u, CAPY_ICON_SHIELD,
                          t2->accent, 255u);
        } else if (c.unresponsive) {
          comp2_draw_icon(s, NULL, rr.x + 8, rr.y + 6, 15u, CAPY_ICON_WARNING,
                          t2->warning_fg, 255u);
        }
        comp2_draw_text_ellipsized(s, NULL, rr.x + ((prot || c.unresponsive) ? 28 : 10),
                                   rr.y + 6,
                                   188u, CAPY_FONT_BODY,
                                   c.name[0] ? c.name : "(cont\xc3\xaa" "iner)",
                                   c.unresponsive ? t2->warning_fg : t2->text_primary,
                                   255u);
        comp2_draw_text(s, NULL, rr.x + 224, rr.y + 7, CAPY_FONT_CAPTION,
                        prot ? "Protegido" : container_tier_label(c.tier),
                        t2->text_secondary, 255u);
        comp2_draw_text(s, NULL, rr.x + 350, rr.y + 7, CAPY_FONT_CAPTION,
                        c.unresponsive ? "Sem resposta"
                                       : container_state_label(c.state),
                        c.unresponsive ? t2->warning_fg : t2->accent, 255u);
        task_manager_containers_format_usage(&c, ram_buf, sizeof(ram_buf),
                                             cpu_buf, sizeof(cpu_buf));
        comp2_draw_text(s, NULL, rr.x + 462, rr.y + 7, CAPY_FONT_CAPTION,
                        ram_buf, t2->text_secondary, 255u);
        ry += 32;
        row++;
      }
      if (dyn_rows == 0) {
        static const char *const sys_names[2] = {
            "N\xc3\xba" "cleo CapyOS", "Desktop \xc3\x81" "guas"};
        static const char *const sys_tiers[2] = {"Protegido \xc2\xb7 T0", "Protegido \xc2\xb7 T1"};
        uint64_t reserves[2] = {
            sum.core_reserve_kib / 1024u, sum.desktop_reserve_kib / 1024u};
        for (int k = 0; k < 2 && ry + 30 <= tbl.y + tbl_h - 4; ++k) {
          struct gui_rect rr = {tbl.x + 6, ry, tbl.width - 12u, 28u};
          char rb[20];
          rb[0] = '\0';
          tm_append_u64(rb, sizeof(rb), reserves[k]);
          kbuf_append(rb, sizeof(rb), " MiB");
          comp2_fill_rounded_rect(s, NULL, &rr, 8u, t2->card_bg, 255u);
          comp2_draw_icon(s, NULL, rr.x + 8, rr.y + 6, 15u, CAPY_ICON_SHIELD,
                          t2->accent, 255u);
          comp2_draw_text_ellipsized(s, NULL, rr.x + 28, rr.y + 6, 188u,
                                     CAPY_FONT_BODY, sys_names[k],
                                     t2->text_primary, 255u);
          comp2_draw_text(s, NULL, rr.x + 224, rr.y + 7, CAPY_FONT_CAPTION,
                          sys_tiers[k], t2->text_secondary, 255u);
          comp2_draw_text(s, NULL, rr.x + 350, rr.y + 7, CAPY_FONT_CAPTION,
                          "Ativo", t2->accent, 255u);
          comp2_draw_text(s, NULL, rr.x + 462, rr.y + 7, CAPY_FONT_CAPTION,
                          rb, t2->text_secondary, 255u);
          ry += 32;
        }
      }
    } else if (app->view == TASK_MANAGER_VIEW_PROCESSES) {
      struct process_iter it;
      struct process_stats p;
      for (int ok = process_iter_first(&it, &p); ok;
           ok = process_iter_next(&it, &p)) {
        char idb[16];
        if (p.state == PROC_STATE_ZOMBIE) continue;
        if (row < app->scroll_offset) { row++; continue; }
        if (ry + 30 > tbl.y + tbl_h - 4) break;
        struct gui_rect rr = {tbl.x + 6, ry, tbl.width - 12u, 28u};
        int sel = (row == app->selected);
        comp2_fill_rounded_rect(s, NULL, &rr, 8u,
                                sel ? t2->selection_bg : t2->card_bg, 240u);
        idb[0] = '\0';
        tm_append_u64(idb, sizeof(idb), p.pid);
        comp2_draw_text(s, NULL, rr.x + 10, rr.y + 7, CAPY_FONT_CAPTION, idb,
                        t2->text_secondary, 255u);
        comp2_draw_text(s, NULL, rr.x + 56, rr.y + 7, CAPY_FONT_CAPTION,
                        process_state_label(p.state), t2->accent, 255u);
        comp2_draw_text_ellipsized(s, NULL, rr.x + 148, rr.y + 6,
                                   rr.width - 160u, CAPY_FONT_BODY,
                                   p.name[0] ? p.name : "(proc)",
                                   t2->text_primary, 255u);
        ry += 32;
        row++;
      }
    } else if (app->view == TASK_MANAGER_VIEW_TASKS) {
      struct task_iter it;
      struct task_stats t;
      for (int ok = task_iter_first(&it, &t); ok; ok = task_iter_next(&it, &t)) {
        char idb[16];
        if (t.state == TASK_STATE_ZOMBIE || t.state == TASK_STATE_DEAD) continue;
        if (row < app->scroll_offset) { row++; continue; }
        if (ry + 30 > tbl.y + tbl_h - 4) break;
        struct gui_rect rr = {tbl.x + 6, ry, tbl.width - 12u, 28u};
        int sel = (row == app->selected);
        comp2_fill_rounded_rect(s, NULL, &rr, 8u,
                                sel ? t2->selection_bg : t2->card_bg, 240u);
        idb[0] = '\0';
        tm_append_u64(idb, sizeof(idb), t.pid);
        comp2_draw_text(s, NULL, rr.x + 10, rr.y + 7, CAPY_FONT_CAPTION, idb,
                        t2->text_secondary, 255u);
        comp2_draw_text(s, NULL, rr.x + 56, rr.y + 7, CAPY_FONT_CAPTION,
                        task_state_label(t.state), t2->accent, 255u);
        comp2_draw_text_ellipsized(s, NULL, rr.x + 148, rr.y + 6,
                                   rr.width - 160u, CAPY_FONT_BODY,
                                   t.name[0] ? t.name : "(task)",
                                   t2->text_primary, 255u);
        ry += 32;
        row++;
      }
    } else {
      for (size_t i = 0; i < service_manager_count(); ++i) {
        struct system_service_status sv;
        if (service_manager_get_at(i, &sv) != 0) continue;
        if (row < app->scroll_offset) { row++; continue; }
        if (ry + 30 > tbl.y + tbl_h - 4) break;
        struct gui_rect rr = {tbl.x + 6, ry, tbl.width - 12u, 28u};
        int sel = (row == app->selected);
        comp2_fill_rounded_rect(s, NULL, &rr, 8u,
                                sel ? t2->selection_bg : t2->card_bg, 240u);
        comp2_draw_text(s, NULL, rr.x + 10, rr.y + 7, CAPY_FONT_CAPTION,
                        service_manager_state_label(sv.state), t2->accent,
                        255u);
        comp2_draw_text_ellipsized(s, NULL, rr.x + 116, rr.y + 6,
                                   rr.width - 128u, CAPY_FONT_BODY, sv.name,
                                   t2->text_primary, 255u);
        ry += 32;
        row++;
      }
    }
  }

  /* Optional details strip */
  if (g_tm_details_open && app->selected >= 0 &&
      app->view == TASK_MANAGER_VIEW_CONTAINERS) {
    struct capy_container_stats st;
    if (task_manager_container_for_row(app->selected, &st) == 0) {
      struct gui_rect dr = {16, footer_y - 38, sw - 32u, 30u};
      char db[96];
      kstrcpy(db, sizeof(db), "ID=");
      tm_append_u64(db, sizeof(db), st.id);
      kbuf_append(db, sizeof(db), " · BSP ticks=");
      tm_append_u64(db, sizeof(db), st.cpu_ticks_bsp);
      kbuf_append(db, sizeof(db), " · AP ticks=");
      tm_append_u64(db, sizeof(db), st.cpu_ticks_ap);
      comp2_fill_rounded_rect(s, NULL, &dr, 8u, t2->sidebar_bg, 235u);
      comp2_draw_text(s, NULL, dr.x + 12, dr.y + 8, CAPY_FONT_CAPTION, db,
                      t2->text_secondary, 255u);
    }
  }

  /* Bottom action bar */
  {
    struct gui_rect chip = {16, footer_y + 6, 102u, 30u};
    struct gui_rect ref = {126, footer_y + 6, 92u, 30u};
    struct gui_rect det = {226, footer_y + 6, 86u, 30u};
    int can_kill = (app->selected >= 0 && !tm_selected_protected(app));
    struct gui_rect fk = {(int32_t)sw - 178, footer_y + 6, 162u, 30u};

    comp2_fill_rounded_rect(s, NULL, &chip, 9u, t2->sidebar_bg, 255u);
    comp2_draw_text(s, NULL, chip.x + 10, chip.y + 8, CAPY_FONT_CAPTION,
                    "Ctrl+Alt+Esc", t2->text_secondary, 255u);

    comp2_fill_rounded_rect(s, NULL, &ref, 9u,
                            tm_hover_bg(t2->sidebar_bg,
                                        g_tm_hover_zone == 3 && g_tm_hover_idx == 0),
                            255u);
    comp2_stroke_rounded_rect(s, NULL, &ref, 9u, 1u, t2->border_subtle, 180u);
    comp2_draw_text(s, NULL, ref.x + 14, ref.y + 7, CAPY_FONT_BODY,
                    "Atualizar", t2->text_primary, 255u);

    comp2_fill_rounded_rect(s, NULL, &det, 9u,
                            g_tm_details_open
                                ? t2->selection_bg
                                : tm_hover_bg(t2->sidebar_bg,
                                              g_tm_hover_zone == 3 && g_tm_hover_idx == 1),
                            255u);
    comp2_stroke_rounded_rect(s, NULL, &det, 9u, 1u, t2->border_subtle, 180u);
    comp2_draw_text(s, NULL, det.x + 14, det.y + 7, CAPY_FONT_BODY,
                    "Detalhes", t2->text_primary, 255u);

    comp2_fill_rounded_rect(s, NULL, &fk, 10u,
                            can_kill
                                ? tm_hover_bg(t2->danger_bg,
                                              g_tm_hover_zone == 3 && g_tm_hover_idx == 2)
                                : t2->sidebar_bg,
                            255u);
    comp2_draw_text(s, NULL, fk.x + 10, fk.y + 7, CAPY_FONT_BODY,
                    "For\xc3\xa7" "ar encerramento",
                    can_kill ? t2->danger_fg : t2->text_secondary, 255u);
  }
  return 0;
}

int task_manager_aguas_handle_mouse(struct task_manager_app *app, int32_t x,
                                    int32_t y) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  uint32_t sw, sh;
  int32_t footer_y;
  if (!app || !app->window || t2->shell_mode != CAPY_SHELL_AGUAS ||
      app->window->surface.width < 360u) {
    return -1;
  }
  sw = app->window->surface.width;
  sh = app->window->surface.height;
  footer_y = (int32_t)sh - 48;

  if (y >= 12 && y < 46 && x >= 16 && x < (int32_t)sw - 16) {
    uint32_t tab_w = (sw - 40u) / 4u;
    int idx = (int)((uint32_t)(x - 16) / (tab_w ? tab_w : 1u));
    if (idx < 0) idx = 0;
    if (idx > 3) idx = 3;
    task_manager_set_view(app, k_tab_views[idx]);
    compositor_invalidate(app->window->id);
    return 0;
  }

  if (y >= footer_y) {
    if (x >= 126 && x < 218) {
      task_manager_refresh(app);
      return 0;
    }
    if (x >= 226 && x < 312) {
      g_tm_details_open = !g_tm_details_open;
      compositor_invalidate(app->window->id);
      return 0;
    }
    if (x >= (int32_t)sw - 178 && x < (int32_t)sw - 16 &&
        app->selected >= 0 && !tm_selected_protected(app)) {
      task_manager_kill_selected(app);
      compositor_invalidate(app->window->id);
      return 0;
    }
    return 0;
  }

  if (y >= 134 && y < footer_y - 8) {
    int row = app->scroll_offset + (y - 134) / 32;
    if (row >= 0) {
      app->selected = row;
      compositor_invalidate(app->window->id);
    }
  }
  return 0;
}

void task_manager_aguas_handle_hover(struct task_manager_app *app, int32_t x,
                                     int32_t y) {
  int next_zone = 0;
  int next_idx = -1;
  uint32_t sw, sh;
  int32_t footer_y;
  if (!app || !app->window || comp2_theme()->shell_mode != CAPY_SHELL_AGUAS ||
      app->window->surface.width < 360u) {
    return;
  }
  sw = app->window->surface.width;
  sh = app->window->surface.height;
  footer_y = (int32_t)sh - 48;
  if (y >= 12 && y < 46 && x >= 16 && x < (int32_t)sw - 16) {
    uint32_t tab_w = (sw - 40u) / 4u;
    int idx = (int)((uint32_t)(x - 16) / (tab_w ? tab_w : 1u));
    if (idx >= 0 && idx < 4) { next_zone = 1; next_idx = idx; }
  } else if (y >= footer_y) {
    if (x >= 126 && x < 218) { next_zone = 3; next_idx = 0; }
    else if (x >= 226 && x < 312) { next_zone = 3; next_idx = 1; }
    else if (x >= (int32_t)sw - 178 && x < (int32_t)sw - 16) {
      next_zone = 3;
      next_idx = 2;
    }
  } else if (y >= 134 && y < footer_y - 8) {
    next_zone = 2;
    next_idx = app->scroll_offset + (y - 134) / 32;
  }
  if (next_zone != g_tm_hover_zone || next_idx != g_tm_hover_idx) {
    g_tm_hover_zone = next_zone;
    g_tm_hover_idx = next_idx;
    compositor_invalidate(app->window->id);
  }
}
