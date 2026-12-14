#ifdef CAPYOS_COMPOSITOR_V2_SMOKE

#include "apps/file_manager.h"
#include "apps/media_player.h"
#include "apps/settings.h"
#include "apps/task_manager.h"
#include "arch/x86_64/timebase.h"
#include "auth/user_home.h"
#include "core/system_init.h"
#include "drivers/input/keyboard_layout.h"
#include "drivers/input/mouse.h"
#include "drivers/serial/serial_com1.h"
#include "gui/compositor.h"
#include "gui/compositor_v2.h"
#include "gui/desktop.h"
#include "gui/desktop_runtime.h"
#include "internal/aguas_shell.h"
#include "util/kstring.h"

#include <stddef.h>
#include <stdint.h>

extern struct system_settings g_shell_settings;

enum smoke_step {
  SM_WAIT_READY = 0,
  SM_01_PREP,
  SM_01_HOLD,
  SM_02_PREP,
  SM_02_HOLD,
  SM_03_PREP,
  SM_03_HOLD,
  SM_04_PREP,
  SM_04_HOLD,
  SM_05_PREP,
  SM_05_HOLD,
  SM_06_PREP,
  SM_06_HOLD,
  SM_07_PREP,
  SM_07_HOLD,
  SM_08_PREP,
  SM_08_HOLD,
  SM_BENCH_START,
  SM_BENCH_STEP,
  SM_DONE
};

static enum smoke_step g_sm_step = SM_WAIT_READY;
static uint64_t g_sm_until_tick = 0u;
static int g_sm_result = -1;
static int32_t g_sm_cx = 400;
static int32_t g_sm_cy = 300;
static int g_sm_sweep_dx = 0;
static int g_sm_bench_idx = 0;

static void sm_put_u64(uint64_t v) {
  char buf[24];
  int tp = 0;
  if (v == 0u) {
    com1_puts("0");
    return;
  }
  while (v > 0u && tp < (int)sizeof(buf)) {
    buf[tp++] = (char)('0' + (v % 10u));
    v /= 10u;
  }
  for (int i = tp - 1; i >= 0; --i) {
    char c[2];
    c[0] = buf[i];
    c[1] = '\0';
    com1_puts(c);
  }
}

static void sm_close_all_windows(void) {
  uint32_t max_w = compositor_max_windows();
  for (uint32_t i = 0u; i < max_w; ++i) {
    struct gui_window *w = compositor_window_at_index(i);
    if (w && w->id && w->decorated) {
      uint32_t wid = w->id;
      compositor_destroy_window(wid);
    }
  }
}

static void sm_set_theme(const char *theme, const char *wp, uint32_t accent,
                         struct desktop_session *ds) {
  kstrcpy(g_shell_settings.theme, sizeof(g_shell_settings.theme), theme);
  kstrcpy(g_shell_settings.wallpaper, sizeof(g_shell_settings.wallpaper), wp);
  g_shell_settings.accent_color = accent;
  g_shell_settings.dark_mode = kstreq(theme, "aguas-escuro") ? 1u : 0u;
  g_shell_settings.dock_magnification = 1u;
  g_shell_settings.brightness_pct = 100u;
  compositor_apply_theme(theme, ds->screen_w, ds->screen_h);
  aguas_shell_sync_settings(ds);
  compositor_invalidate_all();
}

static void sm_pump_cursor(struct desktop_session *ds) {
  g_sm_sweep_dx = (g_sm_sweep_dx + 1) & 3;
  int32_t x = g_sm_cx + (g_sm_sweep_dx < 2 ? g_sm_sweep_dx : (2 - g_sm_sweep_dx));
  mouse_set_position(x, g_sm_cy);
  (void)ds;
}

static void sm_pump_cursor_now(struct desktop_session *ds) {
  struct mouse_state ms;
  sm_pump_cursor(ds);
  mouse_get_state(&ms);
  compositor_render_cursor(ms.x, ms.y);
  if (ds) {
    ds->cursor_valid = 1;
    ds->cursor_x = ms.x;
    ds->cursor_y = ms.y;
  }
}

