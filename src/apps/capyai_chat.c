/*
 * CapyAI graphical chat app (core window lifecycle, layout & interaction).
 */
#include "internal/capyai_chat_internal.h"
#include "gui/compositor_assets_ids.h"
#include "gui/compositor_v2.h"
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
static int g_chat_open = 0, g_saved_perms_valid = 0;
static uint64_t g_chat_generation = 0u;
static char g_saved_username[USER_NAME_MAX];
static int g_saved_write = 0, g_saved_delete = 0, g_saved_system = 0;
static int g_chat_hover = -1, g_chat_press = -1, g_chat_scroll = 0; /* 0..2 perms, 3..4 confirm, 5 send */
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
    if (!app) return;
    struct session_context *sess = kernel_desktop_shell_session();
    if (sess && sess->user.username[0]) {
        struct user_preferences prefs;
        user_preferences_set_defaults(&prefs);
        if (sess->user.home[0] && user_prefs_load(&sess->user, &prefs) > 0) {
            sess->prefs = prefs;
        } else if (g_saved_perms_valid && capyai_chat_streq(g_saved_username, sess->user.username)) {
            sess->prefs.capyai_allow_write = (uint8_t)(g_saved_write ? 1u : 0u);
            sess->prefs.capyai_allow_delete = (uint8_t)(g_saved_delete ? 1u : 0u);
            sess->prefs.capyai_allow_system = (uint8_t)(g_saved_system ? 1u : 0u);
        }
        app->allow_write = sess->prefs.capyai_allow_write ? 1 : 0;
        app->allow_delete = sess->prefs.capyai_allow_delete ? 1 : 0;
        app->allow_system = sess->prefs.capyai_allow_system ? 1 : 0;
        g_saved_perms_valid = 1;
        capyai_chat_strlcpy(g_saved_username, sess->user.username, sizeof(g_saved_username));
        g_saved_write = app->allow_write; g_saved_delete = app->allow_delete; g_saved_system = app->allow_system;
        return;
    }
    if (g_saved_perms_valid && g_saved_username[0] == '\0') {
        app->allow_write = g_saved_write; app->allow_delete = g_saved_delete; app->allow_system = g_saved_system;
    }
}

static void chat_save_perms(const struct capyai_chat_app *app) {
    if (!app) return;
    struct session_context *sess = kernel_desktop_shell_session();
    g_saved_perms_valid = 1;
    g_saved_write = app->allow_write ? 1 : 0;
    g_saved_delete = app->allow_delete ? 1 : 0;
    g_saved_system = app->allow_system ? 1 : 0;
    capyai_chat_strlcpy(g_saved_username, (sess && sess->user.username[0]) ? sess->user.username : "",
                        sizeof(g_saved_username));
    if (sess) {
        sess->prefs.capyai_allow_write = (uint8_t)g_saved_write;
        sess->prefs.capyai_allow_delete = (uint8_t)g_saved_delete;
        sess->prefs.capyai_allow_system = (uint8_t)g_saved_system;
        if (sess->user.username[0] && sess->user.home[0])
            (void)user_prefs_save_capyai_perms(&sess->user, g_saved_write, g_saved_delete, g_saved_system);
    }
}

static int chat_is_aguas(void) { return comp2_theme()->shell_mode == CAPY_SHELL_AGUAS; }

static void chat_fill(struct gui_surface *s, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color) {
    if (!s || !s->pixels || w <= 0 || h <= 0) return;
    struct gui_rect r = {x, y, (uint32_t)w, (uint32_t)h};
    comp2_fill_rect_alpha(s, NULL, &r, color, 255u);
}

static void chat_draw_capy(struct gui_surface *s, int32_t x0, int32_t y0, uint32_t step, uint32_t color) {
    if (step == 0u) step = 1u;
    for (uint32_t oy = 0u; oy < CAPYOS_ICON_H / step; ++oy) {
        for (uint32_t ox = 0u; ox < CAPYOS_ICON_W / step; ++ox) {
            uint32_t mx = ox * step, my = oy * step;
            if (capyos_icon_mask[my * CAPYOS_ICON_STRIDE + (mx >> 3)] & (uint8_t)(0x80u >> (mx & 7u)))
                chat_fill(s, x0 + (int32_t)ox, y0 + (int32_t)oy, 1, 1, color);
        }
    }
}

static void chat_button_rect(struct gui_window *win, int idx, int32_t *bx, int32_t *by, int32_t *bw, int32_t *bh) {
    int32_t w = (int32_t)win->frame.width;
    if (chat_is_aguas()) {
        int32_t inner = w - 34, seg = inner / 3;
        *by = 69; *bh = 30;
        *bw = (idx == 2) ? (inner - seg * 2) : seg;
        *bx = 17 + idx * seg;
        return;
    }
    int32_t bwid = (w - CHAT_PAD * 4) / 3;
    *by = CHAT_BTN_TOP; *bh = CHAT_BTN_H; *bw = bwid;
    *bx = CHAT_PAD + idx * (bwid + CHAT_PAD);
}

