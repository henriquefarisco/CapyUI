/*
 * CapyAI graphical chat app (core window lifecycle, layout & interaction).
 */
#include "internal/capyai_chat_internal.h"
#include "gui/font.h"
#include "branding/capyos_icon_mask.h"

#ifdef CAPYOS_CAPYAI_GUI_ASYNC_SMOKE
#include "drivers/serial/serial_com1.h"
#include "kernel/worker.h"
static volatile uint32_t g_smoke_frames = 0u;
static uint32_t g_smoke_submit_frame = 0u;
static size_t g_smoke_pool_count = 0u;
static int g_smoke_active = 0;
static int g_smoke_phase = 0;

volatile uint32_t capyai_chat_smoke_frames_get(void) { return g_smoke_frames; }
uint32_t capyai_chat_smoke_submit_frame_get(void) { return g_smoke_submit_frame; }
int capyai_chat_smoke_active_get(void) { return g_smoke_active; }
#endif

#ifdef CAPYOS_FUNCTIONGEMMA_SMOKE
#ifndef CAPYOS_CAPYAI_GUI_ASYNC_SMOKE
#include "drivers/serial/serial_com1.h"
#endif
static int g_gui_plan_smoke = 0;
static uint32_t g_gui_plan_pumps = 0u;
static uint32_t g_gui_plan_preload_pumps = 0u;

void capyai_chat_gui_plan_smoke_arm(void) {
    g_gui_plan_smoke = 1;
    g_gui_plan_pumps = 0u;
    g_gui_plan_preload_pumps = 0u;
}
#endif

static struct capyai_chat_app g_chat;
static int g_chat_open = 0;
static uint64_t g_chat_generation = 0u;
static int g_saved_perms_valid = 0;
static char g_saved_username[USER_NAME_MAX];
static int g_saved_write = 0;
static int g_saved_delete = 0;
static int g_saved_system = 0;
#ifdef CAPYOS_HAVE_CAPYAI
static int g_async_ready = 0;
static struct capyai_async_response g_pump_response;
#endif

void capyai_chat_strlcpy(char *dst, const char *src, size_t size) {
    size_t i = 0u;
    if (!dst || size == 0u) return;
    for (; src && src[i] && i + 1u < size; ++i) dst[i] = src[i];
    dst[i] = '\0';
}

void capyai_chat_zero(void *p, size_t n) {
    uint8_t *b = (uint8_t *)p;
    for (size_t i = 0u; i < n; ++i) b[i] = 0;
}

int capyai_chat_streq(const char *a, const char *b) {
    size_t i = 0u;
    if (!a || !b) return 0;
    while (a[i] && b[i] && a[i] == b[i]) ++i;
    return a[i] == '\0' && b[i] == '\0';
}

static void chat_load_saved_perms(struct capyai_chat_app *app) {
    struct session_context *sess;
    if (!app) return;
    sess = kernel_desktop_shell_session();
    if (sess && sess->user.username[0]) {
        struct user_preferences prefs;
        user_preferences_set_defaults(&prefs);
        if (sess->user.home[0] && user_prefs_load(&sess->user, &prefs) > 0) {
            sess->prefs = prefs;
        } else if (g_saved_perms_valid &&
                   capyai_chat_streq(g_saved_username, sess->user.username)) {
            sess->prefs.capyai_allow_write = (uint8_t)(g_saved_write ? 1u : 0u);
            sess->prefs.capyai_allow_delete = (uint8_t)(g_saved_delete ? 1u : 0u);
            sess->prefs.capyai_allow_system = (uint8_t)(g_saved_system ? 1u : 0u);
        }
        app->allow_write = sess->prefs.capyai_allow_write ? 1 : 0;
        app->allow_delete = sess->prefs.capyai_allow_delete ? 1 : 0;
        app->allow_system = sess->prefs.capyai_allow_system ? 1 : 0;
        g_saved_perms_valid = 1;
        capyai_chat_strlcpy(g_saved_username, sess->user.username,
                            sizeof(g_saved_username));
        g_saved_write = app->allow_write;
        g_saved_delete = app->allow_delete;
        g_saved_system = app->allow_system;
        return;
    }
    if (g_saved_perms_valid && g_saved_username[0] == '\0') {
        app->allow_write = g_saved_write;
        app->allow_delete = g_saved_delete;
        app->allow_system = g_saved_system;
    }
}

