#include "gui/desktop_runtime.h"
#include "gui/desktop.h"
#include "apps/capyai_chat.h"
#include "arch/x86_64/framebuffer_console.h"
#include "drivers/input/mouse.h"
#include "drivers/input/keyboard_layout.h"
#include "drivers/timer/pit.h"
#include "drivers/acpi/acpi.h"
#include "fs/block.h"
#include "fs/buffer.h"
#include "fs/vfs.h"
#include "auth/session.h"
#include "arch/x86_64/kernel_shell_dispatch.h"
#include "arch/x86_64/kernel_runtime_control.h"
#include "arch/x86_64/interrupts.h"
#include "arch/x86_64/platform_timer.h"
#include "arch/x86_64/timebase.h"
#include "kernel/container.h"
#include "kernel/process.h"
#include "kernel/scheduler.h"
#include "kernel/task.h"
#include "apps/task_manager.h"
#ifdef CAPYOS_DESKTOP_LOAD_SMOKE
#include "kernel/scheduler_work.h"
#endif
#include "net/stack.h"
#include "services/capyai_system_actions.h"
#include "audio/audio_service.h"
#include "apps/media_player.h"
#ifdef CAPYOS_MEDIA_PLAYER_SMOKE
#include "kernel/log/klog.h"
#endif
#ifdef CAPYOS_ANTIFREEZE_SMOKE
#include "kernel/antifreeze_smoke.h"
#endif
#include <stddef.h>

static struct task *g_desktop_task = (struct task *)0;
static struct desktop_session g_desktop;
static uint64_t g_last_cursor_yield_us = 0;

void desktop_pump_foreground_cursor(void) {
  struct mouse_state ms;
  /* Use elapsed time even when IRQ delivery is deferred by a syscall. */
  uint64_t now = x64_timebase_now_us();
  if (now - g_last_cursor_yield_us < 2000u) return;
  g_last_cursor_yield_us = now;
  mouse_ps2_poll();
  mouse_get_state(&ms);
  if (compositor_cursor_needs_render(ms.x, ms.y)) {
    compositor_render_cursor(ms.x, ms.y);
    g_desktop.cursor_x = ms.x;
    g_desktop.cursor_y = ms.y;
    g_desktop.cursor_valid = 1;
  }
}

static void desktop_poll_audio(void) {
  /* Share a deadline across fast frames and paint bands. The worker and
   * timer continue to service audio independently. */
  static uint64_t last_audio_us;
  uint64_t now = x64_timebase_now_us();
  if (now - last_audio_us >= 2000u) {
    last_audio_us = now;
    audio_service_poll();
  }
}

static void desktop_render_service(void) {
  desktop_poll_audio();
  desktop_pump_foreground_cursor();
}

static void desktop_net_yield(void) {
  /* Network operations may run on the CapyAI worker. Only the foreground
   * desktop task is allowed to touch the compositor; workers yield back and
   * let the next normal frame refresh the cursor. */
  if (task_current() != g_desktop_task) {
    if (scheduler_running() && task_current() &&
        !scheduler_preempt_disabled()) {
      /* A blocking socket syscall arrives with IF=0. If the desktop is
       * asleep, a plain yield cannot deliver the tick that wakes it. Let
       * timers/input run at the network stack's explicit wait boundary. */
      uint64_t flags;
      __asm__ volatile("pushfq; popq %0; sti; nop; cli" : "=r"(flags)
                       :: "memory");
      task_yield();
      if (flags & 0x200u) __asm__ volatile("sti" ::: "memory");
    }
    return;
  }
  desktop_pump_foreground_cursor();
}

static void desktop_io_yield(void) {
  if (task_current() != g_desktop_task) {
    if (scheduler_running() && task_current() &&
        !scheduler_preempt_disabled()) {
      task_yield();
    }
    return;
  }
  desktop_pump_foreground_cursor();
  if (scheduler_running() && !scheduler_preempt_disabled()) {
    task_yield();
  }
}

static void desktop_present_initial_frame(struct desktop_session *ds) {
  struct mouse_state ms;
  if (!ds) return;
  compositor_invalidate_all();
  compositor_render();
  mouse_get_state(&ms);
  compositor_render_cursor(ms.x, ms.y);
  ds->cursor_valid = 1;
  ds->cursor_x = ms.x;
  ds->cursor_y = ms.y;
}