static void chat_send_rect(struct gui_window *win, const struct capyai_chat_app *app, struct gui_rect *out) {
    int32_t w = (int32_t)win->frame.width, h = (int32_t)win->frame.height;
    if (app && app->awaiting_plan_confirm) { out->x = w - 40; out->y = h - 26; out->width = 22u; out->height = 20u; }
    else { out->x = w - 51; out->y = h - 49; out->width = 32u; out->height = 32u; }
}

static int chat_hit_aguas(struct gui_window *win, const struct capyai_chat_app *app, int32_t x, int32_t y) {
    struct gui_rect sr;
    for (int i = 0; i < 3; ++i) {
        int32_t bx, by, bw, bh; chat_button_rect(win, i, &bx, &by, &bw, &bh);
        if (x >= bx && x < bx + bw && y >= by && y < by + bh) return i;
    }
    if (app && app->awaiting_plan_confirm) {
        for (int i = 0; i < 2; ++i) {
            int32_t bx, by, bw, bh; capyai_chat_confirm_rect(win, i, &bx, &by, &bw, &bh);
            if (x >= bx && x < bx + bw && y >= by && y < by + bh) return 3 + i;
        }
    }
    chat_send_rect(win, app, &sr);
    if (x >= sr.x && x < sr.x + (int32_t)sr.width && y >= sr.y && y < sr.y + (int32_t)sr.height) return 5;
    return -1;
}

static int chat_str_has(const char *hay, const char *needle) {
    for (size_t i = 0u; hay && hay[i]; ++i) {
        size_t j = 0u;
        while (needle[j] && hay[i + j] == needle[j]) ++j;
        if (!needle[j]) return 1;
    }
    return 0;
}

static int chat_wrap_text(const char *src, uint32_t max_w, char lines[4][CAPYAI_CHAT_MSG_MAX], int start_row) {
    int n = start_row;
    size_t pos = 0u;
    while (src && src[pos] && n < 4) {
        while (src[pos] == ' ') ++pos;
        if (!src[pos]) break;
        size_t len = 0u, sp = 0u;
        char buf[CAPYAI_CHAT_MSG_MAX];
        while (src[pos + len] && len + 1u < CAPYAI_CHAT_MSG_MAX) {
            buf[len] = src[pos + len]; buf[len + 1u] = '\0';
            if (src[pos + len] == ' ') sp = len;
            if (comp2_measure_text(CAPY_FONT_BODY, buf) > max_w && len > 0u) break;
            ++len;
        }
        if (src[pos + len] && sp > 0u) len = sp;
        if (len == 0u) len = 1u;
        for (size_t k = 0u; k < len; ++k) lines[n][k] = src[pos + k];
        lines[n++][len] = '\0';
        pos += len;
    }
    return n;
}

static int chat_msg_lines(const struct capyai_chat_app *app, int idx, int merge_w,
                          uint32_t max_w, char lines[4][CAPYAI_CHAT_MSG_MAX]) {
    int nl = chat_wrap_text(app->msgs[idx].text, max_w, lines, 0);
    if (idx == 0 && merge_w && nl < 4) nl = chat_wrap_text(app->msgs[1].text, max_w, lines, nl);
    return nl < 1 ? 1 : nl;
}

