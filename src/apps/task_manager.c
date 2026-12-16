#include "apps/task_manager.h"
#include "task_manager_containers.h"
#include "drivers/timer/pit.h"
#include "gui/compositor.h"
#include "gui/compositor_assets_ids.h"
#include "gui/compositor_v2.h"
#include "gui/font.h"
#include "kernel/container.h"
#include "kernel/process.h"
#include "kernel/process_iter.h"
#include "kernel/task.h"
#include "kernel/task_iter.h"
#include "services/service_manager.h"
#include "lang/app_language.h"
#include "lang/localization.h"
#include "util/kstring.h"
#include "memory/kmem.h"
#include <stddef.h>
#include <stdint.h>

#define TASK_MANAGER_TAB_COUNT 4
#define TASK_MANAGER_TAB_HEIGHT 22

/* Cursor-only updates can run much faster than the display. Measure the
 * periodic refresh in 100 Hz timer ticks, independently of pointer motion. */
#define TASK_MANAGER_AUTO_REFRESH_TICKS 50u

static struct task_manager_app g_tm;
static int g_tm_open = 0;

#if defined(CAPYOS_HAVE_CAPYUI_WIDGET)
int task_manager_render_display_list(struct task_manager_app *app);
void task_manager_display_list_reset(void);
#endif
int task_manager_aguas_paint(struct task_manager_app *app);
int task_manager_aguas_handle_mouse(struct task_manager_app *app, int32_t x,
                                    int32_t y);
void task_manager_aguas_handle_hover(struct task_manager_app *app, int32_t x,
                                     int32_t y);

static void itoa_simple(int v, char *buf, int buflen) {
  int p = 0;
  if (v < 0) { buf[p++] = '-'; v = -v; }
  if (v == 0) { buf[p++] = '0'; buf[p] = '\0'; return; }
  char tmp[12]; int tp = 0;
  while (v > 0 && tp < 11) { tmp[tp++] = '0' + (v % 10); v /= 10; }
  for (int i = tp - 1; i >= 0 && p < buflen - 1; i--) buf[p++] = tmp[i];
  buf[p] = '\0';
}

static int task_manager_count_tasks(void) {
  struct task_iter it;
  struct task_stats s;
  int n = 0;
  for (int ok = task_iter_first(&it, &s); ok; ok = task_iter_next(&it, &s)) {
    if (s.state != TASK_STATE_ZOMBIE && s.state != TASK_STATE_DEAD) n++;
  }
  return n;
}

static int task_manager_count_processes(void) {
  struct process_iter it;
  struct process_stats s;
  int n = 0;
  for (int ok = process_iter_first(&it, &s); ok;
       ok = process_iter_next(&it, &s)) {
    if (s.state != PROC_STATE_ZOMBIE) n++;
  }
  return n;
}

/* Etapa 6 / Slice 6.6 apps-basic-roundtrip — Task Manager headless smoke (no
 * GUI/compositor). Exercises the Task Manager's primary data-gathering path:
 * the same `task_iter` / `process_iter` enumeration that backs the TASKS and
 * PROCESSES views, with no window. At the pre-login apps-roundtrip smoke point
 * the preemptive run queue is empty (task_current()==NULL, 0 live
 * tasks/processes -- the kernel boots linearly, the demo that would spawn tasks
 * is a no-op unless CAPYOS_PREEMPTIVE_DEMO; see arch/x86_64/preemptive_boot.c).
 * So the roundtrip criterion is that the enumeration RUNS and TERMINATES with
 * sane, stable counts -- NOT that any task happens to exist (requiring >= 1
 * would wrongly fail the gate at boot). Returns 0 on success. Pure: no window,
 * no widgets. */
int task_manager_smoke_roundtrip(void) {
  int tasks = task_manager_count_tasks();
  int procs = task_manager_count_processes();
  if (tasks < 0 || procs < 0) return 1;              /* sane non-negative tallies */
  if (task_manager_count_tasks() != tasks) return 2; /* enumeration is stable */
  if (task_manager_count_processes() != procs) return 3;
  return 0;
}

static uint64_t task_manager_hash_mix(uint64_t h, uint64_t v) {
  h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
  return h;
}

static uint64_t task_manager_hash_text(uint64_t h, const char *text) {
  if (!text) return task_manager_hash_mix(h, 0u);
  while (*text) {
    h = task_manager_hash_mix(h, (uint8_t)*text);
    text++;
  }
  return task_manager_hash_mix(h, 0xFFu);
}