static int g_desktop_active = 0;
static struct shell_context *g_desktop_shell_ctx = NULL;
static volatile int g_desktop_shell_dispatch_busy = 0;
static int g_desktop_stop_pending = 0;
static int g_reboot_requested = 0;
static int g_shutdown_requested = 0;
static int g_capyai_launch_pending = 0;
static int g_desktop_gui_session_smoke_announced = 0;
static int g_desktop_mouse_events_smoke_announced = 0;
/* Blocked-state diagnostic emitted at most once per gate, only after the
 * boot has stabilized (DESKTOP_SMOKE_DIAG_DELAY_ITERATIONS main-loop
 * iterations). Gives the external smoke operator a serial breadcrumb
 * pointing at the first persistent blocker without spamming the log. */
#define DESKTOP_SMOKE_DIAG_DELAY_ITERATIONS 1000u
static int g_desktop_gui_session_smoke_diag_emitted = 0;
static int g_desktop_mouse_events_smoke_diag_emitted = 0;
static uint32_t g_desktop_smoke_diag_iter_count = 0;

int desktop_is_active(void) { return g_desktop_active; }

int kernel_desktop_dispatch_shell_command_scoped(
    struct shell_context *ctx, char *line, int *out_rc, int wait_if_busy,
    shell_output_write_fn write_cb, shell_output_putc_fn putc_cb,
    shell_output_clear_fn clear_cb) {
  struct session_context *previous_session = NULL;
  struct session_context *desktop_session = NULL;
  int handled = 0;
  if (!line) return DESKTOP_SHELL_DISPATCH_UNKNOWN;
  if (!ctx) ctx = g_desktop_shell_ctx;
  if (!ctx) return DESKTOP_SHELL_DISPATCH_UNKNOWN;
  desktop_session = shell_context_session(ctx);
  if (!desktop_session) return DESKTOP_SHELL_DISPATCH_UNKNOWN;

  while (__sync_lock_test_and_set(&g_desktop_shell_dispatch_busy, 1)) {
    if (!wait_if_busy) return DESKTOP_SHELL_DISPATCH_BUSY;
    task_yield();
  }

  previous_session = session_active();
  session_set_active(desktop_session);
  shell_set_output_callbacks(write_cb, putc_cb);
  shell_set_clear_callback(clear_cb);
  handled = x64_kernel_try_shell_command_result(ctx, 1, line, out_rc);
  shell_set_output_callbacks(NULL, NULL);
  shell_set_clear_callback(NULL);
  session_set_active(previous_session);
  __sync_lock_release(&g_desktop_shell_dispatch_busy);
  return handled ? DESKTOP_SHELL_DISPATCH_HANDLED
                 : DESKTOP_SHELL_DISPATCH_UNKNOWN;
}

int kernel_desktop_run_session_operation_scoped(
    struct shell_context *ctx, desktop_session_operation_fn operation,
    void *operation_ctx, int wait_if_busy, int *out_rc) {
  struct session_context *previous_session = NULL;
  struct session_context *operation_session = NULL;
  int rc;
  if (!operation) return DESKTOP_SHELL_DISPATCH_UNKNOWN;
  if (!ctx) ctx = g_desktop_shell_ctx;
  if (!ctx) return DESKTOP_SHELL_DISPATCH_UNKNOWN;
  operation_session = shell_context_session(ctx);
  if (!operation_session) return DESKTOP_SHELL_DISPATCH_UNKNOWN;

  while (__sync_lock_test_and_set(&g_desktop_shell_dispatch_busy, 1)) {
    if (!wait_if_busy) return DESKTOP_SHELL_DISPATCH_BUSY;
    task_yield();
  }
  previous_session = session_active();
  session_set_active(operation_session);
  rc = operation(operation_ctx);
  session_set_active(previous_session);
  __sync_lock_release(&g_desktop_shell_dispatch_busy);
  if (out_rc) *out_rc = rc;
  return DESKTOP_SHELL_DISPATCH_HANDLED;
}

int kernel_desktop_dispatch_shell_command_result(char *line, int *out_rc) {
  return kernel_desktop_dispatch_shell_command_scoped(
      NULL, line, out_rc, 0, NULL, NULL, NULL) ==
         DESKTOP_SHELL_DISPATCH_HANDLED;
}

int kernel_desktop_dispatch_shell_command(char *line) {
  return kernel_desktop_dispatch_shell_command_result(line, (int *)0);
}

int desktop_launch_capyai(void) {
  struct gui_window *win;
  if (!g_desktop_active) {
    g_capyai_launch_pending = 1;
    return 0;
  }
  if (capyai_chat_open() != 0) {
    if (g_desktop.active_terminal) {
      terminal_write_string(g_desktop.active_terminal,
                            "\n[capyai] falha ao alocar a janela; "
                            "memoria grafica insuficiente.\n");
      compositor_invalidate(g_desktop.active_terminal->window->id);
    }
    return -1;
  }
  win = compositor_focused_window();
  if (win && win->id) {
    taskbar_add_window(&g_desktop.taskbar, win->id, "CapyAI");
    taskbar_set_focused(&g_desktop.taskbar, win->id);
  }
  return 0;
}