static void chat_paint_aguas(struct gui_window *win, struct capyai_chat_app *app) {
    struct gui_surface *s = &win->surface;
    int32_t w = (int32_t)s->width, h = (int32_t)s->height;
    uint32_t lh = comp2_text_line_height(CAPY_FONT_BODY);
    static const char *const plabels[3] = {"Escrita", "Deletar", "Sistema"};
    static const uint16_t picons[3] = {CAPY_ICON_BRUSH, CAPY_ICON_TRASH, CAPY_ICON_SHIELD};
    int on[3] = {app->allow_write, app->allow_delete, app->allow_system};
    lh = lh < 17u ? 18u : (lh + 2u);

    /* 1. Dark-emerald glass canvas (#0A222E) + Header (#186256 -> #0E3538) */
    struct gui_rect full = {0, 0, (uint32_t)w, (uint32_t)h}, hdr = {0, 0, (uint32_t)w, 58u}, hsep = {0, 57, (uint32_t)w, 1u};
    comp2_fill_rect_alpha(s, NULL, &full, 0x000A222Eu, 255u);
    comp2_fill_rounded_rect_vgrad(s, NULL, &hdr, 0u, 0x00186256u, 0x000E3538u, 255u);
    comp2_fill_rect_alpha(s, NULL, &hsep, 0x00244E57u, 220u);
    comp2_draw_icon(s, NULL, 14, 11, 36u, CAPY_ICON_CAPYBARA, 0x00D8FBF0u, 255u);
    comp2_draw_text(s, NULL, 58, 10, CAPY_FONT_HEADING, "CapyAI", 0x00F4FCFAu, 255u);
    comp2_draw_text(s, NULL, 58, 33, CAPY_FONT_CAPTION, "Assistente do sistema", 0x00A4D5CAu, 255u);
    if (app->pending) {
        const char *st = "Processando...";
        uint32_t pw = comp2_measure_text(CAPY_FONT_CAPTION, st) + 26u;
        struct gui_rect pill = {w - 14 - (int32_t)pw, 18, pw, 22u};
        comp2_fill_rounded_rect(s, NULL, &pill, 11u, 0x00134942u, 255u);
        comp2_stroke_rounded_rect(s, NULL, &pill, 11u, 1u, 0x0029C884u, 200u);
        comp2_draw_circle_aa(s, NULL, pill.x + 10, pill.y + 11, 3, 0x003AF59Eu, 255u);
        comp2_draw_text(s, NULL, pill.x + 18, pill.y + 4, CAPY_FONT_CAPTION, st, 0x00DCFBF0u, 255u);
    }

    /* 2. Segmented dark-glass permission pill bar (#152E38, r=13) */
    struct gui_rect bar = {14, 66, w > 28 ? (uint32_t)(w - 28) : 60u, 36u};
    comp2_fill_rounded_rect(s, NULL, &bar, 13u, 0x00152E38u, 255u);
    comp2_draw_glass_rim(s, NULL, &bar, 13u, 0x00335C6Au, 195u, 45u);
    for (int i = 0; i < 3; ++i) {
        int32_t bx, by, bw, bh; chat_button_rect(win, i, &bx, &by, &bw, &bh);
        struct gui_rect r = {bx, by, (uint32_t)bw, (uint32_t)bh};
        int hov = (g_chat_hover == i), prs = (g_chat_press == i);
        uint32_t fg = on[i] ? 0x00042417u : (hov ? 0x00F4FCFAu : 0x00DCEAE8u);
        if (on[i]) {
            comp2_fill_rounded_rect_vgrad(s, NULL, &r, 10u,
                prs ? 0x000FA85Cu : (hov ? 0x0024DE85u : 0x0016CF75u),
                prs ? 0x000A8C4Bu : (hov ? 0x0014C26Cu : 0x000DB260u), 255u);
            comp2_draw_glass_rim(s, NULL, &r, 10u, 0x0082FFBEu, 175u, 90u);
        } else {
            if (hov || prs) comp2_fill_rounded_rect(s, NULL, &r, 10u, prs ? 0x0010242Du : 0x001E404Du, 255u);
            if (i > 0 && !on[i - 1]) {
                struct gui_rect dv = {bx, by + 6, 1u, (uint32_t)(bh - 12)};
                comp2_fill_rect_alpha(s, NULL, &dv, 0x002A4B58u, 220u);
            }
        }
        int32_t cx = bx + (bw - (int32_t)(comp2_measure_text(CAPY_FONT_BODY, plabels[i]) + 20u)) / 2;
        if (cx < bx + 6) cx = bx + 6;
        comp2_draw_icon(s, NULL, cx, by + 7, 15u, picons[i], on[i] ? fg : 0x00B2D2CEu, 255u);
        comp2_draw_text(s, NULL, cx + 20, by + 6, CAPY_FONT_BODY, plabels[i], fg, 255u);
    }

    /* 3. Frosted chat bubbles (merges initial 2 welcome lines like image6.png) */
    int32_t top_y = 112, bot_y = app->awaiting_plan_confirm ? (h - CHAT_INPUT_H - CHAT_BTN_H - 12) : (h - 62);
    if (bot_y < top_y + 24) bot_y = top_y + 24;
    struct gui_rect clip = {0, top_y, (uint32_t)w, (uint32_t)(bot_y - top_y)};
    int merge_w = (app->msg_count >= 2 && app->msgs[0].role == CAPYAI_CHAT_ROLE_SYSTEM &&
                   app->msgs[1].role == CAPYAI_CHAT_ROLE_SYSTEM);
    int32_t max_bw = w - 72 > 140 ? w - 72 : 140, total_h = 0, item_cnt = 0;
    int item_start[CAPYAI_CHAT_MAX_MSGS], item_h[CAPYAI_CHAT_MAX_MSGS];
    char lines[4][CAPYAI_CHAT_MSG_MAX];
    for (int i = 0; i < app->msg_count; ++i) {
        item_start[item_cnt] = i;
        item_h[item_cnt] = chat_msg_lines(app, i, merge_w, (uint32_t)(max_bw - 24), lines) * (int32_t)lh + 18;
        total_h += item_h[item_cnt++] + 10;
        if (i == 0 && merge_w) ++i;
    }
    int32_t avail_h = bot_y - top_y, max_sc = total_h > avail_h ? (total_h - avail_h) : 0;
    if (g_chat_scroll < 0) g_chat_scroll = 0;
    if (g_chat_scroll > max_sc) g_chat_scroll = max_sc;
    for (int k = 0, y = (total_h > avail_h) ? (bot_y - total_h + g_chat_scroll) : (top_y + 4);
         k < item_cnt; y += item_h[k++] + 10) {
        int i = item_start[k], bh = item_h[k];
        if (y + bh < top_y || y > bot_y) continue;
        const struct capyai_chat_msg *m = &app->msgs[i];
        int nl = chat_msg_lines(app, i, merge_w, (uint32_t)(max_bw - 24), lines);
        uint32_t bw = 96u;
        for (int r = 0; r < nl; ++r) {
            uint32_t lw = comp2_measure_text(CAPY_FONT_BODY, lines[r]) + 26u;
            if (lw > bw) bw = lw;
        }
        if ((int32_t)bw > max_bw) bw = (uint32_t)max_bw;
        if (m->role == CAPYAI_CHAT_ROLE_USER) {
            struct gui_rect br = {w - 14 - (int32_t)bw, y, bw, (uint32_t)bh};
            comp2_fill_rounded_rect(s, &clip, &br, 12u, 0x00135E4Eu, 245u);
            comp2_stroke_rounded_rect(s, &clip, &br, 12u, 1u, 0x00268E78u, 200u);
            for (int r = 0; r < nl; ++r)
                comp2_draw_text(s, &clip, br.x + 13, br.y + 9 + r * (int32_t)lh, CAPY_FONT_BODY, lines[r], 0x00F2FBF8u, 255u);
        } else {
            int err = (m->role == CAPYAI_CHAT_ROLE_SYSTEM) && (chat_str_has(m->text, "Falha") ||
                      chat_str_has(m->text, "indispon") || chat_str_has(m->text, "descartada") || chat_str_has(m->text, "Sessao"));
            int busy = (m->role == CAPYAI_CHAT_ROLE_SYSTEM) &&
                       (chat_str_has(m->text, "Processando") || chat_str_has(m->text, "Executando"));
            struct gui_rect av = {14, y + 4, 28u, 28u}, br = {50, y, bw, (uint32_t)bh};
            comp2_fill_rounded_rect(s, &clip, &av, 8u, err ? 0x00421E28u : 0x00143E3Au, 255u);
            comp2_stroke_rounded_rect(s, &clip, &av, 8u, 1u, err ? 0x00A64454u : 0x002D7066u, 210u);
            comp2_draw_icon(s, &clip, av.x + 5, av.y + 5, 18u,
                            err ? CAPY_ICON_WARNING : (busy ? CAPY_ICON_SPARKLE : CAPY_ICON_CAPYBARA),
                            err ? 0x00FF8A94u : 0x006EF2C8u, 255u);
            comp2_fill_rounded_rect(s, &clip, &br, 12u, err ? 0x00351E27u : (busy ? 0x00193B44u : 0x00223B46u), 242u);
            comp2_stroke_rounded_rect(s, &clip, &br, 12u, 1u, err ? 0x009E4452u : (busy ? 0x00289878u : 0x00395D6Du), 195u);
            for (int r = 0; r < nl; ++r)
                comp2_draw_text(s, &clip, br.x + 13, br.y + 9 + r * (int32_t)lh, CAPY_FONT_BODY,
                                lines[r], err ? 0x00FFE6EAu : 0x00EAF5F8u, 255u);
        }
    }

    /* 4. Plan confirm buttons (exact capyai_chat_confirm_rect geometry) */
    if (app->awaiting_plan_confirm) {
        static const char *const pl[2] = {"Confirmar", "Cancelar"};
        for (int i = 0; i < 2; ++i) {
            int32_t bx, by, bw, bh; capyai_chat_confirm_rect(win, i, &bx, &by, &bw, &bh);
            struct gui_rect r = {bx, by, (uint32_t)bw, (uint32_t)bh};
            int hov = (g_chat_hover == 3 + i);
            if (i == 0) {
                comp2_fill_rounded_rect_vgrad(s, NULL, &r, 9u, hov ? 0x0024DE85u : 0x0016CF75u, hov ? 0x0014C26Cu : 0x000DB260u, 255u);
                comp2_draw_glass_rim(s, NULL, &r, 9u, 0x0082FFBEu, 170u, 80u);
                comp2_draw_icon(s, NULL, bx + 10, by + 6, 14u, CAPY_ICON_CHECK, 0x00042417u, 255u);
                comp2_draw_text(s, NULL, bx + 28, by + 5, CAPY_FONT_BODY, pl[0], 0x00042417u, 255u);
            } else {
                comp2_fill_rounded_rect(s, NULL, &r, 9u, hov ? 0x002A4452u : 0x001F3540u, 255u);
                comp2_stroke_rounded_rect(s, NULL, &r, 9u, 1u, 0x00446878u, 210u);
                comp2_draw_text(s, NULL, bx + 12, by + 5, CAPY_FONT_BODY, pl[1], 0x00E6F2F6u, 255u);
            }
        }
    }

    /* 5. Bottom rounded input capsule (#173440, H=42, r=13) + Send button (#10C469) */
    int cmp = app->awaiting_plan_confirm ? 1 : 0;
    struct gui_rect inp = {14, cmp ? (h - 28) : (h - 54), w > 28 ? (uint32_t)(w - 28) : 60u, cmp ? 24u : 42u}, snd;
    chat_send_rect(win, app, &snd);
    comp2_fill_rounded_rect(s, NULL, &inp, cmp ? 9u : 13u, 0x00173440u, 255u);
    comp2_draw_glass_rim(s, NULL, &inp, cmp ? 9u : 13u, win->focused ? 0x00368A86u : 0x00335B6Bu, 215u, 45u);
    if (!cmp) comp2_draw_icon(s, NULL, inp.x + 12, inp.y + 13, 16u, CAPY_ICON_SPARKLE, 0x009CDDD0u, 255u);
    int32_t tx = inp.x + (cmp ? 10 : 36), ty = inp.y + (cmp ? 4 : 12);
    uint32_t tw_max = (snd.x > tx + 10) ? (uint32_t)(snd.x - tx - 10) : 40u;
    if (app->input_len > 0) {
        const char *disp = app->input;
        while (*disp && comp2_measure_text(CAPY_FONT_BODY, disp) > tw_max) ++disp;
        comp2_draw_text(s, NULL, tx, ty, CAPY_FONT_BODY, disp, 0x00F2FBF9u, 255u);
        struct gui_rect caret = {tx + (int32_t)comp2_measure_text(CAPY_FONT_BODY, disp) + 1, ty, 2u, cmp ? 15u : 17u};
        comp2_fill_rect_alpha(s, NULL, &caret, 0x00FFFFFFu, 255u);
    } else {
        comp2_draw_text_ellipsized(s, NULL, tx, ty, tw_max, CAPY_FONT_BODY, "Digite seu pedido aqui...", 0x007EA2AEu, 255u);
    }
    int shov = (g_chat_hover == 5), sprs = (g_chat_press == 5);
    comp2_fill_rounded_rect_vgrad(s, NULL, &snd, cmp ? 6u : 9u,
        sprs ? 0x000B964Fu : (shov ? 0x0022DB7Du : 0x0010C469u),
        sprs ? 0x0008783Eu : (shov ? 0x0012BA64u : 0x000CA456u), 255u);
    comp2_draw_glass_rim(s, NULL, &snd, cmp ? 6u : 9u, 0x0076FFB8u, 175u, 85u);
    {
        int32_t cx = snd.x + (int32_t)snd.width / 2, cy = snd.y + (int32_t)snd.height / 2, d = (snd.width >= 28u) ? 7 : 5;
        comp2_draw_line_aa(s, NULL, cx - d, cy - 1, cx + d, cy - d + 1, 0x00042417u, 255u);
        comp2_draw_line_aa(s, NULL, cx + d, cy - d + 1, cx + 1, cy + d, 0x00042417u, 255u);
        comp2_draw_line_aa(s, NULL, cx + 1, cy + d, cx - 1, cy + 1, 0x00042417u, 255u);
        comp2_draw_line_aa(s, NULL, cx - 1, cy + 1, cx - d, cy - 1, 0x00042417u, 255u);
        comp2_draw_line_aa(s, NULL, cx - 1, cy + 1, cx + d - 1, cy - d + 2, 0x00042417u, 220u);
    }
}