static void sm_drain_animations(struct desktop_session *ds) {
  uint64_t anim_t0 = x64_timebase_now_us();
  while (comp2_anim_has_active() &&
         x64_timebase_now_us() - anim_t0 < 350000ULL) {
    sm_pump_cursor_now(ds);
    if (compositor_needs_render()) compositor_render();
  }
}

static void sm_emit_view_ready(struct desktop_session *ds, int32_t cx,
                               int32_t cy, const char *name) {
  struct compositor_v2_metrics m;
  g_sm_cx = cx;
  g_sm_cy = cy;
  g_sm_sweep_dx = 0;
  sm_drain_animations(ds);
  sm_pump_cursor_now(ds);
  compositor_invalidate_all();
  compositor_render();
  compositor_render_cursor(cx, cy);
  ds->cursor_valid = 1;
  ds->cursor_x = cx;
  ds->cursor_y = cy;
  comp2_metrics_get(&m);
  com1_puts("[comp2-smoke] view=");
  com1_puts(name);
  com1_puts(" ready paint_us=");
  sm_put_u64(m.last_paint_us);
  com1_puts(" max_us=");
  sm_put_u64(m.max_paint_us);
  com1_puts(" cursor_max_us=");
  sm_put_u64(m.max_cursor_interval_us);
  com1_puts("\n");
}