struct session_context *kernel_desktop_shell_session(void) {
  if (!g_desktop_shell_ctx) return NULL;
  return shell_context_session(g_desktop_shell_ctx);
}

static int desktop_path_within_home(const char *path, const char *home) {
  size_t i = 0u;
  if (!path || !home || home[0] != '/' || home[1] == '\0') return 0;
  while (home[i] && path[i] == home[i]) ++i;
  if (home[i] != '\0') return 0;
  return path[i] == '\0' || path[i] == '/';
}

int kernel_desktop_shell_snapshot(struct shell_context *out_ctx,
                                  struct session_context *out_session) {
  struct session_context *source;
  if (!out_ctx || !out_session || !g_desktop_shell_ctx) return -1;
  source = shell_context_session(g_desktop_shell_ctx);
  if (!source) return -1;
  *out_session = *source;
  if (out_session->user.home[0] == '/' && out_session->user.home[1] != '\0' &&
      !desktop_path_within_home(out_session->cwd, out_session->user.home)) {
    size_t i = 0u;
    for (; out_session->user.home[i] && i + 1u < sizeof(out_session->cwd); ++i)
      out_session->cwd[i] = out_session->user.home[i];
    out_session->cwd[i] = '\0';
  }
  /* The worker only needs the authorization principal, cwd and preferences.
   * Never retain password-verifier material in the service-owned snapshot. */
  for (size_t i = 0u; i < sizeof(out_session->user.salt); ++i)
    out_session->user.salt[i] = 0u;
  for (size_t i = 0u; i < sizeof(out_session->user.hash); ++i)
    out_session->user.hash[i] = 0u;
  out_session->user.algo_id = 0u;
  out_session->user.algo_t_cost = 0u;
  out_session->user.algo_m_cost = 0u;
  shell_context_init(out_ctx, out_session,
                     shell_context_settings(g_desktop_shell_ctx));
  return 0;
}

int kernel_desktop_shell_should_logout(void) {
  if (!g_desktop_shell_ctx) return 0;
  return shell_context_should_logout(g_desktop_shell_ctx);
}

int kernel_desktop_shell_should_stop(void) {
  if (!g_desktop_shell_ctx) return 0;
  return !shell_context_running(g_desktop_shell_ctx) ||
         shell_context_should_logout(g_desktop_shell_ctx);
}

void desktop_stop(void) {
  if (g_desktop_active) {
    if (capyai_chat_busy()) {
      g_desktop_stop_pending = 1;
    } else {
      g_desktop_active = 0;
    }
  }
}

int desktop_request_logout(void) {
  /* desktop_stop() alone returns control to the command dispatcher with the
   * authenticated shell still alive, exposing the text shell. Marking the
   * owning shell context for logout makes login_runtime reset the session and
   * render the login screen as soon as desktop_runtime_start() returns. */
  if (!g_desktop_active || !g_desktop_shell_ctx) return -1;
  shell_request_logout(g_desktop_shell_ctx);
  desktop_stop();
  return 0;
}

int desktop_open_terminal_window(void) {
  if (!g_desktop_active) return -1;
  desktop_open_terminal(&g_desktop);
  return compositor_find_window_by_title("Terminal") ? 0 : -1;
}

static void sync_and_flush_desktop(void) {
  struct super_block *root = vfs_root();
  if (root && root->bdev)
    buffer_cache_sync(root->bdev);
}

void kernel_request_reboot(void) {
  g_reboot_requested = 1;
}

void kernel_request_shutdown(void) {
  g_shutdown_requested = 1;
}

int desktop_request_reboot(void) {
  if (!g_desktop_active) return -1;
  g_shutdown_requested = 0;
  kernel_request_reboot();
  desktop_stop();
  return 0;
}

int desktop_request_shutdown(void) {
  if (!g_desktop_active) return -1;
  g_reboot_requested = 0;
  kernel_request_shutdown();
  desktop_stop();
  return 0;
}

static inline void desktop_idle_wait_cpu(void) {
  uint64_t start = pit_ticks();
  uint32_t spins = 0;
  while (pit_ticks() == start && spins++ < 1024u) {
    if (mouse_pending()) break;
    __asm__ volatile("pause");
  }
}

static inline void desktop_frame_delay(void) {
  if (scheduler_can_sleep_current()) {
    task_sleep(1);
    return;
  }
  if (!mouse_pending()) desktop_idle_wait_cpu();
}

static void desktop_scheduler_entry(void *arg) {
  (void)arg;
  for (;;) task_yield();
}