static void capyai_chat_paint(struct gui_window *win) {
    struct capyai_chat_app *app = (struct capyai_chat_app *)win->user_data;
    struct gui_surface *s = &win->surface;
    const struct font *f = font_default();
    const struct gui_theme_palette *th = compositor_theme();
    if (!app || !s || !s->pixels || !th) return;
    if (chat_is_aguas()) { chat_paint_aguas(win, app); return; }
    if (!f) return;
    int32_t w = (int32_t)win->frame.width, h = (int32_t)win->frame.height;
    static const char *const labels[3] = {"Escrita", "Deletar", "Sistema"};
    int on[3] = {app->allow_write, app->allow_delete, app->allow_system};
    chat_fill(s, 0, 0, w, h, th->window_bg);
    chat_fill(s, 0, 0, w, CHAT_HEADER_H, th->accent);
    chat_draw_capy(s, CHAT_PAD, 6, 3u, th->accent_text);
    font_draw_string(s, f, CHAT_PAD + 40, 8, "CapyAI", th->accent_text);
    font_draw_string(s, f, CHAT_PAD + 40, 24, "assistente do sistema", th->accent_text);
    for (int i = 0; i < 3; ++i) {
        int32_t bx, by, bw, bh; chat_button_rect(win, i, &bx, &by, &bw, &bh);
        struct gui_rect r = {bx, by, (uint32_t)bw, (uint32_t)bh};
        chat_fill(s, bx, by, bw, bh, on[i] ? th->accent : th->window_bg);
        if (!on[i]) comp2_stroke_rounded_rect(s, NULL, &r, 0u, 1u, th->window_border, 255u);
        font_draw_string(s, f, bx + 8, by + 6, labels[i], on[i] ? th->accent_text : th->text_muted);
    }
    int32_t top = CHAT_BTN_TOP + CHAT_BTN_H + CHAT_PAD, bot = h - CHAT_INPUT_H - CHAT_PAD - (app->awaiting_plan_confirm ? (CHAT_BTN_H + 6) : 0);
    int32_t vis = (bot - top) / CHAT_LINE_H; if (vis < 1) vis = 1;
    for (int i = app->msg_count > vis ? app->msg_count - vis : 0, y = top; i < app->msg_count; ++i, y += CHAT_LINE_H) {
        const struct capyai_chat_msg *m = &app->msgs[i];
        font_draw_string(s, f, CHAT_PAD, y, m->role == CAPYAI_CHAT_ROLE_USER ? "voce: " : (m->role == CAPYAI_CHAT_ROLE_SYSTEM ? "" : "capyai: "), th->text_muted);
        font_draw_string(s, f, CHAT_PAD + 48, y, m->text, m->role == CAPYAI_CHAT_ROLE_USER ? th->accent : (m->role == CAPYAI_CHAT_ROLE_SYSTEM ? th->text_muted : th->text));
    }
    if (app->awaiting_plan_confirm) {
        static const char *const pl[2] = {"Confirmar", "Cancelar"};
        for (int i = 0; i < 2; ++i) {
            int32_t bx, by, bw, bh; capyai_chat_confirm_rect(win, i, &bx, &by, &bw, &bh);
            struct gui_rect r = {bx, by, (uint32_t)bw, (uint32_t)bh};
            chat_fill(s, bx, by, bw, bh, i == 0 ? th->accent : th->window_bg);
            if (i != 0) comp2_stroke_rounded_rect(s, NULL, &r, 0u, 1u, th->window_border, 255u);
            font_draw_string(s, f, bx + 8, by + 6, pl[i], i == 0 ? th->accent_text : th->text);
        }
    }
    int32_t iy = h - CHAT_INPUT_H - 2;
    chat_fill(s, CHAT_PAD, iy, w - CHAT_PAD * 2, CHAT_INPUT_H, th->window_bg);
    chat_fill(s, CHAT_PAD, iy, w - CHAT_PAD * 2, 1, th->window_border);
    font_draw_string(s, f, CHAT_PAD + 2, iy + 5, "> ", th->accent);
    font_draw_string(s, f, CHAT_PAD + 18, iy + 5, app->input_len ? app->input : "(digite e Enter)", app->input_len ? th->text : th->text_muted);
}