static uint64_t task_manager_snapshot_for(enum task_manager_view view) {
  uint64_t h = task_manager_hash_mix(0xCBF29CE484222325ull, (uint64_t)view);
  if (view == TASK_MANAGER_VIEW_TASKS) {
    struct task_iter it;
    struct task_stats t;
    for (int ok = task_iter_first(&it, &t); ok; ok = task_iter_next(&it, &t)) {
      if (t.state == TASK_STATE_ZOMBIE || t.state == TASK_STATE_DEAD) continue;
      h = task_manager_hash_mix(h, t.pid);
      h = task_manager_hash_mix(h, t.ppid);
      h = task_manager_hash_mix(h, (uint64_t)t.state);
      h = task_manager_hash_mix(h, (uint64_t)t.priority);
      h = task_manager_hash_text(h, t.name);
    }
    return h;
  }
  if (view == TASK_MANAGER_VIEW_PROCESSES) {
    struct process_iter it;
    struct process_stats p;
    for (int ok = process_iter_first(&it, &p); ok;
         ok = process_iter_next(&it, &p)) {
      if (p.state == PROC_STATE_ZOMBIE) continue;
      h = task_manager_hash_mix(h, p.pid);
      h = task_manager_hash_mix(h, p.ppid);
      h = task_manager_hash_mix(h, (uint64_t)p.state);
      h = task_manager_hash_mix(h, p.uid);
      h = task_manager_hash_mix(h, p.main_thread_pid);
      h = task_manager_hash_text(h, p.name);
    }
    return h;
  }
  if (view == TASK_MANAGER_VIEW_CONTAINERS) {
    return task_manager_containers_snapshot_hash(h);
  }
  for (size_t i = 0; i < service_manager_count(); i++) {
    struct system_service_status service;
    if (service_manager_get_at(i, &service) != 0) continue;
    h = task_manager_hash_mix(h, service.id);
    h = task_manager_hash_mix(h, service.state);
    h = task_manager_hash_mix(h, service.startup);
    h = task_manager_hash_text(h, service.name);
  }
  return h;
}

static int task_manager_visible_count_for(enum task_manager_view view) {
  switch (view) {
  case TASK_MANAGER_VIEW_TASKS:
    return task_manager_count_tasks();
  case TASK_MANAGER_VIEW_PROCESSES:
    return task_manager_count_processes();
  case TASK_MANAGER_VIEW_CONTAINERS:
    return task_manager_containers_count();
  case TASK_MANAGER_VIEW_SERVICES:
  default:
    return (int)service_manager_count();
  }
}

static int task_manager_visible_count(const struct task_manager_app *app) {
  if (!app) return 0;
  return task_manager_visible_count_for(app->view);
}

static int task_manager_service_for_row(int row,
                                        struct system_service_status *service_out) {
  if (row < 0 || !service_out) return -1;
  return service_manager_get_at((size_t)row, service_out);
}

/* Post-M5 W2: resolve the (zero-based, scroll-adjusted) selected
 * row in the current view to a kernel pid. Returns 0 if the row
 * does not map to a valid pid (out-of-range, services view, or
 * iterator yields nothing). */
static uint32_t task_manager_pid_for_selected(const struct task_manager_app *app) {
  if (!app || app->selected < 0) return 0;
  int target = app->selected;
  if (app->view == TASK_MANAGER_VIEW_TASKS) {
    struct task_iter it;
    struct task_stats t;
    int row = 0;
    for (int ok = task_iter_first(&it, &t); ok;
         ok = task_iter_next(&it, &t)) {
      if (t.state == TASK_STATE_ZOMBIE || t.state == TASK_STATE_DEAD) continue;
      if (row == target) return t.pid;
      row++;
    }
    return 0;
  }
  if (app->view == TASK_MANAGER_VIEW_PROCESSES) {
    struct process_iter it;
    struct process_stats p;
    int row = 0;
    for (int ok = process_iter_first(&it, &p); ok;
         ok = process_iter_next(&it, &p)) {
      if (p.state == PROC_STATE_ZOMBIE) continue;
      if (row == target) return p.pid;
      row++;
    }
    return 0;
  }
  return 0;
}

void task_manager_refresh(struct task_manager_app *app) {
  int visible = 0;
  if (!app) return;
  visible = task_manager_visible_count(app);
  if (visible <= 0) {
    app->selected = -1;
    app->scroll_offset = 0;
  } else {
    if (app->selected >= visible) app->selected = visible - 1;
    if (app->scroll_offset < 0) app->scroll_offset = 0;
    if (app->scroll_offset >= visible) app->scroll_offset = visible - 1;
  }
  app->snapshot_hash = task_manager_snapshot_for(app->view);
  if (app->window) compositor_invalidate(app->window->id);
}