void aguas_smoke_tick(struct desktop_session *ds) {
  uint64_t now = x64_timebase_ticks_100hz();
  if (!ds || !ds->active) return;
  if (!ds->settings) ds->settings = &g_shell_settings;

  switch (g_sm_step) {
  case SM_WAIT_READY: {
    struct desktop_session_health h;
    if (desktop_session_health_snapshot(ds, &h) && h.active &&
        h.framebuffer_ready && h.mouse_initialized && h.cursor_valid &&
        h.taskbar_ready) {
      sm_pump_cursor_now(ds);
      g_sm_step = SM_01_PREP;
      g_sm_until_tick = now + 2u;
    }
    break;
  }
  case SM_01_PREP:
    sm_pump_cursor_now(ds);
    if (now < g_sm_until_tick) break;
    sm_close_all_windows();
    sm_set_theme("aguas-claro", "igarape", 0x00006B60u, ds);
    (void)user_home_prepare("/home/admin", 0u, 0u);
    file_manager_open();
    {
      struct gui_window *fw = compositor_find_window_by_title("File Manager");
      if (fw) {
        compositor_move_window(fw->id, 130, 92);
        compositor_resize_window(fw->id, 780u, 480u);
        compositor_focus_window(fw->id);
        /* Exercise desktop right-click then select an item inside Files. */
        (void)aguas_shell_handle_right_click(ds, 40, 120);
        aguas_shell_close_overlays();
        if (fw->on_mouse) fw->on_mouse(fw, 220, 95, 1u);
        if (fw->on_mouse) fw->on_mouse(fw, 220, 95, 0u);
      }
    }
    sm_emit_view_ready(ds, 360, 220, "01-arquivos");
    g_sm_until_tick = now + 220u;
    g_sm_step = SM_01_HOLD;
    break;
  case SM_01_HOLD:
    sm_pump_cursor(ds);
    if (now >= g_sm_until_tick) g_sm_step = SM_02_PREP;
    break;

  case SM_02_PREP:
    aguas_shell_close_overlays();
    sm_close_all_windows();
    sm_set_theme("aguas-escuro", "vazante", 0x0066EDD2u, ds);
    media_player_open();
    {
      struct gui_window *mw = compositor_find_window_by_title("Media Player");
      if (mw) compositor_move_window(mw->id, 84, 118);
    }
    aguas_shell_open_overlay(AGUAS_OV_CONTROL_CENTER);
    /* Exercise DND toggle + Brightness + Volume slider drag inside Control Center. */
    (void)aguas_shell_handle_mouse_down(ds, (int32_t)ds->screen_w - 110, 80, 1u);
    (void)aguas_shell_handle_mouse_down(ds, (int32_t)ds->screen_w - 110, 80, 1u);
    (void)aguas_shell_handle_mouse_down(ds, (int32_t)ds->screen_w - 140, 180, 1u);
    (void)aguas_shell_handle_mouse_up(ds, (int32_t)ds->screen_w - 140, 180);
    (void)aguas_shell_handle_mouse_down(ds, (int32_t)ds->screen_w - 90, 266, 1u);
    (void)aguas_shell_handle_mouse_up(ds, (int32_t)ds->screen_w - 90, 266);
    sm_emit_view_ready(ds, (int32_t)ds->screen_w - 120, 266, "02-controle");
    g_sm_until_tick = now + 280u;
    g_sm_step = SM_02_HOLD;
    break;
  case SM_02_HOLD:
    sm_pump_cursor(ds);
    if (now >= g_sm_until_tick) g_sm_step = SM_03_PREP;
    break;

  case SM_03_PREP:
    aguas_shell_close_overlays();
    sm_close_all_windows();
    sm_set_theme("aguas-claro", "igarape", 0x00006B60u, ds);
    desktop_handle_input(ds, KEY_SEARCH, 0);
    desktop_handle_input(ds, 'a', 'a');
    desktop_handle_input(ds, 'r', 'r');
    desktop_handle_input(ds, 'q', 'q');
    desktop_handle_input(ds, KEY_DOWN, 0);
    sm_emit_view_ready(ds, (int32_t)ds->screen_w / 2 + 120, 220, "03-busca");
    g_sm_until_tick = now + 280u;
    g_sm_step = SM_03_HOLD;
    break;
  case SM_03_HOLD:
    sm_pump_cursor(ds);
    if (now >= g_sm_until_tick) g_sm_step = SM_04_PREP;
    break;

  case SM_04_PREP:
    aguas_shell_close_overlays();
    sm_close_all_windows();
    file_manager_open();
    media_player_open();
    task_manager_open_view(TASK_MANAGER_VIEW_CONTAINERS);
    {
      struct gui_window *mw = compositor_find_window_by_title("Media Player");
      if (mw) mw->is_private = 1u;
    }
    desktop_handle_input(ds, KEY_WORKSPACES, 0);
    sm_emit_view_ready(ds, (int32_t)ds->screen_w / 2, 70, "04-espacos");
    g_sm_until_tick = now + 280u;
    g_sm_step = SM_04_HOLD;
    break;
  case SM_04_HOLD:
    sm_pump_cursor(ds);
    if (now >= g_sm_until_tick) g_sm_step = SM_05_PREP;
    break;

  case SM_05_PREP:
    aguas_shell_close_overlays();
    sm_close_all_windows();
    sm_set_theme("aguas-buriti", "buriti", 0x00006B60u, ds);
    settings_open();
    {
      struct gui_window *sw = compositor_find_window_by_title("Settings");
      if (sw) {
        compositor_move_window(sw->id, 170, 92);
        compositor_resize_window(sw->id, 680u, 470u);
        compositor_focus_window(sw->id);
      }
    }
    sm_emit_view_ready(ds, 460, 210, "05-aparencia");
    g_sm_until_tick = now + 280u;
    g_sm_step = SM_05_HOLD;
    break;
  case SM_05_HOLD:
    sm_pump_cursor(ds);
    if (now >= g_sm_until_tick) g_sm_step = SM_06_PREP;
    break;

  case SM_06_PREP:
    aguas_shell_close_overlays();
    sm_close_all_windows();
    sm_set_theme("aguas-claro", "igarape", 0x00006B60u, ds);
    task_manager_open_view(TASK_MANAGER_VIEW_CONTAINERS);
    {
      struct gui_window *tw = compositor_find_window_by_title("Task Manager");
      if (tw) {
        compositor_move_window(tw->id, 180, 96);
        compositor_resize_window(tw->id, 660u, 450u);
        compositor_focus_window(tw->id);
        if (tw->on_mouse) {
          tw->on_mouse(tw, 260, (int32_t)tw->surface.height - 28, 1u);
          tw->on_mouse(tw, 260, (int32_t)tw->surface.height - 28, 0u);
        }
      }
    }
    sm_emit_view_ready(ds, 380, 240, "06-tarefas");
    g_sm_until_tick = now + 280u;
    g_sm_step = SM_06_HOLD;
    break;
  case SM_06_HOLD:
    sm_pump_cursor(ds);
    if (now >= g_sm_until_tick) g_sm_step = SM_07_PREP;
    break;

  case SM_07_PREP:
    aguas_shell_close_overlays();
    desktop_handle_input(ds, KEY_SUPER, 0);
    g_aguas.hover_menu_row = 2;
    g_aguas.aplicativos_open = 1;
    compositor_invalidate_all();
    sm_emit_view_ready(ds, 290, 118, "07-menu");
    g_sm_until_tick = now + 280u;
    g_sm_step = SM_07_HOLD;
    break;
  case SM_07_HOLD:
    sm_pump_cursor(ds);
    if (now >= g_sm_until_tick) g_sm_step = SM_08_PREP;
    break;

  case SM_08_PREP:
    aguas_shell_close_overlays();
    sm_close_all_windows();
    file_manager_open();
    media_player_open();
    {
      struct gui_window *mw = compositor_find_window_by_title("Media Player");
      if (mw) mw->is_private = 1u;
    }
    /* Exercise Dock right-click context menu, then hover preview popover. */
    {
      struct gui_rect dr;
      aguas_dock_bounds(&dr);
      (void)aguas_shell_handle_right_click(ds, dr.x + 36, dr.y + 30);
      aguas_shell_close_overlays();
      g_aguas.dock_hover_idx = CAPY_PLAQUE_MEDIA;
      g_aguas.dock_hover_slot = CAPY_PLAQUE_MEDIA;
      g_aguas.dock_hover_x = aguas_dock_slot_center_x(CAPY_PLAQUE_MEDIA);
      g_aguas.dock_preview_open = 1;
      g_aguas.dock_preview_idx = CAPY_PLAQUE_MEDIA;
      compositor_invalidate_all();
      sm_emit_view_ready(ds, g_aguas.dock_hover_x, dr.y + 30, "08-dock");
    }
    g_sm_until_tick = now + 220u;
    g_sm_step = SM_08_HOLD;
    break;
  case SM_08_HOLD:
    sm_pump_cursor(ds);
    if (now >= g_sm_until_tick) g_sm_step = SM_BENCH_START;
    break;

  case SM_BENCH_START:
    aguas_shell_close_overlays();
    sm_close_all_windows();
    sm_set_theme("aguas-claro", "igarape", 0x00006B60u, ds);
    (void)user_home_prepare("/home/admin", 0u, 0u);
    file_manager_open();
    {
      struct gui_window *fw = compositor_find_window_by_title("File Manager");
      if (fw) {
        compositor_move_window(fw->id, 130, 92);
        compositor_resize_window(fw->id, 780u, 480u);
        compositor_focus_window(fw->id);
      }
    }
    compositor_render();
    sm_drain_animations(ds);
    compositor_invalidate_all();
    compositor_render();
    comp2_metrics_reset();
    g_sm_cx = 420;
    g_sm_cy = 240;
    g_sm_bench_idx = 0;
    sm_pump_cursor_now(ds);
    com1_puts("[comp2-smoke] bench-start\n");
    g_sm_step = SM_BENCH_STEP;
    break;

  case SM_BENCH_STEP: {
    struct compositor_v2_metrics m;
    sm_pump_cursor_now(ds);
    switch (g_sm_bench_idx) {
      case 0:
      case 1: {
        struct gui_rect dr = {180, 140, 320u, 220u};
        compositor_invalidate_desktop_rect(&dr);
        break;
      }
      case 2:
        aguas_shell_open_overlay(AGUAS_OV_CONTROL_CENTER);
        break;
      case 3: {
        struct gui_rect dr = {(int32_t)ds->screen_w - 330, 48, 310u, 320u};
        compositor_invalidate_desktop_rect(&dr);
        break;
      }
      case 4:
        aguas_shell_close_overlays();
        desktop_handle_input(ds, KEY_SEARCH, 0);
        break;
      case 5:
        desktop_handle_input(ds, 'a', 'a');
        break;
      case 6:
        aguas_shell_close_overlays();
        aguas_shell_open_overlay(AGUAS_OV_WORKSPACES);
        break;
      case 7:
        g_aguas.ws_hover_idx = 0;
        compositor_invalidate_all();
        break;
      case 8:
        aguas_shell_close_overlays();
        sm_set_theme("aguas-buriti", "buriti", 0x00006B60u, ds);
        break;
      case 9:
        settings_open();
        break;
      case 10:
        sm_set_theme("aguas-escuro", "vazante", 0x0066EDD2u, ds);
        break;
      case 11:
        sm_close_all_windows();
        task_manager_open_view(TASK_MANAGER_VIEW_CONTAINERS);
        break;
      case 12:
        desktop_handle_input(ds, KEY_SUPER, 0);
        break;
      case 13:
        g_aguas.aplicativos_open = 1;
        compositor_invalidate_all();
        break;
      case 14:
        aguas_shell_close_overlays();
        sm_set_theme("aguas-claro", "igarape", 0x00006B60u, ds);
        g_aguas.dock_preview_open = 1;
        g_aguas.dock_preview_idx = CAPY_PLAQUE_FILES;
        compositor_invalidate_all();
        break;
      case 15:
        g_shell_settings.reduce_transparency = 1u;
        g_shell_settings.reduce_motion = 1u;
        aguas_shell_sync_settings(ds);
        break;
      case 16:
      case 17:
      case 18: {
        struct gui_rect dr = {220, 120, 400u, 260u};
        compositor_invalidate_desktop_rect(&dr);
        break;
      }
      case 19:
        g_shell_settings.reduce_transparency = 0u;
        g_shell_settings.reduce_motion = 0u;
        aguas_shell_sync_settings(ds);
        break;
      case 20:
      case 22: {
        struct gui_rect dr = {200, 120, 480u, 260u};
        compositor_invalidate_desktop_rect(&dr);
        break;
      }
      case 21:
      case 23:
      default:
        compositor_invalidate_all();
        break;
    }
    sm_pump_cursor_now(ds);
    compositor_render();
    sm_pump_cursor_now(ds);
    comp2_metrics_get(&m);
    if (m.last_paint_us >= 14000u) {
      com1_puts("[comp2-smoke] bench_idx=");
      sm_put_u64((uint64_t)g_sm_bench_idx);
      com1_puts(" paint_us=");
      sm_put_u64(m.last_paint_us);
      com1_puts("\n");
    }
    g_sm_bench_idx++;
    if (g_sm_bench_idx >= 24) {
      com1_puts("[comp2-smoke] backend=");
      if (m.gpu_backend_kind == CAPY_GPU_BACKEND_VIRTIO_2D) com1_puts("virtio-2d");
      else if (m.gpu_backend_kind == CAPY_GPU_BACKEND_VMWARE_SVGA) com1_puts("vmware-svga");
      else if (m.gpu_backend_kind == CAPY_GPU_BACKEND_BOCHS_VBE) com1_puts("bochs-vbe");
      else if (m.gpu_backend_kind == CAPY_GPU_BACKEND_GOP_FB) com1_puts("gop-fb");
      else com1_puts("none");
      com1_puts(" paint_max_us="); sm_put_u64(m.max_paint_us);
      com1_puts(" p95_us="); sm_put_u64(m.p95_paint_us);
      com1_puts(" cursor_max_us="); sm_put_u64(m.max_cursor_interval_us);
      com1_puts(" dropped="); sm_put_u64(m.dropped_frames);
      com1_puts(" blur_hits="); sm_put_u64(m.blur_cache_hits);
      com1_puts(" smp_tiles="); sm_put_u64(m.smp_tile_jobs);
      com1_puts(" degradation="); sm_put_u64(m.degradation_level);
      com1_puts(" avx2="); sm_put_u64(m.avx2_enabled);
      com1_puts(" pass=1\n");
      g_sm_result = 0;
      g_sm_step = SM_DONE;
      desktop_stop();
    }
    break;
  }
  case SM_DONE:
  default:
    break;
  }
}

int aguas_smoke_result(void) { return g_sm_result; }

#else
typedef int aguas_smoke_iso_unused;
#endif