void capyai_chat_add_msg(struct capyai_chat_app *app, uint8_t role, const char *text) {
    if (app->msg_count >= CAPYAI_CHAT_MAX_MSGS) {
        for (int i = 1; i < app->msg_count; ++i) app->msgs[i - 1] = app->msgs[i];
        app->msg_count--;
    }
    struct capyai_chat_msg *m = &app->msgs[app->msg_count++];
    m->role = role;
    capyai_chat_strlcpy(m->text, text, sizeof(m->text));
}

static void chat_submit(struct capyai_chat_app *app) {
    if (!app || app->input_len == 0) return;
    capyai_chat_add_msg(app, CAPYAI_CHAT_ROLE_USER, app->input);
    capyai_chat_plan_submit(app);
    app->input[0] = '\0'; app->input_len = 0;
}

#ifdef CAPYOS_FUNCTIONGEMMA_SMOKE
static void gui_plan_smoke_submit_intent(void) {
    static const char seq_intent[] =
        "Crie a pasta projetos, crie projetos/resumo.txt com \"entrega pronta\" e abra o editor";
    size_t k = 0u;
    for (; seq_intent[k] && k + 1u < sizeof(g_chat.input); ++k) g_chat.input[k] = seq_intent[k];
    g_chat.input[k] = '\0'; g_chat.input_len = (int)k;
    chat_submit(&g_chat);
}