void task_manager_set_view(struct task_manager_app *app,
                           enum task_manager_view view) {
  if (!app) return;
  if (view != TASK_MANAGER_VIEW_SERVICES &&
      view != TASK_MANAGER_VIEW_TASKS &&
      view != TASK_MANAGER_VIEW_PROCESSES &&
      view != TASK_MANAGER_VIEW_CONTAINERS) {
    return;
  }
  if (app->view == view) return;
  app->view = view;
  app->selected = -1;
  app->scroll_offset = 0;
  task_manager_refresh(app);
}

void task_manager_tick(void) {
  /* Post-M5 W2: per-frame auto-refresh. Must be cheap enough to
   * call once per `desktop_run_frame` regardless of whether the
   * window is open. The branch on `g_tm_open` is the hot path's
   * only cost when Task Manager is closed. */
  if (!g_tm_open || !g_tm.window) return;
  uint64_t now = pit_ticks();
  if (task_manager_snapshot_for(g_tm.view) == g_tm.snapshot_hash &&
      now - g_tm.refresh_tick < TASK_MANAGER_AUTO_REFRESH_TICKS) {
    return;
  }
  g_tm.refresh_tick = now;
  /* `task_manager_refresh` re-clamps selection/scroll to the new
   * iterator counts AND invalidates the window so the next
   * compositor render hits `task_manager_paint`, which reads
   * fresh data from the iterators directly. */
  task_manager_refresh(&g_tm);
}

void task_manager_kill_selected(struct task_manager_app *app) {
  uint32_t pid;
  if (!app) return;
  if (app->view == TASK_MANAGER_VIEW_SERVICES) {
    struct system_service_status service;
    if (app->selected < 0) return;
    if (task_manager_service_for_row(app->selected, &service) != 0) return;
    if (service.state == SYSTEM_SERVICE_STATE_STOPPED ||
        service.state == SYSTEM_SERVICE_STATE_UNKNOWN) {
      (void)service_manager_start(service.id);
    } else {
      (void)service_manager_stop(service.id);
    }
    task_manager_refresh(app);
    return;
  }
  if (app->view == TASK_MANAGER_VIEW_CONTAINERS) {
    (void)task_manager_containers_force_kill_row(app->selected);
    task_manager_refresh(app);
    return;
  }
  pid = task_manager_pid_for_selected(app);
  if (pid == 0) return;
  if (app->view == TASK_MANAGER_VIEW_TASKS) {
    struct task *current = task_current();
    uint32_t owner_pid = 0u;
    struct process_iter it;
    struct process_stats p;
    if (current && current->pid == pid) return;
    for (int ok = process_iter_first(&it, &p); ok;
         ok = process_iter_next(&it, &p)) {
      if (p.state != PROC_STATE_ZOMBIE && p.main_thread_pid == pid) {
        owner_pid = p.pid;
        break;
      }
    }
    if (owner_pid != 0u) {
      struct process *current_proc = process_current();
      if (current_proc && current_proc->pid == owner_pid) return;
      (void)process_kill(owner_pid, 9);
    }
  } else {
    struct process *current_proc = process_current();
    if (current_proc && current_proc->pid == pid) return;
    (void)process_kill(pid, 9);
  }
  task_manager_refresh(app);
}

static void task_manager_cleanup(void) {
  g_tm.window = NULL;
  g_tm_open = 0;
#if defined(CAPYOS_HAVE_CAPYUI_WIDGET)
  task_manager_display_list_reset();
#endif
}

static void task_manager_on_close(struct gui_window *win) {
  (void)win;
  task_manager_cleanup();
}

static void task_manager_window_paint(struct gui_window *win) {
  if (!win || !win->user_data) return;
  task_manager_paint((struct task_manager_app *)win->user_data);
}

/* 2026-05-02: repaint after a user resize drag (see
 * src/apps/calculator.c for the rationale). */
static void task_manager_window_resize(struct gui_window *win,
                                       uint32_t w, uint32_t h) {
  (void)w;
  (void)h;
  if (!win || !win->user_data) return;
#if defined(CAPYOS_HAVE_CAPYUI_WIDGET)
  task_manager_display_list_reset();
#endif
  task_manager_paint((struct task_manager_app *)win->user_data);
}

static int task_manager_row_for_y(const struct task_manager_app *app,
                                  int32_t y) {
  if (!app) return -1;
  if (y < (int32_t)(TASK_MANAGER_TAB_HEIGHT + 24)) return -1;
  return (y - (TASK_MANAGER_TAB_HEIGHT + 24)) / 18 + app->scroll_offset;
}