static void chat_save_perms(const struct capyai_chat_app *app) {
    struct session_context *sess;
    if (!app) return;
    sess = kernel_desktop_shell_session();
    g_saved_perms_valid = 1;
    g_saved_write = app->allow_write ? 1 : 0;
    g_saved_delete = app->allow_delete ? 1 : 0;
    g_saved_system = app->allow_system ? 1 : 0;
    capyai_chat_strlcpy(
        g_saved_username,
        (sess && sess->user.username[0]) ? sess->user.username : "",
        sizeof(g_saved_username));
    if (sess) {
        sess->prefs.capyai_allow_write = (uint8_t)g_saved_write;
        sess->prefs.capyai_allow_delete = (uint8_t)g_saved_delete;
        sess->prefs.capyai_allow_system = (uint8_t)g_saved_system;
        if (sess->user.username[0] && sess->user.home[0]) {
            (void)user_prefs_save_capyai_perms(&sess->user, g_saved_write,
                                               g_saved_delete, g_saved_system);
        }
    }
}

static void chat_fill(struct gui_surface *s, int32_t x, int32_t y,
                      int32_t w, int32_t h, uint32_t color) {
    if (!s || !s->pixels) return;
    for (int32_t row = 0; row < h; ++row) {
        int32_t py = y + row;
        uint32_t *line;
        if (py < 0 || (uint32_t)py >= s->height) continue;
        line = (uint32_t *)((uint8_t *)s->pixels + (uint32_t)py * s->pitch);
        for (int32_t col = 0; col < w; ++col) {
            int32_t px = x + col;
            if (px < 0 || (uint32_t)px >= s->width) continue;
            line[px] = color;
        }
    }
}

static void chat_draw_capy(struct gui_surface *s, int32_t x0, int32_t y0,
                           uint32_t step, uint32_t color) {
    uint32_t oy, ox;
    if (step == 0u) step = 1u;
    for (oy = 0u; oy < CAPYOS_ICON_H / step; ++oy) {
        for (ox = 0u; ox < CAPYOS_ICON_W / step; ++ox) {
            uint32_t mx = ox * step;
            uint32_t my = oy * step;
            uint8_t byte = capyos_icon_mask[my * CAPYOS_ICON_STRIDE + (mx >> 3)];
            if (byte & (uint8_t)(0x80u >> (mx & 7u))) {
                chat_fill(s, x0 + (int32_t)ox, y0 + (int32_t)oy, 1, 1, color);
            }
        }
    }
}

static void chat_button_rect(struct gui_window *win, int idx,
                             int32_t *bx, int32_t *by, int32_t *bw, int32_t *bh) {
    int32_t w = (int32_t)win->frame.width;
    int32_t avail = w - CHAT_PAD * 4;
    int32_t bwid = avail / 3;
    *by = CHAT_BTN_TOP;
    *bh = CHAT_BTN_H;
    *bw = bwid;
    *bx = CHAT_PAD + idx * (bwid + CHAT_PAD);
}

static void chat_draw_outline(struct gui_surface *s, int32_t bx, int32_t by,
                              int32_t bw, int32_t bh, uint32_t border) {
    chat_fill(s, bx, by, bw, 1, border);
    chat_fill(s, bx, by + bh - 1, bw, 1, border);
    chat_fill(s, bx, by, 1, bh, border);
    chat_fill(s, bx + bw - 1, by, 1, bh, border);
}