static void gui_plan_smoke_u32_append(char *dst, size_t cap, size_t *len, uint32_t value) {
    char tmp[12]; int n = 0;
    if (value == 0u) { if (*len + 1u < cap) dst[(*len)++] = '0'; dst[*len] = '\0'; return; }
    while (value > 0u && n < (int)sizeof(tmp)) { tmp[n++] = (char)('0' + (value % 10u)); value /= 10u; }
    while (n > 0 && *len + 1u < cap) dst[(*len)++] = tmp[--n];
    dst[*len] = '\0';
}

static void gui_plan_smoke_log_finish(int ok) {
    char line[128]; size_t len = 0u;
    static const char p1[] = "[capyai-gui-plan-smoke] preload_pumps=", p2[] = " total_pumps=";
    for (size_t i = 0u; p1[i] && len + 1u < sizeof(line); ++i) line[len++] = p1[i];
    gui_plan_smoke_u32_append(line, sizeof(line), &len, g_gui_plan_preload_pumps);
    for (size_t i = 0u; p2[i] && len + 1u < sizeof(line); ++i) line[len++] = p2[i];
    gui_plan_smoke_u32_append(line, sizeof(line), &len, g_gui_plan_pumps);
    if (len + 1u < sizeof(line)) line[len++] = '\n';
    line[len] = '\0';
    com1_puts(line);
    com1_puts(ok ? "[capyai-gui-plan-smoke] TaskPlan v1 3-step verified OK\n" : "[capyai-gui-plan-smoke] exec FAIL\n");
    g_gui_plan_smoke = 0; desktop_stop();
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

static void capyai_chat_window_key(struct gui_window *win, uint32_t keycode, uint8_t mods) {
    struct capyai_chat_app *app = (struct capyai_chat_app *)win->user_data;
    (void)mods;
    if (!app) return;
    char ch = (keycode < 0x80u) ? (char)keycode : 0;
    if (ch == '\n' || ch == '\r') { g_chat_scroll = 0; chat_submit(app); }
    else if (ch == 0x08 || ch == 0x7F) { if (app->input_len > 0) app->input[--app->input_len] = '\0'; }
    else if (ch >= 32 && ch < 127) {
        if (app->input_len + 1 < CAPYAI_CHAT_INPUT_MAX) {
            app->input[app->input_len++] = ch;
            app->input[app->input_len] = '\0';
        }
    } else return;
    compositor_invalidate(win->id);
}

static void capyai_chat_window_hover(struct gui_window *win, int32_t lx, int32_t ly) {
    if (!win || !win->user_data || !chat_is_aguas()) return;
    int hit = chat_hit_aguas(win, (struct capyai_chat_app *)win->user_data, lx, ly);
    if (hit != g_chat_hover) { g_chat_hover = hit; compositor_invalidate(win->id); }
}

static enum comp_cursor_kind capyai_chat_on_cursor(struct gui_window *win, int32_t lx, int32_t ly) {
    if (!win || !win->user_data || !chat_is_aguas()) return COMP_CURSOR_ARROW;
    struct capyai_chat_app *app = (struct capyai_chat_app *)win->user_data;
    if (chat_hit_aguas(win, app, lx, ly) >= 0) return COMP_CURSOR_HAND;
    return (ly >= (int32_t)win->frame.height - (app->awaiting_plan_confirm ? 28 : 54))
               ? COMP_CURSOR_TEXT : COMP_CURSOR_ARROW;
}

static void capyai_chat_window_scroll(struct gui_window *win, int32_t delta) {
    if (!win || !chat_is_aguas()) return;
    g_chat_scroll += delta * 24;
    if (g_chat_scroll < 0) g_chat_scroll = 0;
    compositor_invalidate(win->id);
}

static void capyai_chat_window_resize(struct gui_window *win, uint32_t w, uint32_t h) {
    (void)w; (void)h;
    if (win) capyai_chat_paint(win);
}

static void capyai_chat_window_mouse(struct gui_window *win, int32_t x, int32_t y, uint8_t btns) {
    struct capyai_chat_app *app = (struct capyai_chat_app *)win->user_data;
    if (!app) return;
    if (!(btns & 1u)) {
        if (g_chat_press >= 0) { g_chat_press = -1; compositor_invalidate(win->id); }
        return;
    }
    for (int i = 0; i < 3; ++i) {
        int32_t bx, by, bw, bh; chat_button_rect(win, i, &bx, &by, &bw, &bh);
        if (x >= bx && x < bx + bw && y >= by && y < by + bh) {
            g_chat_press = i;
            if (i == 0) app->allow_write = !app->allow_write;
            else if (i == 1) app->allow_delete = !app->allow_delete;
            else app->allow_system = !app->allow_system;
            chat_save_perms(app);
            compositor_invalidate(win->id);
            return;
        }
    }
    if (app->awaiting_plan_confirm) {
        for (int i = 0; i < 2; ++i) {
            int32_t bx, by, bw, bh; capyai_chat_confirm_rect(win, i, &bx, &by, &bw, &bh);
            if (x >= bx && x < bx + bw && y >= by && y < by + bh) {
                g_chat_press = 3 + i;
                capyai_chat_plan_confirm(app, i == 0 ? 1 : 0);
                compositor_invalidate(win->id);
                return;
            }
        }
    }
    if (chat_is_aguas()) {
        struct gui_rect sr; chat_send_rect(win, app, &sr);
        if (x >= sr.x && x < sr.x + (int32_t)sr.width && y >= sr.y && y < sr.y + (int32_t)sr.height) {
            g_chat_press = 5; g_chat_scroll = 0;
            chat_submit(app);
            compositor_invalidate(win->id);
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
    g_chat.window = NULL; g_chat_open = 0; g_chat.pending = 0;
    g_chat.job_id = 0u; g_chat.generation = 0u;
    g_chat_hover = -1; g_chat_press = -1; g_chat_scroll = 0;
}

int capyai_chat_open(void) {
    uint8_t scale = compositor_ui_scale();
    if (g_chat_open && g_chat.window) {
        compositor_show_window(g_chat.window->id);
        compositor_focus_window(g_chat.window->id);
        return 0;
    }
    capyai_chat_zero(&g_chat, sizeof(g_chat));
    g_chat_hover = -1; g_chat_press = -1; g_chat_scroll = 0;
    chat_load_saved_perms(&g_chat);
    if (++g_chat_generation == 0u) g_chat_generation++;
    g_chat.generation = g_chat_generation;
    g_chat.window = compositor_create_window("CapyAI", 140, 86,
                                             500u + 110u * (scale - 1u),
                                             430u + 90u * (scale - 1u));
    if (!g_chat.window) return -1;
#ifdef CAPYOS_HAVE_FUNCTIONGEMMA
    capyai_fg_window_opened();
#endif
    g_chat.window->bg_color = chat_is_aguas() ? 0x000A222Eu : compositor_theme()->window_bg;
    g_chat.window->glass_style = CAPY_GLASS_DARK;
    g_chat.window->app_plaque_id = CAPY_PLAQUE_CAPYAI;
    g_chat.window->user_data = &g_chat;
    g_chat.window->on_paint = capyai_chat_paint;
    g_chat.window->on_key = capyai_chat_window_key;
    g_chat.window->on_mouse = capyai_chat_window_mouse;
    g_chat.window->on_hover = capyai_chat_window_hover;
    g_chat.window->on_scroll = capyai_chat_window_scroll;
    g_chat.window->on_resize = capyai_chat_window_resize;
    g_chat.window->on_cursor_hint = capyai_chat_on_cursor;
    g_chat.window->on_close = capyai_chat_on_close;
    capyai_chat_add_msg(&g_chat, CAPYAI_CHAT_ROLE_SYSTEM, "Ol\xc3\xa1! Escreva um pedido e tecle Enter.");
    capyai_chat_add_msg(&g_chat, CAPYAI_CHAT_ROLE_SYSTEM, "Permiss\xc3\xb5" "es selecionadas ficam salvas automaticamente.");
    if (capyai_chat_runtime_init() != 0)
        capyai_chat_add_msg(&g_chat, CAPYAI_CHAT_ROLE_SYSTEM, "Worker assincrono indisponivel nesta build.");
    else
        capyai_chat_maybe_preload(&g_chat);
    compositor_show_window(g_chat.window->id);
    compositor_focus_window(g_chat.window->id);
    g_chat_open = 1;
#ifdef CAPYOS_FUNCTIONGEMMA_SMOKE
    if (g_gui_plan_smoke == 1) {
        int32_t bx = 0, by = 0, bw = 0, bh = 0;
        chat_button_rect(g_chat.window, 0, &bx, &by, &bw, &bh);
        if (!g_chat.allow_write) g_chat.window->on_mouse(g_chat.window, bx + 2, by + 2, 1u);
        if (!g_chat.pending) { gui_plan_smoke_submit_intent(); g_gui_plan_smoke = 2; }
    }
#endif
    return 0;
}