static int task_manager_row_is_valid(const struct task_manager_app *app,
                                     int row) {
  return app && row >= 0 && row < task_manager_visible_count(app);
}

static void task_manager_invalidate_rect(struct task_manager_app *app,
                                         int32_t x, int32_t y,
                                         uint32_t w, uint32_t h) {
  struct gui_rect rect;
  if (!app || !app->window || w == 0u || h == 0u) return;
  rect.x = x;
  rect.y = y;
  rect.width = w;
  rect.height = h;
  compositor_invalidate_rect(app->window->id, &rect);
}

static void task_manager_invalidate_visible_row(struct task_manager_app *app,
                                                int row) {
  int32_t ypos;
  int32_t footer_y;
  if (!app || !app->window || row < app->scroll_offset) return;
  ypos = (int32_t)(TASK_MANAGER_TAB_HEIGHT + 24) +
         (row - app->scroll_offset) * 18;
  footer_y = (int32_t)(app->window->surface.height - 22);
  if (ypos + 18 > footer_y) return;
  task_manager_invalidate_rect(app, 0, ypos, app->window->surface.width, 18u);
}

static void task_manager_invalidate_list_area(struct task_manager_app *app) {
  int32_t list_y = (int32_t)(TASK_MANAGER_TAB_HEIGHT + 24);
  int32_t footer_y;
  if (!app || !app->window) return;
  footer_y = (int32_t)(app->window->surface.height - 22);
  if (footer_y <= list_y) return;
  task_manager_invalidate_rect(app, 0, list_y, app->window->surface.width,
                               (uint32_t)(footer_y - list_y));
}

static void task_manager_invalidate_footer_action(struct task_manager_app *app) {
  int32_t footer_y;
  uint32_t width;
  if (!app || !app->window || app->window->surface.width <= 72u) return;
  footer_y = (int32_t)(app->window->surface.height - 22);
  width = app->window->surface.width;
  task_manager_invalidate_rect(app, (int32_t)(width - 72u), footer_y,
                               64u, 20u);
}

static void task_manager_invalidate_selection_change(
    struct task_manager_app *app, int old_selected, int new_selected) {
  if (old_selected == new_selected) return;
  task_manager_invalidate_visible_row(app, old_selected);
  task_manager_invalidate_visible_row(app, new_selected);
  task_manager_invalidate_footer_action(app);
}

static enum task_manager_view task_manager_tab_for_x(int32_t x,
                                                     uint32_t window_w) {
  uint32_t tab_w = window_w / (uint32_t)TASK_MANAGER_TAB_COUNT;
  if (tab_w == 0u) return TASK_MANAGER_VIEW_SERVICES;
  uint32_t idx = (uint32_t)x / tab_w;
  if (idx >= (uint32_t)TASK_MANAGER_TAB_COUNT) {
    idx = (uint32_t)(TASK_MANAGER_TAB_COUNT - 1);
  }
  return (enum task_manager_view)idx;
}

static void task_manager_window_mouse(struct gui_window *win, int32_t x, int32_t y,
                                      uint8_t buttons) {
  if (!win || !win->user_data || !(buttons & 1)) return;
  struct task_manager_app *app = (struct task_manager_app *)win->user_data;
  if (task_manager_aguas_handle_mouse(app, x, y) == 0) return;
  int32_t footer_y = (int32_t)(win->frame.height - 22);

  /* Tab strip at the top: switch view. */
  if (y < (int32_t)TASK_MANAGER_TAB_HEIGHT && x >= 0) {
    enum task_manager_view target =
        task_manager_tab_for_x(x, win->frame.width);
    task_manager_set_view(app, target);
    compositor_invalidate(win->id);
    return;
  }

  /* Footer buttons: Refresh and action. */
  if (y >= footer_y && x >= 80 && x < 156) {
    task_manager_refresh(app);
    return;
  }
  if (y >= footer_y && x >= (int32_t)(win->frame.width - 72) &&
      x < (int32_t)(win->frame.width - 8)) {
    task_manager_kill_selected(app);
    compositor_invalidate(win->id);
    return;
  }

  /* Row selection. */
  int row = task_manager_row_for_y(app, y);
  if (task_manager_row_is_valid(app, row)) {
    int old_selected = app->selected;
    app->selected = row;
    task_manager_invalidate_selection_change(app, old_selected, app->selected);
  }
}

static void task_manager_window_hover(struct gui_window *win, int32_t x,
                                      int32_t y) {
  if (!win || !win->user_data) return;
  task_manager_aguas_handle_hover((struct task_manager_app *)win->user_data,
                                  x, y);
}