static void capyai_chat_paint(struct gui_window *win) {
    struct capyai_chat_app *app = (struct capyai_chat_app *)win->user_data;
    struct gui_surface *s = &win->surface;
    const struct font *f = font_default();
    const struct gui_theme_palette *th = compositor_theme();
    int32_t w = (int32_t)win->frame.width;
    int32_t h = (int32_t)win->frame.height;
    int32_t conv_top, conv_bottom, y, visible, first, i, idx;
    uint32_t bg, fg, accent, muted, border, hdr_text;
    static const char *const labels[3] = {"Escrita", "Deletar", "Sistema"};
    int on[3];
    if (!app || !s || !s->pixels || !f || !th) return;

    bg = th->window_bg;
    fg = th->text;
    accent = th->accent;
    muted = th->text_muted;
    border = th->window_border;
    hdr_text = th->accent_text;

    chat_fill(s, 0, 0, w, h, bg);
    chat_fill(s, 0, 0, w, CHAT_HEADER_H, accent);
    chat_draw_capy(s, CHAT_PAD, 6, 3u, hdr_text);
    font_draw_string(s, f, CHAT_PAD + 40, 8, "CapyAI", hdr_text);
    font_draw_string(s, f, CHAT_PAD + 40, 24, "assistente do sistema", hdr_text);

    on[0] = app->allow_write;
    on[1] = app->allow_delete;
    on[2] = app->allow_system;
    for (idx = 0; idx < 3; ++idx) {
        int32_t bx, by, bw, bh;
        chat_button_rect(win, idx, &bx, &by, &bw, &bh);
        if (on[idx]) {
            chat_fill(s, bx, by, bw, bh, accent);
            font_draw_string(s, f, bx + 8, by + 6, labels[idx], hdr_text);
        } else {
            chat_fill(s, bx, by, bw, bh, bg);
            chat_draw_outline(s, bx, by, bw, bh, border);
            font_draw_string(s, f, bx + 8, by + 6, labels[idx], muted);
        }
    }

    conv_top = CHAT_BTN_TOP + CHAT_BTN_H + CHAT_PAD;
    conv_bottom = h - CHAT_INPUT_H - CHAT_PAD;
    if (app->awaiting_plan_confirm) conv_bottom -= (CHAT_BTN_H + 6);
    visible = (conv_bottom - conv_top) / CHAT_LINE_H;
    if (visible < 1) visible = 1;
    first = app->msg_count > visible ? app->msg_count - visible : 0;
    y = conv_top;
    for (i = first; i < app->msg_count; ++i) {
        const struct capyai_chat_msg *m = &app->msgs[i];
        uint32_t col = (m->role == CAPYAI_CHAT_ROLE_USER) ? accent
                     : (m->role == CAPYAI_CHAT_ROLE_SYSTEM) ? muted : fg;
        const char *prefix = (m->role == CAPYAI_CHAT_ROLE_USER) ? "voce: "
                           : (m->role == CAPYAI_CHAT_ROLE_SYSTEM) ? "" : "capyai: ";
        font_draw_string(s, f, CHAT_PAD, y, prefix, muted);
        font_draw_string(s, f, CHAT_PAD + (int32_t)(6 * 8), y, m->text, col);
        y += CHAT_LINE_H;
    }

    if (app->awaiting_plan_confirm) {
        static const char *const plan_labels[2] = {"Confirmar", "Cancelar"};
        for (idx = 0; idx < 2; ++idx) {
            int32_t bx, by, bw, bh;
            capyai_chat_confirm_rect(win, idx, &bx, &by, &bw, &bh);
            if (idx == 0) {
                chat_fill(s, bx, by, bw, bh, accent);
                font_draw_string(s, f, bx + 8, by + 6, plan_labels[idx], hdr_text);
            } else {
                chat_fill(s, bx, by, bw, bh, bg);
                chat_draw_outline(s, bx, by, bw, bh, border);
                font_draw_string(s, f, bx + 8, by + 6, plan_labels[idx], fg);
            }
        }
    }

    {
        int32_t iy = h - CHAT_INPUT_H - 2;
        chat_fill(s, CHAT_PAD, iy, w - CHAT_PAD * 2, CHAT_INPUT_H, bg);
        chat_fill(s, CHAT_PAD, iy, w - CHAT_PAD * 2, 1, border);
        font_draw_string(s, f, CHAT_PAD + 2, iy + 5, "> ", accent);
        font_draw_string(s, f, CHAT_PAD + 2 + 16, iy + 5,
                         app->input_len ? app->input : "(digite e Enter)",
                         app->input_len ? fg : muted);
    }
}

