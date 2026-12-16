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

struct tm_footer_geom {
  struct gui_rect chip;
  struct gui_rect refresh;
  struct gui_rect details;
  struct gui_rect force_kill;
};

static int g_tm_details_open = 0;
static int g_tm_hover_zone = 0; /* 0=none, 1=tab, 2=row, 3=footer */
static int g_tm_hover_idx = -1;

static int tm_pt_in(const struct gui_rect *r, int32_t x, int32_t y) {
  return x >= r->x && x < r->x + (int32_t)r->width &&
         y >= r->y && y < r->y + (int32_t)r->height;
}

static uint32_t tm_hover_bg(uint32_t base, int hovered) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  if (!hovered) return base;
  return comp2_adjust_brightness(base, t2->dark_mode ? 118u : 104u);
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

static const uint16_t k_tab_icons[4] = {
    CAPY_ICON_PACKAGE, CAPY_ICON_CPU, CAPY_ICON_LIST, CAPY_ICON_SETTINGS};

static void tm_footer_layout(uint32_t sw, int32_t footer_y,
                             struct tm_footer_geom *fl) {
  int32_t y = footer_y + 7;
  uint32_t fk_w = sw >= 560u ? 174u : 148u;
  fl->chip = (struct gui_rect){14, y, 98u, 30u};
  fl->refresh = (struct gui_rect){120, y, 96u, 30u};
  fl->details = (struct gui_rect){224, y, 94u, 30u};
  fl->force_kill = (struct gui_rect){(int32_t)sw - (int32_t)fk_w - 14, y,
                                     fk_w, 30u};
}

static int tm_selected_protected(const struct task_manager_app *app) {
  struct capy_container_stats st;
  if (!app || app->selected < 0) return 0;
  if (app->view != TASK_MANAGER_VIEW_CONTAINERS) return 0;
  if (task_manager_container_for_row(app->selected, &st) != 0) return 0;
  return st.tier < CAPY_TIER_APP_CONTAINER ? 1 : 0;
}

static void tm_draw_refresh_icon(struct gui_surface *s, int32_t cx, int32_t cy,
                                 uint32_t col) {
  comp2_draw_line_aa(s, NULL, cx - 5, cy, cx - 2, cy - 4, col, 255u);
  comp2_draw_line_aa(s, NULL, cx - 2, cy - 4, cx + 4, cy - 3, col, 255u);
  comp2_draw_line_aa(s, NULL, cx + 4, cy - 3, cx + 5, cy - 6, col, 255u);
  comp2_draw_line_aa(s, NULL, cx + 5, cy, cx + 2, cy + 4, col, 255u);
  comp2_draw_line_aa(s, NULL, cx + 2, cy + 4, cx - 4, cy + 3, col, 255u);
}

static void tm_draw_stop_icon(struct gui_surface *s, int32_t x, int32_t y,
                              uint32_t col) {
  struct gui_rect box = {x, y, 14u, 14u};
  struct gui_rect dot = {x + 4, y + 4, 6u, 6u};
  comp2_stroke_rounded_rect(s, NULL, &box, 4u, 1u, col, 240u);
  comp2_fill_rounded_rect(s, NULL, &dot, 2u, col, 240u);
}

/* Status badge pill: kind 0=ready/active, 1=stopped/idle, 2=warning */
static void tm_draw_status_pill(struct gui_surface *s, int32_t x, int32_t y,
                                const char *text, int kind) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  uint32_t tw = comp2_measure_text(CAPY_FONT_CAPTION, text);
  uint32_t pw = tw + 18u;
  uint32_t bg, fg;
  if (pw < 56u) pw = 56u;
  if (pw > 112u) pw = 112u;
  if (kind == 2) {
    bg = t2->warning_bg;
    fg = t2->warning_fg;
  } else if (kind == 0) {
    bg = t2->dark_mode ? 0x00174B3Eu : 0x00A8E4CEu;
    fg = t2->dark_mode ? 0x007DF2CBu : 0x00075E49u;
  } else {
    bg = t2->dark_mode ? 0x002A3947u : 0x00D0DCE0u;
    fg = t2->dark_mode ? 0x00B2C5CEu : 0x00485E64u;
  }
  struct gui_rect pill = {x, y, pw, 20u};
  int32_t tx = x + ((int32_t)pw - (int32_t)tw) / 2;
  if (tx < x + 6) tx = x + 6;
  comp2_fill_rounded_rect(s, NULL, &pill, 10u, bg, 255u);
  comp2_draw_text_ellipsized(s, NULL, tx, y + 3, pw - 10u, CAPY_FONT_CAPTION,
                             text, fg, 255u);
}