static void task_manager_window_scroll(struct gui_window *win, int32_t delta) {
  int visible = 0;
  int old_offset = 0;
  if (!win || !win->user_data) return;
  struct task_manager_app *app = (struct task_manager_app *)win->user_data;
  visible = task_manager_visible_count(app);
  if (visible <= 0) {
    task_manager_refresh(app);
    return;
  }
  old_offset = app->scroll_offset;
  if (delta > 0 && app->scroll_offset > 0)
    app->scroll_offset--;
  else if (delta < 0 && app->scroll_offset < visible - 1)
    app->scroll_offset++;
  if (app->scroll_offset != old_offset) {
    task_manager_invalidate_list_area(app);
  }
}

void task_manager_open_view(enum task_manager_view view) {
  task_manager_open();
  if (g_tm_open && g_tm.window) {
    task_manager_set_view(&g_tm, view);
  }
}

void task_manager_open(void) {
  const struct gui_theme_palette *theme = compositor_theme();
  uint8_t scale = compositor_ui_scale();

  /* If already open, just focus the existing window */
  if (g_tm_open && g_tm.window) {
    compositor_show_window(g_tm.window->id);
    compositor_focus_window(g_tm.window->id);
    return;
  }

  /* Clean up stale state */
  task_manager_cleanup();
  kmemzero(&g_tm, sizeof(g_tm));

  uint32_t win_w = 450u + 120u * (scale - 1u);
  uint32_t win_h = 350u + 100u * (scale - 1u);
  if (comp2_theme()->shell_mode == CAPY_SHELL_AGUAS) {
    if (win_w < 620u) win_w = 620u;
    if (win_h < 440u) win_h = 440u;
  }
  g_tm.window = compositor_create_window("Task Manager", 150, 96, win_w, win_h);
  if (!g_tm.window) return;
  g_tm.window->app_plaque_id = CAPY_PLAQUE_TASKS;
  g_tm.window->glass_style =
      (comp2_theme()->shell_mode == CAPY_SHELL_AGUAS) ? CAPY_GLASS_LIGHT
                                                      : CAPY_GLASS_NONE;
  g_tm.window->bg_color = theme->window_bg;
  g_tm.window->border_color = theme->window_border;
  g_tm.window->user_data = &g_tm;
  g_tm.window->on_paint = task_manager_window_paint;
  g_tm.window->on_mouse = task_manager_window_mouse;
  g_tm.window->on_hover = task_manager_window_hover;
  g_tm.window->on_scroll = task_manager_window_scroll;
  g_tm.window->on_close = task_manager_on_close;
  g_tm.window->on_resize = task_manager_window_resize;
  g_tm.selected = -1;
  g_tm.scroll_offset = 0;
  g_tm.view = TASK_MANAGER_VIEW_SERVICES;
  compositor_show_window(g_tm.window->id);
  compositor_focus_window(g_tm.window->id);
  g_tm_open = 1;
  task_manager_refresh(&g_tm);
}

/* --- Painter helpers ------------------------------------------------- */

static void task_manager_fill_rect(struct gui_surface *s, int32_t x0,
                                   int32_t y0, uint32_t w, uint32_t h,
                                   uint32_t color) {
  for (uint32_t by = 0; by < h; by++) {
    int32_t py = y0 + (int32_t)by;
    if (py < 0 || (uint32_t)py >= s->height) continue;
    uint32_t *line = (uint32_t *)((uint8_t *)s->pixels + (uint32_t)py * s->pitch);
    for (uint32_t bx = 0; bx < w; bx++) {
      int32_t px = x0 + (int32_t)bx;
      if (px >= 0 && (uint32_t)px < s->width) line[px] = color;
    }
  }
}