void capyai_chat_add_msg(struct capyai_chat_app *app, uint8_t role,
                         const char *text) {
    struct capyai_chat_msg *m;
    if (app->msg_count >= CAPYAI_CHAT_MAX_MSGS) {
        int i;
        for (i = 1; i < app->msg_count; ++i) app->msgs[i - 1] = app->msgs[i];
        app->msg_count--;
    }
    m = &app->msgs[app->msg_count++];
    m->role = role;
    capyai_chat_strlcpy(m->text, text, sizeof(m->text));
}

static void chat_submit(struct capyai_chat_app *app) {
    if (!app || app->input_len == 0) return;
    capyai_chat_add_msg(app, CAPYAI_CHAT_ROLE_USER, app->input);
    capyai_chat_plan_submit(app);
    app->input[0] = '\0';
    app->input_len = 0;
}

#ifdef CAPYOS_FUNCTIONGEMMA_SMOKE
static void gui_plan_smoke_submit_intent(void) {
    static const char seq_intent[] =
        "Crie a pasta projetos, crie projetos/resumo.txt com \"entrega pronta\" e abra o editor";
    size_t k = 0u;
    for (; seq_intent[k] && k + 1u < sizeof(g_chat.input); ++k) {
        g_chat.input[k] = seq_intent[k];
    }
    g_chat.input[k] = '\0';
    g_chat.input_len = (int)k;
    chat_submit(&g_chat);
}

static void gui_plan_smoke_u32_append(char *dst, size_t cap, size_t *len,
                                      uint32_t value) {
    char tmp[12];
    int n = 0;
    if (value == 0u) {
        if (*len + 1u < cap) dst[(*len)++] = '0';
        dst[*len] = '\0';
        return;
    }
    while (value > 0u && n < (int)sizeof(tmp)) {
        tmp[n++] = (char)('0' + (value % 10u));
        value /= 10u;
    }
    while (n > 0 && *len + 1u < cap) dst[(*len)++] = tmp[--n];
    dst[*len] = '\0';
}

static void gui_plan_smoke_log_finish(int ok) {
    char line[128];
    size_t len = 0u;
    static const char p1[] = "[capyai-gui-plan-smoke] preload_pumps=";
    static const char p2[] = " total_pumps=";
    for (size_t i = 0u; p1[i] && len + 1u < sizeof(line); ++i)
        line[len++] = p1[i];
    gui_plan_smoke_u32_append(line, sizeof(line), &len,
                              g_gui_plan_preload_pumps);
    for (size_t i = 0u; p2[i] && len + 1u < sizeof(line); ++i)
        line[len++] = p2[i];
    gui_plan_smoke_u32_append(line, sizeof(line), &len, g_gui_plan_pumps);
    if (len + 1u < sizeof(line)) line[len++] = '\n';
    line[len] = '\0';
    com1_puts(line);
    com1_puts(ok ? "[capyai-gui-plan-smoke] TaskPlan v1 3-step verified OK\n"
                 : "[capyai-gui-plan-smoke] exec FAIL\n");
    g_gui_plan_smoke = 0;
    desktop_stop();
}
#endif

int capyai_chat_runtime_init(void) {
#ifdef CAPYOS_HAVE_CAPYAI
    if (g_async_ready) return 0;
    if (capyai_async_init() != CAPYAI_ASYNC_OK) return -1;
    g_async_ready = 1;
    return 0;
#else
    return -1;
#endif
}

int capyai_chat_runtime_is_ready(void) {
#ifdef CAPYOS_HAVE_CAPYAI
    return g_async_ready;
#else
    return 0;
#endif
}