static int tm_service_status_kind(uint8_t state) {
  if (state == SYSTEM_SERVICE_STATE_READY ||
      state == SYSTEM_SERVICE_STATE_STARTING) {
    return 0;
  }
  if (state == SYSTEM_SERVICE_STATE_DEGRADED ||
      state == SYSTEM_SERVICE_STATE_BLOCKED) {
    return 2;
  }
  return 1;
}

int task_manager_aguas_paint(struct task_manager_app *app) {
  struct gui_surface *s;
  const struct gui_theme_v2 *t2 = comp2_theme();
  struct capy_system_qos_summary sum;
  uint32_t sw, sh;
  int32_t list_y = 96;
  int32_t footer_y;
  int row = 0;
  uint32_t tray_bg, row_bg, rim_col, act_fg;

  if (!app || !app->window || t2->shell_mode != CAPY_SHELL_AGUAS ||
      app->window->surface.width < 360u) {
    return -1;
  }
  app->window->glass_style = CAPY_GLASS_LIGHT;
  app->window->bg_color = t2->dark_mode ? t2->panel_bg : 0x00EBF4F3u;
  s = &app->window->surface;
  sw = s->width;
  sh = s->height;
  footer_y = (int32_t)sh - 46;

  tray_bg = t2->dark_mode ? 0x00162333u : 0x00DCEAE8u;
  row_bg = t2->dark_mode ? 0x001F2F42u : 0x00F3F9F9u;
  rim_col = t2->dark_mode ? 0x00364D64u : 0x00FFFFFFu;
  act_fg = t2->dark_mode ? 0x0064F7D9u : 0x000A7B68u;

  {
    struct gui_rect bg = {0, 0, sw, sh};
    comp2_fill_rect_alpha(s, NULL, &bg, app->window->bg_color, 255u);
  }

  /* Top 4 tabs with 14px icons & elevated frosted-white active pill */
  {
    struct gui_rect seg = {14, 12, sw - 28u, 36u};
    uint32_t tab_w = (seg.width - 8u) / 4u;
    comp2_fill_rounded_rect(s, NULL, &seg, 12u, tray_bg, 200u);
    comp2_stroke_rounded_rect(s, NULL, &seg, 12u, 1u, rim_col, 175u);
    for (int i = 0; i < 4; ++i) {
      int active = (app->view == k_tab_views[i]);
      int hov = (g_tm_hover_zone == 1 && g_tm_hover_idx == i);
      struct gui_rect tr = {seg.x + 4 + i * (int32_t)tab_w, seg.y + 4,
                            tab_w - 2u, 28u};
      uint32_t tw = comp2_measure_text(CAPY_FONT_CAPTION, k_tab_titles[i]);
      int32_t content_w = 14 + 6 + (int32_t)tw;
      int32_t cx = tr.x + ((int32_t)tr.width - content_w) / 2;
      uint32_t fg = active ? act_fg : t2->text_primary;
      if (cx < tr.x + 6) cx = tr.x + 6;
      if (active) {
        comp2_fill_rounded_rect(s, NULL, &tr, 10u,
                                t2->dark_mode ? 0x0024364Au : 0x00FFFFFFu, 252u);
        comp2_stroke_rounded_rect(s, NULL, &tr, 10u, 1u,
                                  t2->dark_mode ? 0x003D5870u : 0x00CBE0DCu, 210u);
      } else if (hov) {
        comp2_fill_rounded_rect(s, NULL, &tr, 10u, row_bg, 165u);
      }
      comp2_draw_icon(s, NULL, cx, tr.y + 7, 14u, k_tab_icons[i],
                      active ? act_fg : t2->text_secondary, 255u);
      comp2_draw_text_ellipsized(s, NULL, cx + 20, tr.y + 6,
                                 tr.width > 26u ? tr.width - 26u : 20u,
                                 CAPY_FONT_CAPTION, k_tab_titles[i], fg, 255u);
    }
  }

  /* Reserved-memory pill banner */
  container_system_summary_get(&sum);
  {
    struct gui_rect ban = {14, 56, sw - 28u, 32u};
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

    comp2_fill_rounded_rect(s, NULL, &ban, 16u,
                            t2->dark_mode ? 0x001A383Au : 0x00C6ECE0u, 238u);
    comp2_stroke_rounded_rect(s, NULL, &ban, 16u, 1u,
                              t2->dark_mode ? 0x002B5B58u : 0x009AD2BFu, 210u);
    comp2_draw_icon(s, NULL, ban.x + 12, ban.y + 8, 15u, CAPY_ICON_SHIELD,
                    act_fg, 255u);
    comp2_draw_text_ellipsized(s, NULL, ban.x + 33, ban.y + 8, ban.width - 44u,
                               CAPY_FONT_CAPTION, line,
                               t2->dark_mode ? 0x00E4FAF5u : 0x000F3834u, 255u);
  }

  /* Main table card */
  {
    int32_t tbl_h = footer_y - list_y - (g_tm_details_open ? 42 : 6);
    if (tbl_h < 44) tbl_h = 44;
    struct gui_rect tbl = {14, list_y, sw - 28u, (uint32_t)tbl_h};
    comp2_fill_rounded_rect(s, NULL, &tbl, 14u,
                            t2->dark_mode ? 0x00162333u : 0x00E4F0EEu, 215u);
    comp2_stroke_rounded_rect(s, NULL, &tbl, 14u, 1u, rim_col, 190u);
    if (app->view == TASK_MANAGER_VIEW_CONTAINERS) {
      comp2_draw_text(s, NULL, tbl.x + 16, tbl.y + 9, CAPY_FONT_CAPTION,
                      "Nome", t2->text_secondary, 255u);
      comp2_draw_text(s, NULL, tbl.x + 210, tbl.y + 9, CAPY_FONT_CAPTION,
                      "Camada", t2->text_secondary, 255u);
      comp2_draw_text(s, NULL, tbl.x + 332, tbl.y + 9, CAPY_FONT_CAPTION,
                      "Estado", t2->text_secondary, 255u);
      comp2_draw_text(s, NULL, tbl.x + 462, tbl.y + 9, CAPY_FONT_CAPTION,
                      "RAM", t2->text_secondary, 255u);
    } else {
      comp2_draw_text(s, NULL, tbl.x + 16, tbl.y + 9, CAPY_FONT_CAPTION,
                      "ID", t2->text_secondary, 255u);
      comp2_draw_text(s, NULL, tbl.x + 52, tbl.y + 9, CAPY_FONT_CAPTION,
                      "Estado", t2->text_secondary, 255u);
      comp2_draw_text(s, NULL, tbl.x + 148, tbl.y + 9, CAPY_FONT_CAPTION,
                      "Detalhes", t2->text_secondary, 255u);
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
        if (ry + 32 > tbl.y + tbl_h - 4) break;
        struct gui_rect rr = {tbl.x + 8, ry, tbl.width - 16u, 30u};
        int sel = (row == app->selected);
        int hov = (g_tm_hover_zone == 2 && g_tm_hover_idx == row);
        int prot = (c.tier < CAPY_TIER_APP_CONTAINER);
        uint32_t rbg = c.unresponsive
                           ? t2->warning_bg
                           : (sel ? (t2->dark_mode ? 0x001B4540u : 0x00CBEFE0u)
                                  : tm_hover_bg(row_bg, hov));
        comp2_fill_rounded_rect(s, NULL, &rr, 10u, rbg, 245u);
        if (sel || hov) {
          comp2_stroke_rounded_rect(s, NULL, &rr, 10u, 1u,
                                    sel ? act_fg : rim_col, sel ? 230u : 175u);
        }
        if (prot) {
          comp2_draw_icon(s, NULL, rr.x + 8, rr.y + 7, 15u, CAPY_ICON_SHIELD,
                          act_fg, 255u);
        } else if (c.unresponsive) {
          comp2_draw_icon(s, NULL, rr.x + 8, rr.y + 7, 15u, CAPY_ICON_WARNING,
                          t2->warning_fg, 255u);
        }
        comp2_draw_text_ellipsized(s, NULL,
                                   rr.x + ((prot || c.unresponsive) ? 28 : 10),
                                   rr.y + 7, 170u, CAPY_FONT_BODY,
                                   c.name[0] ? c.name : "(cont\xc3\xaa" "iner)",
                                   c.unresponsive ? t2->warning_fg
                                                  : t2->text_primary,
                                   255u);
        comp2_draw_text(s, NULL, rr.x + 202, rr.y + 8, CAPY_FONT_CAPTION,
                        prot ? "Protegido" : container_tier_label(c.tier),
                        t2->text_secondary, 255u);
        tm_draw_status_pill(
            s, rr.x + 322, rr.y + 5,
            c.unresponsive ? "Sem resposta" : container_state_label(c.state),
            (c.unresponsive || c.state == CONTAINER_STATE_UNRESPONSIVE ||
             c.state == CONTAINER_STATE_THROTTLED)
                ? 2
                : (c.state == CONTAINER_STATE_ACTIVE ? 0 : 1));
        task_manager_containers_format_usage(&c, ram_buf, sizeof(ram_buf),
                                             cpu_buf, sizeof(cpu_buf));
        comp2_draw_text(s, NULL, rr.x + 454, rr.y + 8, CAPY_FONT_CAPTION,
                        ram_buf, t2->text_secondary, 255u);
        ry += 34;
        row++;
      }
      if (dyn_rows == 0) {
        static const char *const sys_names[2] = {
            "N\xc3\xba" "cleo CapyOS", "Desktop \xc3\x81" "guas"};
        static const char *const sys_tiers[2] = {
            "Protegido \xc2\xb7 T0", "Protegido \xc2\xb7 T1"};
        uint64_t reserves[2] = {
            sum.core_reserve_kib / 1024u, sum.desktop_reserve_kib / 1024u};
        for (int k = 0; k < 2 && ry + 32 <= tbl.y + tbl_h - 4; ++k) {
          struct gui_rect rr = {tbl.x + 8, ry, tbl.width - 16u, 30u};
          char rb[20];
          rb[0] = '\0';
          tm_append_u64(rb, sizeof(rb), reserves[k]);
          kbuf_append(rb, sizeof(rb), " MiB");
          comp2_fill_rounded_rect(s, NULL, &rr, 10u, row_bg, 245u);
          comp2_draw_icon(s, NULL, rr.x + 8, rr.y + 7, 15u, CAPY_ICON_SHIELD,
                          act_fg, 255u);
          comp2_draw_text_ellipsized(s, NULL, rr.x + 28, rr.y + 7, 170u,
                                     CAPY_FONT_BODY, sys_names[k],
                                     t2->text_primary, 255u);
          comp2_draw_text(s, NULL, rr.x + 202, rr.y + 8, CAPY_FONT_CAPTION,
                          sys_tiers[k], t2->text_secondary, 255u);
          tm_draw_status_pill(s, rr.x + 322, rr.y + 5, "Ativo", 0);
          comp2_draw_text(s, NULL, rr.x + 454, rr.y + 8, CAPY_FONT_CAPTION,
                          rb, t2->text_secondary, 255u);
          ry += 34;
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
        if (ry + 32 > tbl.y + tbl_h - 4) break;
        struct gui_rect rr = {tbl.x + 8, ry, tbl.width - 16u, 30u};
        int sel = (row == app->selected);
        int hov = (g_tm_hover_zone == 2 && g_tm_hover_idx == row);
        comp2_fill_rounded_rect(
            s, NULL, &rr, 10u,
            sel ? (t2->dark_mode ? 0x001B4540u : 0x00CBEFE0u)
                : tm_hover_bg(row_bg, hov),
            245u);
        if (sel || hov) {
          comp2_stroke_rounded_rect(s, NULL, &rr, 10u, 1u,
                                    sel ? act_fg : rim_col, 200u);
        }
        idb[0] = '\0';
        tm_append_u64(idb, sizeof(idb), p.pid);
        comp2_draw_text(s, NULL, rr.x + 10, rr.y + 8, CAPY_FONT_CAPTION, idb,
                        t2->text_secondary, 255u);
        tm_draw_status_pill(s, rr.x + 44, rr.y + 5,
                            process_state_label(p.state),
                            p.state == PROC_STATE_RUNNING ? 0 : 1);
        comp2_draw_text_ellipsized(s, NULL, rr.x + 140, rr.y + 7,
                                   rr.width - 152u, CAPY_FONT_BODY,
                                   p.name[0] ? p.name : "(proc)",
                                   t2->text_primary, 255u);
        ry += 34;
        row++;
      }
    } else if (app->view == TASK_MANAGER_VIEW_TASKS) {
      struct task_iter it;
      struct task_stats t;
      for (int ok = task_iter_first(&it, &t); ok; ok = task_iter_next(&it, &t)) {
        char idb[16];
        if (t.state == TASK_STATE_ZOMBIE || t.state == TASK_STATE_DEAD) continue;
        if (row < app->scroll_offset) { row++; continue; }
        if (ry + 32 > tbl.y + tbl_h - 4) break;
        struct gui_rect rr = {tbl.x + 8, ry, tbl.width - 16u, 30u};
        int sel = (row == app->selected);
        int hov = (g_tm_hover_zone == 2 && g_tm_hover_idx == row);
        comp2_fill_rounded_rect(
            s, NULL, &rr, 10u,
            sel ? (t2->dark_mode ? 0x001B4540u : 0x00CBEFE0u)
                : tm_hover_bg(row_bg, hov),
            245u);
        if (sel || hov) {
          comp2_stroke_rounded_rect(s, NULL, &rr, 10u, 1u,
                                    sel ? act_fg : rim_col, 200u);
        }
        idb[0] = '\0';
        tm_append_u64(idb, sizeof(idb), t.pid);
        comp2_draw_text(s, NULL, rr.x + 10, rr.y + 8, CAPY_FONT_CAPTION, idb,
                        t2->text_secondary, 255u);
        tm_draw_status_pill(
            s, rr.x + 44, rr.y + 5, task_state_label(t.state),
            (t.state == TASK_STATE_RUNNING || t.state == TASK_STATE_READY) ? 0
                                                                           : 1);
        comp2_draw_text_ellipsized(s, NULL, rr.x + 140, rr.y + 7,
                                   rr.width - 152u, CAPY_FONT_BODY,
                                   t.name[0] ? t.name : "(task)",
                                   t2->text_primary, 255u);
        ry += 34;
        row++;
      }
    } else {
      for (size_t i = 0; i < service_manager_count(); ++i) {
        struct system_service_status sv;
        char idb[12];
        if (service_manager_get_at(i, &sv) != 0) continue;
        if (row < app->scroll_offset) { row++; continue; }
        if (ry + 32 > tbl.y + tbl_h - 4) break;
        struct gui_rect rr = {tbl.x + 8, ry, tbl.width - 16u, 30u};
        int sel = (row == app->selected);
        int hov = (g_tm_hover_zone == 2 && g_tm_hover_idx == row);
        comp2_fill_rounded_rect(
            s, NULL, &rr, 10u,
            sel ? (t2->dark_mode ? 0x001B4540u : 0x00CBEFE0u)
                : tm_hover_bg(row_bg, hov),
            245u);
        if (sel || hov) {
          comp2_stroke_rounded_rect(s, NULL, &rr, 10u, 1u,
                                    sel ? act_fg : rim_col, 200u);
        }
        idb[0] = '\0';
        tm_append_u64(idb, sizeof(idb), sv.id);
        comp2_draw_text(s, NULL, rr.x + 10, rr.y + 8, CAPY_FONT_CAPTION, idb,
                        t2->text_secondary, 255u);
        tm_draw_status_pill(s, rr.x + 44, rr.y + 5,
                            service_manager_state_label(sv.state),
                            tm_service_status_kind(sv.state));
        comp2_draw_text_ellipsized(s, NULL, rr.x + 140, rr.y + 7,
                                   rr.width - 152u, CAPY_FONT_BODY, sv.name,
                                   t2->text_primary, 255u);
        ry += 34;
        row++;
      }
    }
  }

  /* Optional details strip (Containers + Services) */
  if (g_tm_details_open && app->selected >= 0) {
    char db[112];
    db[0] = '\0';
    if (app->view == TASK_MANAGER_VIEW_CONTAINERS) {
      struct capy_container_stats st;
      if (task_manager_container_for_row(app->selected, &st) == 0) {
        kstrcpy(db, sizeof(db), "ID=");
        tm_append_u64(db, sizeof(db), st.id);
        kbuf_append(db, sizeof(db), " \xc2\xb7 BSP ticks=");
        tm_append_u64(db, sizeof(db), st.cpu_ticks_bsp);
        kbuf_append(db, sizeof(db), " \xc2\xb7 AP ticks=");
        tm_append_u64(db, sizeof(db), st.cpu_ticks_ap);
      }
    } else if (app->view == TASK_MANAGER_VIEW_SERVICES) {
      struct system_service_status sv;
      if (service_manager_get_at((size_t)app->selected, &sv) == 0) {
        kstrcpy(db, sizeof(db), sv.name);
        kbuf_append(db, sizeof(db), " \xc2\xb7 ");
        kbuf_append(db, sizeof(db),
                    sv.summary[0] ? sv.summary
                                  : service_manager_startup_label(sv.startup));
      }
    }
    if (db[0]) {
      struct gui_rect dr = {14, footer_y - 34, sw - 28u, 28u};
      comp2_fill_rounded_rect(s, NULL, &dr, 9u, row_bg, 235u);
      comp2_stroke_rounded_rect(s, NULL, &dr, 9u, 1u, rim_col, 185u);
      comp2_draw_text_ellipsized(s, NULL, dr.x + 12, dr.y + 7, dr.width - 24u,
                                 CAPY_FONT_CAPTION, db, t2->text_secondary,
                                 255u);
    }
  }

  /* Bottom action bar with crisp icons */
  {
    struct tm_footer_geom fl;
    int can_kill = (app->selected >= 0 && !tm_selected_protected(app));
    uint32_t fk_bg, fk_fg, fk_rim;
    tm_footer_layout(sw, footer_y, &fl);

    comp2_fill_rounded_rect(s, NULL, &fl.chip, 10u, row_bg, 235u);
    comp2_stroke_rounded_rect(s, NULL, &fl.chip, 10u, 1u, rim_col, 195u);
    comp2_draw_text(s, NULL, fl.chip.x + 11, fl.chip.y + 8, CAPY_FONT_CAPTION,
                    "Ctrl+Alt+Esc", t2->text_secondary, 255u);

    comp2_fill_rounded_rect(
        s, NULL, &fl.refresh, 10u,
        tm_hover_bg(row_bg, g_tm_hover_zone == 3 && g_tm_hover_idx == 0), 245u);
    comp2_stroke_rounded_rect(
        s, NULL, &fl.refresh, 10u, 1u,
        (g_tm_hover_zone == 3 && g_tm_hover_idx == 0) ? act_fg : rim_col, 200u);
    tm_draw_refresh_icon(s, fl.refresh.x + 15, fl.refresh.y + 15,
                         t2->text_primary);
    comp2_draw_text(s, NULL, fl.refresh.x + 28, fl.refresh.y + 7,
                    CAPY_FONT_CAPTION, "Atualizar", t2->text_primary, 255u);

    comp2_fill_rounded_rect(
        s, NULL, &fl.details, 10u,
        g_tm_details_open
            ? (t2->dark_mode ? 0x001B4540u : 0x00CBEFE0u)
            : tm_hover_bg(row_bg, g_tm_hover_zone == 3 && g_tm_hover_idx == 1),
        245u);
    comp2_stroke_rounded_rect(
        s, NULL, &fl.details, 10u, 1u,
        (g_tm_details_open || (g_tm_hover_zone == 3 && g_tm_hover_idx == 1))
            ? act_fg
            : rim_col,
        200u);
    comp2_draw_icon(s, NULL, fl.details.x + 10, fl.details.y + 8, 14u,
                    CAPY_ICON_INFO,
                    g_tm_details_open ? act_fg : t2->text_primary, 255u);
    comp2_draw_text(s, NULL, fl.details.x + 28, fl.details.y + 7,
                    CAPY_FONT_CAPTION, "Detalhes", t2->text_primary, 255u);

    fk_bg = can_kill
                ? tm_hover_bg(t2->danger_bg,
                              g_tm_hover_zone == 3 && g_tm_hover_idx == 2)
                : row_bg;
    fk_fg = can_kill ? t2->danger_fg : act_fg;
    fk_rim = can_kill ? t2->danger_bg
                      : (t2->dark_mode ? 0x002B5B58u : 0x009AD2BFu);
    comp2_fill_rounded_rect(s, NULL, &fl.force_kill, 10u, fk_bg,
                            can_kill ? 255u : 235u);
    comp2_stroke_rounded_rect(s, NULL, &fl.force_kill, 10u, 1u, fk_rim, 200u);
    tm_draw_stop_icon(s, fl.force_kill.x + 10, fl.force_kill.y + 8, fk_fg);
    comp2_draw_text_ellipsized(s, NULL, fl.force_kill.x + 30, fl.force_kill.y + 7,
                               fl.force_kill.width - 36u, CAPY_FONT_CAPTION,
                               "For\xc3\xa7" "ar encerramento", fk_fg, 255u);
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
  footer_y = (int32_t)sh - 46;

  if (y >= 12 && y < 48 && x >= 14 && x < (int32_t)sw - 14) {
    uint32_t tab_w = (sw - 36u) / 4u;
    int idx = (int)((uint32_t)(x - 14) / (tab_w ? tab_w : 1u));
    if (idx < 0) idx = 0;
    if (idx > 3) idx = 3;
    task_manager_set_view(app, k_tab_views[idx]);
    compositor_invalidate(app->window->id);
    return 0;
  }

  if (y >= footer_y) {
    struct tm_footer_geom fl;
    tm_footer_layout(sw, footer_y, &fl);
    if (tm_pt_in(&fl.refresh, x, y)) {
      task_manager_refresh(app);
      return 0;
    }
    if (tm_pt_in(&fl.details, x, y)) {
      g_tm_details_open = !g_tm_details_open;
      compositor_invalidate(app->window->id);
      return 0;
    }
    if (tm_pt_in(&fl.force_kill, x, y) && app->selected >= 0 &&
        !tm_selected_protected(app)) {
      task_manager_kill_selected(app);
      compositor_invalidate(app->window->id);
      return 0;
    }
    return 0;
  }

  if (y >= 126 && y < footer_y - 6) {
    int row = app->scroll_offset + (y - 126) / 34;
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
  footer_y = (int32_t)sh - 46;
  if (y >= 12 && y < 48 && x >= 14 && x < (int32_t)sw - 14) {
    uint32_t tab_w = (sw - 36u) / 4u;
    int idx = (int)((uint32_t)(x - 14) / (tab_w ? tab_w : 1u));
    if (idx >= 0 && idx < 4) { next_zone = 1; next_idx = idx; }
  } else if (y >= footer_y) {
    struct tm_footer_geom fl;
    tm_footer_layout(sw, footer_y, &fl);
    if (tm_pt_in(&fl.refresh, x, y)) { next_zone = 3; next_idx = 0; }
    else if (tm_pt_in(&fl.details, x, y)) { next_zone = 3; next_idx = 1; }
    else if (tm_pt_in(&fl.force_kill, x, y)) { next_zone = 3; next_idx = 2; }
  } else if (y >= 126 && y < footer_y - 6) {
    next_zone = 2;
    next_idx = app->scroll_offset + (y - 126) / 34;
  }
  if (next_zone != g_tm_hover_zone || next_idx != g_tm_hover_idx) {
    g_tm_hover_zone = next_zone;
    g_tm_hover_idx = next_idx;
    compositor_invalidate(app->window->id);
  }
}