static void task_manager_paint_tabs(struct task_manager_app *app,
                                    struct gui_surface *s,
                                    const struct font *f,
                                    const struct gui_theme_palette *theme) {
  /* Etapa F4 i18n (2026-05-03): labels do tab-strip localizados. */
  const char *lang = app_current_language();
  const char *labels[TASK_MANAGER_TAB_COUNT] = {
    localization_select(lang, "Servicos", "Services", "Servicios"),
    localization_select(lang, "Tarefas", "Tasks", "Tareas"),
    localization_select(lang, "Processos", "Processes", "Procesos"),
    localization_select(lang, "Conteineres", "Containers", "Contenedores")
  };
  uint32_t third = s->width / (uint32_t)TASK_MANAGER_TAB_COUNT;
  if (third == 0u) return;
  task_manager_fill_rect(s, 0, 0, s->width, TASK_MANAGER_TAB_HEIGHT,
                         theme->window_bg);
  for (int i = 0; i < TASK_MANAGER_TAB_COUNT; i++) {
    int32_t tx = (int32_t)(third * (uint32_t)i);
    uint32_t tw = (i == TASK_MANAGER_TAB_COUNT - 1)
                      ? (s->width - third * (uint32_t)i)
                      : third;
    int active = ((int)app->view == i);
    uint32_t bg = active ? theme->accent_alt : theme->window_bg;
    task_manager_fill_rect(s, tx, 0, tw, TASK_MANAGER_TAB_HEIGHT, bg);
    uint32_t text_color = active ? theme->text : theme->text_muted;
    font_draw_string(s, f, tx + 8, 4, labels[i], text_color);
  }
  /* Bottom border under the tab strip. */
  task_manager_fill_rect(s, 0, TASK_MANAGER_TAB_HEIGHT - 1, s->width, 1,
                         theme->window_border);
}

static void task_manager_paint_header(struct gui_surface *s,
                                      const struct font *f,
                                      const struct gui_theme_palette *theme,
                                      const char *header_text) {
  int32_t header_y = TASK_MANAGER_TAB_HEIGHT + 4;
  int32_t border_y = TASK_MANAGER_TAB_HEIGHT + 20;
  font_draw_string(s, f, 8, header_y, header_text, theme->accent);
  task_manager_fill_rect(s, 0, border_y, s->width, 1, theme->window_border);
}

static int32_t task_manager_row_y(int row_index) {
  return (int32_t)(TASK_MANAGER_TAB_HEIGHT + 24) + row_index * 18;
}

static void task_manager_highlight_row(struct gui_surface *s,
                                       const struct gui_theme_palette *theme,
                                       int32_t ypos) {
  task_manager_fill_rect(s, 0, ypos, s->width, 18, theme->accent_alt);
}

static void task_manager_paint_services_rows(struct task_manager_app *app,
                                             struct gui_surface *s,
                                             const struct font *f,
                                             const struct gui_theme_palette *theme) {
  int32_t footer_y = (int32_t)(s->height - 22);
  int row = 0;
  for (size_t i = 0; i < service_manager_count(); i++) {
    struct system_service_status service;
    if (service_manager_get_at(i, &service) != 0) continue;
    if (row < app->scroll_offset) { row++; continue; }
    int32_t ypos = task_manager_row_y(row - app->scroll_offset);
    if (ypos + 18 > footer_y) break;
    if (row == app->selected) task_manager_highlight_row(s, theme, ypos);

    char id_buf[8];
    itoa_simple((int)service.id, id_buf, 8);
    font_draw_string(s, f, 8, ypos, id_buf, theme->text);
    font_draw_string(s, f, 32, ypos, service_manager_state_label(service.state),
                     service.state == SYSTEM_SERVICE_STATE_READY
                         ? theme->accent : theme->text_muted);
    font_draw_string(s, f, 124, ypos,
                     service_manager_startup_label(service.startup),
                     theme->text);
    font_draw_string(s, f, 172, ypos, service.name, theme->text);
    row++;
  }
}

static void task_manager_paint_tasks_rows(struct task_manager_app *app,
                                          struct gui_surface *s,
                                          const struct font *f,
                                          const struct gui_theme_palette *theme) {
  int32_t footer_y = (int32_t)(s->height - 22);
  struct task_iter it;
  struct task_stats t;
  int row = 0;
  for (int ok = task_iter_first(&it, &t); ok; ok = task_iter_next(&it, &t)) {
    if (t.state == TASK_STATE_ZOMBIE || t.state == TASK_STATE_DEAD) continue;
    if (row < app->scroll_offset) { row++; continue; }
    int32_t ypos = task_manager_row_y(row - app->scroll_offset);
    if (ypos + 18 > footer_y) break;
    if (row == app->selected) task_manager_highlight_row(s, theme, ypos);

    char pid_buf[8];
    itoa_simple((int)t.pid, pid_buf, 8);
    font_draw_string(s, f, 8, ypos, pid_buf, theme->text);
    font_draw_string(s, f, 48, ypos, task_state_label(t.state),
                     t.state == TASK_STATE_RUNNING || t.state == TASK_STATE_READY
                         ? theme->accent : theme->text_muted);
    font_draw_string(s, f, 124, ypos, task_priority_label(t.priority),
                     theme->text);
    font_draw_string(s, f, 172, ypos, t.name[0] ? t.name : "(unnamed)",
                     theme->text);
    row++;
  }
  if (row == 0) {
    int32_t ypos = task_manager_row_y(0);
    font_draw_string(s, f, 8, ypos, "(no active tasks yet)",
                     theme->text_muted);
  }
}