static int desktop_scheduler_adopt_current(void) {
  if (task_current()) {
    g_desktop_task = task_current();
    scheduler_set_running(1);
    return 0;
  }
  if (!g_desktop_task) {
    g_desktop_task = task_create_kernel("desktop-main",
                                        desktop_scheduler_entry,
                                        (void *)0);
    if (!g_desktop_task) return -1;
    scheduler_add(g_desktop_task);
  }
  g_desktop_task->state = TASK_STATE_RUNNING;
  task_set_current(g_desktop_task);
  scheduler_set_running(1);
  return 0;
}

static void desktop_gui_session_smoke_emit_once(void) {
  struct desktop_session_smoke_readiness readiness;
  struct desktop_gui_session_smoke_gate gate;
  if (g_desktop_gui_session_smoke_announced) return;
  if (desktop_session_smoke_readiness_snapshot(&g_desktop, &readiness) != 1) {
    return;
  }
  if (desktop_gui_session_smoke_gate_from_readiness(&readiness, &gate) != 1) {
    return;
  }
  if (!gate.smoke_ready) return;
  fbcon_print(desktop_gui_session_smoke_marker());
  fbcon_print("\n");
  g_desktop_gui_session_smoke_announced = 1;
}

static void desktop_mouse_events_smoke_emit_once(void) {
  struct desktop_session_smoke_readiness readiness;
  struct desktop_mouse_events_smoke_gate gate;
  if (g_desktop_mouse_events_smoke_announced) return;
  if (desktop_session_smoke_readiness_snapshot(&g_desktop, &readiness) != 1) {
    return;
  }
  if (desktop_mouse_events_smoke_gate_from_readiness(&readiness, &gate) != 1) {
    return;
  }
  if (!gate.smoke_ready) return;
  fbcon_print(desktop_mouse_events_smoke_marker());
  fbcon_print("\n");
  g_desktop_mouse_events_smoke_announced = 1;
}

/*
 * Blocked-state diagnostics for external smoke operators.
 *
 * Each gate has a matching "blocked diagnostic" emitter that runs on the
 * main loop alongside the ready marker emitter. When the boot has
 * passed DESKTOP_SMOKE_DIAG_DELAY_ITERATIONS iterations and the gate
 * is still not ready, we emit exactly ONE line of the form:
 *
 *   [smoke-diag] gui-session blocked: <first_blocker_name>
 *   [smoke-diag] mouse-events blocked: <first_blocker_name>
 *
 * The `[smoke-diag]` prefix is deliberately distinct from `[smoke]` so
 * the official smoke parser's substring matching on the mandatory
 * markers cannot collide. This is observability only and does not
 * change any gate logic or change which markers are mandatory.
 *
 * Bounded total messages: at most 2 (one per gate) over the entire
 * desktop runtime lifetime, so the serial log is never flooded.
 */
static void desktop_gui_session_smoke_emit_blocked_diagnostic_once(void) {
  struct desktop_session_smoke_readiness readiness;
  struct desktop_gui_session_smoke_gate gate;
  if (g_desktop_gui_session_smoke_announced) return;
  if (g_desktop_gui_session_smoke_diag_emitted) return;
  if (g_desktop_smoke_diag_iter_count < DESKTOP_SMOKE_DIAG_DELAY_ITERATIONS) return;
  if (desktop_session_smoke_readiness_snapshot(&g_desktop, &readiness) != 1) return;
  if (desktop_gui_session_smoke_gate_from_readiness(&readiness, &gate) != 1) return;
  if (gate.smoke_ready) return;
  fbcon_print("[smoke-diag] gui-session blocked: ");
  fbcon_print(gate.first_blocker_name ? gate.first_blocker_name : "unknown");
  fbcon_print("\n");
  g_desktop_gui_session_smoke_diag_emitted = 1;
}

static void desktop_mouse_events_smoke_emit_blocked_diagnostic_once(void) {
  struct desktop_session_smoke_readiness readiness;
  struct desktop_mouse_events_smoke_gate gate;
  if (g_desktop_mouse_events_smoke_announced) return;
  if (g_desktop_mouse_events_smoke_diag_emitted) return;
  if (g_desktop_smoke_diag_iter_count < DESKTOP_SMOKE_DIAG_DELAY_ITERATIONS) return;
  if (desktop_session_smoke_readiness_snapshot(&g_desktop, &readiness) != 1) return;
  if (desktop_mouse_events_smoke_gate_from_readiness(&readiness, &gate) != 1) return;
  if (gate.smoke_ready) return;
  fbcon_print("[smoke-diag] mouse-events blocked: ");
  fbcon_print(gate.first_blocker_name ? gate.first_blocker_name : "unknown");
  fbcon_print("\n");
  g_desktop_mouse_events_smoke_diag_emitted = 1;
}