int capyai_chat_busy(void) {
#ifdef CAPYOS_HAVE_CAPYAI
    return g_async_ready ? capyai_async_busy() : 0;
#else
    return 0;
#endif
}

#ifdef CAPYOS_CAPYAI_GUI_ASYNC_SMOKE
static void capyai_chat_smoke_fail(const char *stage) {
    com1_puts("[smoke-diag] capyai-gui-async fail stage=");
    com1_puts(stage ? stage : "unknown");
    com1_puts("\n");
    com1_puts("[smoke] capyai-gui-async FAIL\n");
    g_smoke_active = 0;
    desktop_stop();
}

static void capyai_chat_smoke_finish(int passed) {
    if (!passed) {
        capyai_chat_smoke_fail("finish");
        return;
    }
    com1_puts("[smoke] capyai-gui-async ready\n");
    g_smoke_active = 0;
    desktop_stop();
}

void capyai_chat_smoke_note_frame(void) {
    if (g_smoke_active && g_smoke_frames != UINT32_MAX) g_smoke_frames++;
}

int capyai_chat_smoke_start(void) {
    static const char intent[] = "listar arquivos";
    size_t i;
    int32_t bx = 0, by = 0, bw = 0, bh = 0;
    if (capyai_chat_runtime_is_ready() != 0) {
        capyai_chat_smoke_fail("start:already_ready");
        return -1;
    }
    if (capyai_chat_open() != 0 || capyai_chat_runtime_is_ready() != 1 ||
        !g_chat.window) {
        capyai_chat_smoke_fail("start:open");
        return -1;
    }
    chat_button_rect(g_chat.window, 0, &bx, &by, &bw, &bh);
    g_chat.window->on_mouse(g_chat.window, bx + 2, by + 2, 1u);
    chat_button_rect(g_chat.window, 1, &bx, &by, &bw, &bh);
    g_chat.window->on_mouse(g_chat.window, bx + 2, by + 2, 1u);
    if (!g_chat.allow_write || !g_chat.allow_delete || g_chat.allow_system) {
        capyai_chat_smoke_fail("start:perms");
        return -1;
    }
    g_smoke_frames = 0u;
    g_smoke_submit_frame = 0u;
    g_smoke_pool_count = worker_pool_count();
    g_smoke_phase = 0;
    g_smoke_active = 1;
    for (i = 0u; intent[i] && i + 1u < sizeof(g_chat.input); ++i) {
        g_chat.input[i] = intent[i];
    }
    g_chat.input[i] = '\0';
    g_chat.input_len = (int)i;
    chat_submit(&g_chat);
    g_smoke_submit_frame = g_smoke_frames;
    if (!g_chat.pending || g_chat.job_id == 0u ||
        !g_chat.allow_write || !g_chat.allow_delete) {
        capyai_chat_smoke_fail("start:submit");
        return -1;
    }
    com1_puts("[smoke] capyai-gui-async begin\n");
    return 0;
}
#endif