static void task_manager_paint_processes_rows(struct task_manager_app *app,
                                              struct gui_surface *s,
                                              const struct font *f,
                                              const struct gui_theme_palette *theme) {
  int32_t footer_y = (int32_t)(s->height - 22);
  struct process_iter it;
  struct process_stats p;
  int row = 0;
  for (int ok = process_iter_first(&it, &p); ok;
       ok = process_iter_next(&it, &p)) {
    if (p.state == PROC_STATE_ZOMBIE) continue;
    if (row < app->scroll_offset) { row++; continue; }
    int32_t ypos = task_manager_row_y(row - app->scroll_offset);
    if (ypos + 18 > footer_y) break;
    if (row == app->selected) task_manager_highlight_row(s, theme, ypos);

    char pid_buf[8];
    itoa_simple((int)p.pid, pid_buf, 8);
    font_draw_string(s, f, 8, ypos, pid_buf, theme->text);
    font_draw_string(s, f, 48, ypos, process_state_label(p.state),
                     p.state == PROC_STATE_RUNNING ? theme->accent
                                                   : theme->text_muted);
    char uid_buf[8];
    itoa_simple((int)p.uid, uid_buf, 8);
    font_draw_string(s, f, 124, ypos, uid_buf, theme->text);
    font_draw_string(s, f, 172, ypos, p.name[0] ? p.name : "(unnamed)",
                     theme->text);
    row++;
  }
  if (row == 0) {
    int32_t ypos = task_manager_row_y(0);
    font_draw_string(s, f, 8, ypos, "(no active processes yet)",
                     theme->text_muted);
  }
}

static void task_manager_paint_containers_rows(
    struct task_manager_app *app, struct gui_surface *s, const struct font *f,
    const struct gui_theme_palette *theme) {
  int32_t footer_y = (int32_t)(s->height - 22);
  struct container_iter it;
  struct capy_container_stats c;
  int row = 0;
  for (int ok = container_iter_first(&it, &c); ok;
       ok = container_iter_next(&it, &c)) {
    char id_buf[8];
    char ram_buf[24];
    char cpu_buf[20];
    int32_t ypos;
    if (row < app->scroll_offset) { row++; continue; }
    ypos = task_manager_row_y(row - app->scroll_offset);
    if (ypos + 18 > footer_y) break;
    if (row == app->selected) task_manager_highlight_row(s, theme, ypos);

    itoa_simple((int)c.id, id_buf, sizeof(id_buf));
    task_manager_containers_format_usage(&c, ram_buf, sizeof(ram_buf), cpu_buf,
                                         sizeof(cpu_buf));
    font_draw_string(s, f, 8, ypos, id_buf, theme->text);
    font_draw_string(s, f, 36, ypos, container_tier_label(c.tier), theme->accent);
    font_draw_string(s, f, 102, ypos,
                     c.unresponsive ? "[HUNG]" : container_state_label(c.state),
                     c.unresponsive ? 0x00FF5555u : theme->text_muted);
    font_draw_string(s, f, 174, ypos, ram_buf, theme->text);
    font_draw_string(s, f, 256, ypos, cpu_buf, theme->text_muted);
    font_draw_string(s, f, 326, ypos, c.name[0] ? c.name : "(container)",
                     theme->text);
    row++;
  }
  if (row == 0) {
    int32_t ypos = task_manager_row_y(0);
    font_draw_string(s, f, 8, ypos, "(no active containers)", theme->text_muted);
  }
}

static const char *task_manager_view_label(enum task_manager_view view) {
  switch (view) {
  case TASK_MANAGER_VIEW_SERVICES:   return "Services: ";
  case TASK_MANAGER_VIEW_TASKS:      return "Tasks: ";
  case TASK_MANAGER_VIEW_PROCESSES:  return "Processes: ";
  case TASK_MANAGER_VIEW_CONTAINERS: return "Containers: ";
  default:                           return "Items: ";
  }
}