int desktop_runtime_start(struct shell_context *ctx) {
  struct session_context *previous_session = session_active();
  uint64_t entry_flags;
  int audio_runtime_ready;
  int timer_ready;
  enum task_priority saved_priority = TASK_PRIORITY_NORMAL;
  __asm__ volatile("pushfq; popq %0" : "=r"(entry_flags));
  if (g_desktop_active) { fbcon_print("Desktop already running.\n"); return 0; }
  uint32_t *fb = kernel_desktop_get_fb();
  uint32_t w = kernel_desktop_get_width();
  uint32_t h = kernel_desktop_get_height();
  uint32_t pitch = kernel_desktop_get_pitch();
  if (!fb || w == 0 || h == 0) { fbcon_print("Error: no framebuffer.\n"); return -1; }

  fbcon_set_visual_muted(1);
  mouse_ps2_init();
  g_desktop_gui_session_smoke_announced = 0;
  g_desktop_mouse_events_smoke_announced = 0;
  g_desktop_gui_session_smoke_diag_emitted = 0;
  g_desktop_mouse_events_smoke_diag_emitted = 0;
  g_desktop_smoke_diag_iter_count = 0;
  g_desktop_stop_pending = 0;
  g_desktop_shell_ctx = ctx;
  if (ctx && shell_context_session(ctx)) {
    session_set_active(shell_context_session(ctx));
  }
  desktop_init(&g_desktop, fb, w, h, pitch, ctx ? ctx->settings : NULL);
  desktop_open_terminal(&g_desktop);
  if (desktop_scheduler_adopt_current() != 0) {
    fbcon_set_visual_muted(0);
    fbcon_print("Error: desktop scheduler unavailable.\n");
    desktop_shutdown(&g_desktop);
    g_desktop_shell_ctx = NULL;
    session_set_active(previous_session);
    return -1;
  }
  saved_priority = g_desktop_task->priority;
  g_desktop_task->priority = TASK_PRIORITY_HIGH;
  g_desktop_task->qos_tier = CAPY_TIER_DESKTOP_INTERACTIVE;
  if (ctx && shell_context_session(ctx)) {
    session_set_active(shell_context_session(ctx));
  }
  audio_runtime_ready = audio_service_start_worker() == 0;
  if (!audio_runtime_ready)
    fbcon_print("Audio disabled: native timer/worker unavailable.\n");
  timer_ready = audio_runtime_ready || (x64_platform_timer_start_scheduler() == 0);
  /* CapyAI worker/model runtime stays uninitialized until the user opens CapyAI. */
  compositor_set_service_hook(desktop_render_service);
  net_stack_set_yield_hook(desktop_net_yield);
  block_device_set_yield_hook(desktop_io_yield);
  scheduler_preempt_disable();
  desktop_present_initial_frame(&g_desktop);
  scheduler_preempt_enable();
  fbcon_set_visual_muted(1);
  fbcon_print("[desktop] session started\n");
  g_desktop_active = 1;
  /* Boot may enter with IF=0. The native timer, IDT, foreground task and
   * audio worker are now ready; do not depend on a first voluntary task
   * switch to accidentally enable the timer. Restore caller IF on return. */
  if (timer_ready) x64_interrupts_enable();
  if (g_capyai_launch_pending) {
    g_capyai_launch_pending = 0;
    (void)desktop_launch_capyai();
  }
#ifdef CAPYOS_CAPYAI_GUI_ASYNC_SMOKE
  (void)capyai_chat_smoke_start();
#endif
#ifdef CAPYOS_ANTIFREEZE_SMOKE
  antifreeze_smoke_start();
#elif defined(CAPYOS_COMPOSITOR_V2_SMOKE)
  /* Compositor v2 visual & 60 FPS telemetry smoke drives frames inside the loop. */
#elif defined(CAPYOS_MEDIA_PLAYER_SMOKE)
  (void)media_player_smoke_start();
#endif
#ifdef CAPYOS_DESKTOP_LOAD_SMOKE
  extern int desktop_smoke_open_all_apps(void (*between_apps)(void));
  scheduler_work_smoke_desktop_start();
  scheduler_preempt_disable();
  int launched = desktop_smoke_open_all_apps(desktop_pump_foreground_cursor);
  scheduler_preempt_enable();
  fbcon_print(launched == 0 ? "[desktop-load] launched 10 menu apps\n"
                           : "[desktop-load] fail missing menu window\n");
  scheduler_work_smoke_desktop_phase(DESKTOP_LOAD_LAUNCH);
#endif

  /* Small state machine to distinguish a bare ESC press (exit desktop)
   * from a VT100 arrow-key escape sequence (ESC [ A/B/C/D).
   * escape_state: 0 = idle, 1 = saw ESC, 2 = saw ESC+[ */
  int escape_state = 0;
  uint32_t csi_param = 0u;
  int csi_has_digit = 0;
  uint64_t last_frame_us = 0;

  while (g_desktop_active) {
    /* Bound device polling to 1 kHz even under continuous pointer motion.
     * Give runnable clients the BSP between samples, outside the frame guard. */
    uint64_t now_us = x64_timebase_now_us();
    if (last_frame_us && now_us - last_frame_us < 1000u) {
      task_yield();
      __asm__ volatile("pause");
      continue;
    }
    last_frame_us = now_us;
    char ch = 0;
    int had_activity = 0;

    /* Etapa 7 / Slice 7.5 (alpha.309/CapyUI 2.23.1): cada frame do desktop
     * e uma unidade atomica de escalonamento. Com o scheduler preemptivo
     * default (policy PRIORITY, APIC 100Hz) e um processo grafico ring-3
     * vivo (capygfx via kernel_spawn_capygfx_desktop), o tick podia
     * preemptar esta task NO MEIO de desktop_run_frame/compositor_render;
     * o capygfx entao mutava a tabela de janelas/surfaces/damage por
     * syscall (ou o reaper de zumbis do tick destruia janelas em contexto
     * de IRQ) e, ao retomar a varredura, o compositor lia estado
     * inconsistente -- o travamento de campo do VMware ("tela toda azul":
     * so o wallpaper pintado, frame nunca completa). O guard adia APENAS
     * preempcao por quantum + reaping durante o corpo do frame; os pontos
     * voluntarios (task_yield/task_sleep logo abaixo) continuam sendo os
     * unicos lugares onde o capygfx roda -- sempre entre frames, com o
     * compositor quiescente. IRQs continuam habilitados (input nao perde
     * eventos; so a troca de contexto e adiada). */
    /* Background work includes synchronous encrypted storage I/O. Keep it
     * outside the compositor guard so the dedicated audio pump can preempt
     * it. The compositor is quiescent here, as at the existing frame yield. */
#ifdef CAPYOS_MEDIA_PLAYER_SMOKE
    if (g_desktop_smoke_diag_iter_count < 2u) klog(KLOG_INFO, "[audio-ui] before background");
#endif
    x64_kernel_runtime_poll_background();
    (void)process_reap_orphans();
#ifdef CAPYOS_DESKTOP_LOAD_SMOKE
    scheduler_work_smoke_desktop_phase(DESKTOP_LOAD_BACKGROUND);
#endif
#ifdef CAPYOS_MEDIA_PLAYER_SMOKE
    if (g_desktop_smoke_diag_iter_count < 2u) klog(KLOG_INFO, "[audio-ui] after background");
#endif
    scheduler_preempt_disable();
    /* Same owner as media-player actions; acknowledge HDA completions even
     * without input/window damage. This is cooperative, never IRQ work. */
    desktop_poll_audio();
    media_player_poll();

    /* A key-repeat or serial input burst must leave time for mouse and paint. */
    for (unsigned keys = 0; keys < 32 && kernel_input_trygetc(&ch); ++keys) {
      had_activity = 1;
      if (escape_state == 2) {
        if (ch >= '0' && ch <= '9') {
          csi_param = csi_param * 10u + (uint32_t)(ch - '0');
          csi_has_digit = 1;
          continue;
        }
        escape_state = 0;
        if (ch == '~' && csi_has_digit) {
          switch (csi_param) {
            case 1u: desktop_handle_input(&g_desktop, KEY_HOME, 0); break;
            case 2u: desktop_handle_input(&g_desktop, KEY_INSERT, 0); break;
            case 3u: desktop_handle_input(&g_desktop, KEY_DELETE, 0); break;
            case 4u: desktop_handle_input(&g_desktop, KEY_END, 0); break;
            case 5u: desktop_handle_input(&g_desktop, KEY_PGUP, 0); break;
            case 6u: desktop_handle_input(&g_desktop, KEY_PGDN, 0); break;
            case 11u: case 12u: case 13u: case 14u: case 15u:
              desktop_handle_input(&g_desktop, KEY_F1 + csi_param - 11u, 0);
              break;
            case 17u: case 18u: case 19u: case 20u: case 21u:
              desktop_handle_input(&g_desktop, KEY_F6 + csi_param - 17u, 0);
              break;
            case 23u: case 24u:
              desktop_handle_input(&g_desktop, KEY_F11 + csi_param - 23u, 0);
              break;
            case 90u: desktop_handle_input(&g_desktop, KEY_SUPER, 0); break;
            case 91u:
              fbcon_print("[desktop] CTRL+ALT+F1 fallback requested\n");
              desktop_stop();
              break;
            case 92u: /* KEY_FORCE_QUIT (Ctrl+Alt+Esc, CSI 92~) */ {
              struct gui_window *focused = compositor_focused_window();
              uint32_t focused_pid = focused ? focused->gfx_owner_pid : 0u;
              if (container_force_kill_unresponsive_or_focused(focused_pid) == 0) {
                fbcon_print("[desktop] Ctrl+Alt+Esc Force-Quit terminated container\n");
              } else {
                task_manager_open_view(TASK_MANAGER_VIEW_CONTAINERS);
              }
              break;
            }
            case 93u: desktop_handle_input(&g_desktop, KEY_SEARCH, 0); break;
            case 94u: desktop_handle_input(&g_desktop, KEY_WORKSPACES, 0); break;
            case 95u: desktop_handle_input(&g_desktop, KEY_ALT_TAB, 0); break;
            case 96u: desktop_handle_input(&g_desktop, KEY_CLOSE_WIN, 0); break;
            default: break;
          }
        } else {
          switch (ch) {
            case 'A': desktop_handle_input(&g_desktop, KEY_UP, 0); break;
            case 'B': desktop_handle_input(&g_desktop, KEY_DOWN, 0); break;
            case 'C': desktop_handle_input(&g_desktop, KEY_RIGHT, 0); break;
            case 'D': desktop_handle_input(&g_desktop, KEY_LEFT, 0); break;
            case 'H': desktop_handle_input(&g_desktop, KEY_HOME, 0); break;
            case 'F': desktop_handle_input(&g_desktop, KEY_END, 0); break;
            default: break;
          }
        }
        csi_param = 0u;
        csi_has_digit = 0;
        continue;
      }
      if (escape_state == 1) {
        escape_state = 0;
        csi_param = 0u;
        csi_has_digit = 0;
        if (ch == '[') { escape_state = 2; continue; }
        /* Non-sequence char after ESC: dispatch as normal input */
        desktop_handle_input(&g_desktop, (uint32_t)(uint8_t)ch, ch);
        continue;
      }
      if (ch == 0x1B) { escape_state = 1; csi_param = 0u; csi_has_digit = 0; continue; }
      desktop_handle_input(&g_desktop, (uint32_t)(uint8_t)ch, ch);
    }
    if (escape_state == 1) {
      /* Give arrow-key escape sequences a brief window to arrive.
       * PS/2 scan codes and serial VT100 sequences may split the
       * ESC [ <letter> triplet across poll cycles. */
      int esc_resolved = 0;
      char esc_next = 0;
      for (int retry = 0; retry < 64 && !esc_resolved; retry++) {
        if (kernel_input_trygetc(&esc_next)) {
          if (esc_next == '[') { escape_state = 2; esc_resolved = 1; }
          else { escape_state = 0; esc_resolved = 2; }
        }
        if (!esc_resolved) __asm__ volatile("pause");
      }
      if (!esc_resolved) {
        escape_state = 0;
        desktop_handle_input(&g_desktop, 0x1Bu, 0x1B);
        had_activity = 1;
      } else if (esc_resolved == 2) {
        desktop_handle_input(&g_desktop, 0x1Bu, 0x1B);
        desktop_handle_input(&g_desktop, (uint32_t)(uint8_t)esc_next, esc_next);
        had_activity = 1;
      }
    }
    if (g_desktop_active) {
      /* App open/close requested by a CapyAI worker is executed only here,
       * on the desktop task and inside the compositor's frame guard. This
       * keeps workers away from mutable window state while still allowing
       * them to wait for a bounded, observable result. */
      if (capyai_system_actions_pump() > 0) had_activity = 1;
#ifdef CAPYOS_DESKTOP_LOAD_SMOKE
      scheduler_work_smoke_desktop_phase(DESKTOP_LOAD_INPUT);
#endif
#ifdef CAPYOS_ANTIFREEZE_SMOKE
      uint64_t af_paint_t0 = x64_timebase_now_us();
      if (desktop_run_frame(&g_desktop)) had_activity = 1;
      antifreeze_smoke_frame(x64_timebase_now_us() - af_paint_t0);
      had_activity = 1;
#elif defined(CAPYOS_COMPOSITOR_V2_SMOKE)
      extern void aguas_smoke_tick(struct desktop_session *ds);
      if (desktop_run_frame(&g_desktop)) had_activity = 1;
      aguas_smoke_tick(&g_desktop);
      had_activity = 1;
#else
      if (desktop_run_frame(&g_desktop)) had_activity = 1;
#endif
#ifdef CAPYOS_DESKTOP_LOAD_SMOKE
      scheduler_work_smoke_desktop_phase(DESKTOP_LOAD_PAINT);
#endif
#if defined(CAPYOS_MEDIA_PLAYER_SMOKE) && !defined(CAPYOS_ANTIFREEZE_SMOKE) && !defined(CAPYOS_COMPOSITOR_V2_SMOKE)
      media_player_smoke_note_frame();
#endif
#ifdef CAPYOS_DESKTOP_LOAD_SMOKE
      if (media_player_smoke_result() == 0 && scheduler_work_smoke_desktop_done())
        desktop_stop();
#endif
#ifdef CAPYOS_CAPYAI_GUI_ASYNC_SMOKE
      capyai_chat_smoke_note_frame();
#endif
      if (g_desktop_smoke_diag_iter_count < DESKTOP_SMOKE_DIAG_DELAY_ITERATIONS) {
        g_desktop_smoke_diag_iter_count++;
      }
      desktop_gui_session_smoke_emit_once();
      desktop_mouse_events_smoke_emit_once();
      desktop_gui_session_smoke_emit_blocked_diagnostic_once();
      desktop_mouse_events_smoke_emit_blocked_diagnostic_once();
    }
    /* Fim da secao atomica do frame: daqui ate o topo do proximo frame o
     * scheduler volta a poder preemptar/reapear -- task_yield e o ponto
     * canonico onde o capygfx (e qualquer outra task) roda. */
    scheduler_preempt_enable();
    /* CapyAI submission happens inside on_key, but execution is deliberately
     * deferred until after the frame guard is released. */
    capyai_chat_pump();
    if (g_desktop_stop_pending && !capyai_chat_busy()) {
      g_desktop_stop_pending = 0;
      g_desktop_active = 0;
    }
    if (!g_desktop_active) break;
    task_yield();
    if (!had_activity && !mouse_pending() && !compositor_needs_render()) {
      desktop_frame_delay();
    }
#ifdef CAPYOS_DESKTOP_LOAD_SMOKE
    scheduler_work_smoke_desktop_phase(DESKTOP_LOAD_OTHER_TASKS);
#endif
  }

#ifdef CAPYOS_DESKTOP_LOAD_SMOKE
  scheduler_work_smoke_desktop_stop();
#endif
  desktop_shutdown(&g_desktop);
  block_device_set_yield_hook((void *)0);
  net_stack_set_yield_hook((void *)0);
  if (g_desktop_task) {
    g_desktop_task->priority = saved_priority;
  }
  int keep_gui_muted = (ctx && shell_context_should_logout(ctx) &&
                        !g_reboot_requested && !g_shutdown_requested)
                           ? 1
                           : 0;
  if (!keep_gui_muted) {
    fbcon_set_visual_muted(0);
  }
  fbcon_print("[desktop] session stopped\n");
  g_desktop_active = 0;
  g_desktop_stop_pending = 0;
  g_desktop_shell_ctx = NULL;
  session_set_active(previous_session);

  if (!keep_gui_muted) {
    fbcon_clear_view();
  }

  if (g_reboot_requested) {
    g_reboot_requested = 0;
    sync_and_flush_desktop();
    fbcon_print("Rebooting...\n");
    acpi_reboot();
  }
  if (g_shutdown_requested) {
    g_shutdown_requested = 0;
    sync_and_flush_desktop();
    fbcon_print("Shutting down...\n");
    acpi_shutdown();
  }

  if (!(entry_flags & (1u << 9))) x64_interrupts_disable();
  return 0;
}

#ifdef CAPYOS_CAPYAI_GUI_ASYNC_SMOKE
int desktop_capyai_gui_async_smoke_run(void) {
  struct session_context session;
  struct shell_context shell;
  session_reset(&session);
  shell_context_init(&shell, &session, NULL);
  return desktop_runtime_start(&shell);
}
#endif
#ifdef CAPYOS_MEDIA_PLAYER_SMOKE
int desktop_media_player_smoke_run(void) {
  struct session_context session;
  struct shell_context shell;
  session_reset(&session);
  shell_context_init(&shell, &session, NULL);
  if (desktop_runtime_start(&shell) != 0) return -1;
#ifdef CAPYOS_ANTIFREEZE_SMOKE
  return antifreeze_smoke_result();
#elif defined(CAPYOS_COMPOSITOR_V2_SMOKE)
  extern int aguas_smoke_result(void);
  return aguas_smoke_result();
#else
  return media_player_smoke_result();
#endif
}
#endif