void capyai_chat_pump(void) {
#ifdef CAPYOS_HAVE_CAPYAI
    struct capyai_async_response *response = &g_pump_response;
    char submitted_intent[CAPYAI_CHAT_INPUT_MAX];
    uint64_t job_id;
    int poll_rc;
    uint32_t resp_mode, resp_status, resp_steps, resp_task_status;
    uint8_t resp_has_plan;
    if (!g_async_ready) return;
#ifdef CAPYOS_FUNCTIONGEMMA_SMOKE
    if (g_gui_plan_smoke > 0 && g_gui_plan_pumps != UINT32_MAX) {
        g_gui_plan_pumps++;
    }
#endif
    if (!g_chat.pending || g_chat.job_id == 0u) {
        if (capyai_chat_dispatch_in_use() && !capyai_async_busy()) {
            capyai_chat_dispatch_reset();
        }
        return;
    }
    job_id = g_chat.job_id;
    capyai_chat_zero(response, sizeof(*response));
    poll_rc = capyai_async_poll(job_id, response);
    if (poll_rc == 0) return;

    capyai_chat_dispatch_reset();
    capyai_chat_strlcpy(submitted_intent, g_chat.pending_intent,
                        sizeof(submitted_intent));
    g_chat.pending = 0;
    g_chat.job_id = 0u;
    g_chat.pending_intent[0] = '\0';
    if (poll_rc > 0 && (!g_chat_open || !g_chat.window ||
                        response->client_generation != g_chat.generation)) {
        return;
    }
    if (!g_chat_open || !g_chat.window) return;
    resp_mode = response->mode;
    resp_status = (uint32_t)response->status;
    resp_has_plan = response->has_plan_proposal;
    resp_steps = response->proposal.step_count;
    resp_task_status = response->proposal.task_meta.status;
    capyai_chat_plan_handle_completion(&g_chat, poll_rc, submitted_intent,
                                       response);
    compositor_invalidate(g_chat.window->id);
#ifdef CAPYOS_CAPYAI_GUI_ASYNC_SMOKE
    if (g_smoke_active) {
        if (resp_mode == CAPYAI_ASYNC_MODE_PRELOAD_MODEL) return;
        if (g_smoke_phase == 0) {
            static const char seq_intent[] =
                "Crie a pasta projetos, crie projetos/resumo.txt com \"entrega pronta\" e abra o editor";
            size_t k = 0u;
            if (resp_status != CAPYAI_ASYNC_DONE ||
                (uint32_t)(g_smoke_frames - g_smoke_submit_frame) < 3u) {
                capyai_chat_smoke_fail(resp_status != CAPYAI_ASYNC_DONE
                                           ? "phase0:status"
                                           : "phase0:frames");
                return;
            }
            g_smoke_phase = 1;
            for (; seq_intent[k] && k + 1u < sizeof(g_chat.input); ++k) {
                g_chat.input[k] = seq_intent[k];
            }
            g_chat.input[k] = '\0';
            g_chat.input_len = (int)k;
            g_smoke_submit_frame = g_smoke_frames;
            chat_submit(&g_chat);
            if (!g_chat.pending || g_chat.job_id == 0u) {
                capyai_chat_smoke_fail("phase0:submit_seq");
            }
            return;
        }
        {
            int passed = resp_status == CAPYAI_ASYNC_DONE &&
                         resp_has_plan &&
                         resp_steps == 3u &&
                         g_chat.awaiting_plan_confirm == 1u;
            uint64_t previous_generation = g_chat.generation;
            int round;
            const char *fail_stage = NULL;
            if (!passed) {
                if (resp_status != CAPYAI_ASYNC_DONE) fail_stage = "phase1:status";
                else if (!resp_has_plan) fail_stage = "phase1:no_plan";
                else if (resp_steps != 3u) fail_stage = "phase1:steps";
                else fail_stage = "phase1:awaiting";
            }
            if (passed) {
                int32_t bx = 0, by = 0, bw = 0, bh = 0;
                capyai_chat_confirm_rect(g_chat.window, 1, &bx, &by, &bw, &bh);
                g_chat.window->on_mouse(g_chat.window, bx + 2, by + 2, 1u);
                if (g_chat.awaiting_plan_confirm) {
                    passed = 0;
                    fail_stage = "cancel:still_awaiting";
                }
            }
            for (round = 0; passed && round < 4; ++round) {
                uint32_t window_id = g_chat.window ? g_chat.window->id : 0u;
                if (window_id == 0u) {
                    passed = 0;
                    fail_stage = "reopen:no_win";
                    break;
                }
                compositor_destroy_window(window_id);
                if (g_chat.window != NULL || capyai_chat_open() != 0 ||
                    g_chat.generation <= previous_generation ||
                    !g_chat.allow_write || !g_chat.allow_delete ||
                    g_chat.allow_system) {
                    passed = 0;
                    fail_stage = "reopen:state";
                    break;
                }
                previous_generation = g_chat.generation;
            }
            if (passed && worker_pool_count() != g_smoke_pool_count) {
                passed = 0;
                fail_stage = "pool:count";
            }
            if (!passed) {
                capyai_chat_smoke_fail(fail_stage);
                return;
            }
            capyai_chat_smoke_finish(1);
        }
    }
#endif
#ifdef CAPYOS_FUNCTIONGEMMA_SMOKE
    if (g_gui_plan_smoke > 0) {
        if (g_gui_plan_smoke == 1 &&
            resp_mode == CAPYAI_ASYNC_MODE_PRELOAD_MODEL) {
            if (resp_status != CAPYAI_ASYNC_DONE) {
                com1_puts("[capyai-gui-plan-smoke] preload FAIL\n");
                g_gui_plan_smoke = 0;
                desktop_stop();
                return;
            }
            g_gui_plan_preload_pumps = g_gui_plan_pumps;
            gui_plan_smoke_submit_intent();
            g_gui_plan_smoke = 2;
            com1_puts("[capyai-gui-plan-smoke] stage=1->2\n");
            if (!g_chat.pending || g_chat.job_id == 0u) {
                gui_plan_smoke_log_finish(0);
            }
            return;
        }
        if (g_gui_plan_smoke == 2) {
            int32_t bx = 0, by = 0, bw = 0, bh = 0;
            if (resp_status != CAPYAI_ASYNC_DONE ||
                !resp_has_plan ||
                resp_steps != 3u ||
                !g_chat.awaiting_plan_confirm) {
                gui_plan_smoke_log_finish(0);
                return;
            }
            capyai_chat_confirm_rect(g_chat.window, 0, &bx, &by, &bw, &bh);
            g_chat.window->on_mouse(g_chat.window, bx + 2, by + 2, 1u);
            g_gui_plan_smoke = 3;
            com1_puts("[capyai-gui-plan-smoke] stage=2->3\n");
            if (!g_chat.pending || g_chat.job_id == 0u ||
                g_chat.awaiting_plan_confirm) {
                gui_plan_smoke_log_finish(0);
            }
            return;
        }
        if (g_gui_plan_smoke == 3) {
            int ok = resp_status == CAPYAI_ASYNC_DONE &&
                     resp_task_status == CAPYAI_TASK_VERIFIED &&
                     !g_chat.awaiting_plan_confirm &&
                     g_gui_plan_preload_pumps >= 1u;
            if (g_chat.window) compositor_destroy_window(g_chat.window->id);
            gui_plan_smoke_log_finish(ok);
            return;
        }
    }
#else
    (void)resp_mode;
    (void)resp_status;
    (void)resp_has_plan;
    (void)resp_steps;
    (void)resp_task_status;
#endif
#endif
}