static void task_manager_paint_footer(struct task_manager_app *app,
                                      struct gui_surface *s,
                                      const struct font *f,
                                      const struct gui_theme_palette *theme) {
  int32_t footer_y = (int32_t)(s->height - 22);
  char count_buf[40];
  const char *label = task_manager_view_label(app->view);
  int p = 0;
  for (int i = 0; label[i] && p < (int)sizeof(count_buf) - 12; i++) {
    count_buf[p++] = label[i];
  }
  int total = task_manager_visible_count(app);
  if (total < 0) total = 0;
  char tmp[12];
  itoa_simple(total, tmp, sizeof(tmp));
  for (int i = 0; tmp[i] && p < (int)sizeof(count_buf) - 1; i++) {
    count_buf[p++] = tmp[i];
  }
  count_buf[p] = '\0';
  font_draw_string(s, f, 8, footer_y + 2, count_buf, theme->text_muted);

  /* Refresh button (always available).
   * Etapa F4 i18n (2026-05-03): label localizado. */
  const char *lang = app_current_language();
  task_manager_fill_rect(s, 80, footer_y, 76, 20, theme->accent_alt);
  font_draw_string(s, f, 88, footer_y + 2,
                   localization_select(lang, "Atualizar", "Refresh",
                                        "Actualizar"),
                   theme->text);

  uint32_t btn_w = 64;
  int32_t btn_x = (int32_t)(s->width - btn_w - 8);
  int action_enabled = (app->selected >= 0);
  uint32_t btn_bg = action_enabled ? 0x00CC3333u : theme->accent_alt;
  const char *btn_label;
  if (app->view == TASK_MANAGER_VIEW_SERVICES) {
    struct system_service_status service;
    int start_action = app->selected >= 0 &&
        task_manager_service_for_row(app->selected, &service) == 0 &&
        (service.state == SYSTEM_SERVICE_STATE_STOPPED ||
         service.state == SYSTEM_SERVICE_STATE_UNKNOWN);
    btn_label = start_action ? localization_select(lang, "Iniciar", "Start",
                                                   "Iniciar")
                             : localization_select(lang, "Parar", "Stop",
                                                   "Parar");
    if (action_enabled && start_action) btn_bg = theme->accent;
  } else if (app->view == TASK_MANAGER_VIEW_CONTAINERS) {
    btn_label = localization_select(lang, "Forcar", "Force", "Forzar");
  } else {
    btn_label = localization_select(lang, "Matar", "Kill", "Matar");
  }
  task_manager_fill_rect(s, btn_x, footer_y, btn_w, 20, btn_bg);
  font_draw_string(s, f, btn_x + 4, footer_y + 2, btn_label,
                   action_enabled ? 0x00FFFFFFu : theme->text_muted);
}

void task_manager_paint(struct task_manager_app *app) {
  if (!app || !app->window) return;
  if (task_manager_aguas_paint(app) == 0) return;
#if defined(CAPYOS_HAVE_CAPYUI_WIDGET)
  if (task_manager_render_display_list(app) == 0) return;
#endif
  struct gui_surface *s = &app->window->surface;
  const struct font *f = font_default();
  const struct gui_theme_palette *theme = compositor_theme();
  if (!f) return;

  /* Background. */
  task_manager_fill_rect(s, 0, 0, s->width, s->height, theme->window_bg);

  /* Tab strip. */
  task_manager_paint_tabs(app, s, f, theme);

  /* Column header per view. */
  switch (app->view) {
  case TASK_MANAGER_VIEW_TASKS:
    task_manager_paint_header(s, f, theme, "PID    STATE    PRI       NAME");
    task_manager_paint_tasks_rows(app, s, f, theme);
    break;
  case TASK_MANAGER_VIEW_PROCESSES:
    task_manager_paint_header(s, f, theme, "PID    STATE    UID       NAME");
    task_manager_paint_processes_rows(app, s, f, theme);
    break;
  case TASK_MANAGER_VIEW_CONTAINERS: {
    char banner[96];
    task_manager_containers_format_banner(banner, sizeof(banner));
    task_manager_paint_header(s, f, theme, banner);
    task_manager_paint_containers_rows(app, s, f, theme);
    break;
  }
  case TASK_MANAGER_VIEW_SERVICES:
  default:
    task_manager_paint_header(s, f, theme, "ID  STATE      START NAME");
    task_manager_paint_services_rows(app, s, f, theme);
    break;
  }

  task_manager_paint_footer(app, s, f, theme);
}

void task_manager_restart_selected(struct task_manager_app *app) {
  if (!app || app->selected < 0) return;
  /* Restart only makes sense for services. Killing tasks/processes from
   * the GUI is wired in M4 phase 8 once fault isolation is in place. */
  if (app->view != TASK_MANAGER_VIEW_SERVICES) return;
  struct system_service_status service;
  if (task_manager_service_for_row(app->selected, &service) != 0) return;
  (void)service_manager_restart(service.id);
  task_manager_refresh(app);
}