static void capyai_chat_window_key(struct gui_window *win, uint32_t keycode,
                                   uint8_t mods) {
    struct capyai_chat_app *app = (struct capyai_chat_app *)win->user_data;
    char ch;
    (void)mods;
    if (!app) return;
    ch = (keycode < 0x80u) ? (char)keycode : 0;
    if (ch == '\n' || ch == '\r') {
        chat_submit(app);
    } else if (ch == 0x08 || ch == 0x7F) {
        if (app->input_len > 0) app->input[--app->input_len] = '\0';
    } else if (ch >= 32 && ch < 127) {
        if (app->input_len + 1 < CAPYAI_CHAT_INPUT_MAX) {
            app->input[app->input_len++] = ch;
            app->input[app->input_len] = '\0';
        }
    } else {
        return;
    }
    compositor_invalidate(win->id);
}

static void capyai_chat_window_mouse(struct gui_window *win, int32_t x,
                                     int32_t y, uint8_t btns) {
    struct capyai_chat_app *app = (struct capyai_chat_app *)win->user_data;
    int idx;
    if (!app || !(btns & 1u)) return;
    for (idx = 0; idx < 3; ++idx) {
        int32_t bx, by, bw, bh;
        chat_button_rect(win, idx, &bx, &by, &bw, &bh);
        if (x >= bx && x < bx + bw && y >= by && y < by + bh) {
            if (idx == 0) app->allow_write = !app->allow_write;
            else if (idx == 1) app->allow_delete = !app->allow_delete;
            else app->allow_system = !app->allow_system;
            chat_save_perms(app);
            compositor_invalidate(win->id);
            return;
        }
    }
    if (app->awaiting_plan_confirm) {
        for (idx = 0; idx < 2; ++idx) {
            int32_t bx, by, bw, bh;
            capyai_chat_confirm_rect(win, idx, &bx, &by, &bw, &bh);
            if (x >= bx && x < bx + bw && y >= by && y < by + bh) {
                capyai_chat_plan_confirm(app, idx == 0 ? 1 : 0);
                compositor_invalidate(win->id);
                return;
            }
        }
    }
}

static void capyai_chat_on_close(struct gui_window *win) {
#ifdef CAPYOS_HAVE_FUNCTIONGEMMA
    capyai_fg_window_closed();
#endif
    (void)win;
#ifdef CAPYOS_HAVE_CAPYAI
    if (g_chat.job_id != 0u) (void)capyai_async_detach(g_chat.job_id);
#endif
    capyai_chat_clear_pending_plan(&g_chat);
    g_chat.window = NULL;
    g_chat_open = 0;
    g_chat.pending = 0;
    g_chat.job_id = 0u;
    g_chat.generation = 0u;
}

int capyai_chat_open(void) {
    uint8_t scale = compositor_ui_scale();
    if (g_chat_open && g_chat.window) {
        compositor_show_window(g_chat.window->id);
        compositor_focus_window(g_chat.window->id);
        return 0;
    }
    capyai_chat_zero(&g_chat, sizeof(g_chat));
    chat_load_saved_perms(&g_chat);
    g_chat_generation++;
    if (g_chat_generation == 0u) g_chat_generation++;
    g_chat.generation = g_chat_generation;
    g_chat.window = compositor_create_window("CapyAI", 140, 90,
                                             520u + 120u * (scale - 1u),
                                             400u + 100u * (scale - 1u));
    if (!g_chat.window) return -1;
#ifdef CAPYOS_HAVE_FUNCTIONGEMMA
    capyai_fg_window_opened();
#endif
    g_chat.window->user_data = &g_chat;
    g_chat.window->on_paint = capyai_chat_paint;
    g_chat.window->on_key = capyai_chat_window_key;
    g_chat.window->on_mouse = capyai_chat_window_mouse;
    g_chat.window->on_close = capyai_chat_on_close;
    capyai_chat_add_msg(&g_chat, CAPYAI_CHAT_ROLE_SYSTEM,
                        "Ola! Escreva um pedido e tecle Enter.");
    capyai_chat_add_msg(&g_chat, CAPYAI_CHAT_ROLE_SYSTEM,
                        "Permissoes selecionadas ficam salvas automaticamente.");
    if (capyai_chat_runtime_init() != 0) {
        capyai_chat_add_msg(&g_chat, CAPYAI_CHAT_ROLE_SYSTEM,
                            "Worker assincrono indisponivel nesta build.");
    } else {
        capyai_chat_maybe_preload(&g_chat);
    }
    compositor_show_window(g_chat.window->id);
    compositor_focus_window(g_chat.window->id);
    g_chat_open = 1;
#ifdef CAPYOS_FUNCTIONGEMMA_SMOKE
    if (g_gui_plan_smoke == 1) {
        int32_t bx = 0, by = 0, bw = 0, bh = 0;
        chat_button_rect(g_chat.window, 0, &bx, &by, &bw, &bh);
        if (!g_chat.allow_write) {
            g_chat.window->on_mouse(g_chat.window, bx + 2, by + 2, 1u);
        }
        if (!g_chat.pending) {
            gui_plan_smoke_submit_intent();
            g_gui_plan_smoke = 2;
        }
    }
#endif
    return 0;
}
