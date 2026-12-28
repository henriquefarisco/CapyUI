#include "apps/media_player.h"

#include "audio/audio_service.h"
#include "fs/vfs.h"
#include "gui/compositor.h"
#include "gui/compositor_assets_ids.h"
#include "gui/compositor_v2.h"
#include "gui/font.h"
#include "internal/file_manager_internal.h"
#include "lang/app_language.h"
#include "lang/localization.h"
#include "util/kstring.h"

#include <stdint.h>

#define MEDIA_PLAYER_APP_ID 0x4d504c59u

struct media_player_state {
    struct gui_window *window;
    char queue[MEDIA_PLAYER_QUEUE_MAX][MEDIA_PLAYER_PATH_MAX];
    size_t count;
    int selected;
    int playing_index, paused;
    int auto_advance;
    int requested_index;
    uint32_t request;
    uint64_t playback_id;
    uint32_t progress;
    uint16_t volume;
    uint16_t level_left, level_right;
    uint16_t saved_volume;
    int hover_id;
    int active_tab; /* 0=Fila, 1=Biblioteca, 2=Explorar */
    int shuffle;
    int repeat;
    char status[96];
};

struct mp_aguas_geom {
    struct gui_rect card, art, seek;
    struct gui_rect shuffle, prev, play, next, repeat;
    struct gui_rect vol_mute, vol_track, add_btn;
    struct gui_rect qpanel, tabs[3];
    int32_t list_y;
};

static struct media_player_state g_media;

static int mp_pt_in(const struct gui_rect *r, int32_t x, int32_t y) {
    return x >= r->x && x < r->x + (int32_t)r->width &&
           y >= r->y && y < r->y + (int32_t)r->height;
}

static void mp_fmt_mmss(uint64_t secs, char out[8]) {
    uint64_t m = secs / 60u, s = secs % 60u;
    if (m > 99u) m = 99u;
    out[0] = (char)('0' + (m / 10u)); out[1] = (char)('0' + (m % 10u));
    out[2] = ':';
    out[3] = (char)('0' + (s / 10u)); out[4] = (char)('0' + (s % 10u));
    out[5] = '\0';
}

static void mp_aguas_layout(uint32_t sw, uint32_t sh, struct mp_aguas_geom *g) {
    uint32_t lc_w = sw > 530u ? 276u : (sw / 2u - 18u);
    int32_t cx = 14 + (int32_t)lc_w / 2, ty = 210, vy = 280;
    int32_t qx = 26 + (int32_t)lc_w;
    uint32_t qw = sw > (uint32_t)(qx + 14) ? sw - (uint32_t)(qx + 14) : 140u;
    uint32_t in = qw > 28u ? qw - 28u : 112u;
    uint32_t t0 = (in * 48u) / 100u, t1 = (in * 27u) / 100u;
    uint32_t t2 = in > (t0 + t1) ? (in - t0 - t1) : 44u;
    g->card = (struct gui_rect){14, 14, lc_w, sh - 28u};
    g->art = (struct gui_rect){28, 28, 58u, 58u};
    g->seek = (struct gui_rect){30, 170, lc_w - 32u, 5u};
    g->play = (struct gui_rect){cx - 23, ty, 46u, 46u};
    g->prev = (struct gui_rect){cx - 66, ty + 7, 32u, 32u};
    g->next = (struct gui_rect){cx + 34, ty + 7, 32u, 32u};
    g->shuffle = (struct gui_rect){cx - 104, ty + 9, 28u, 28u};
    g->repeat = (struct gui_rect){cx + 76, ty + 9, 28u, 28u};
    g->vol_mute = (struct gui_rect){28, vy - 7, 24u, 24u};
    g->vol_track = (struct gui_rect){56, vy + 2, lc_w - 98u, 5u};
    g->add_btn = (struct gui_rect){28, (int32_t)sh - 58, lc_w - 28u, 32u};
    g->qpanel = (struct gui_rect){qx, 14, qw, sh - 28u};
    g->tabs[0] = (struct gui_rect){qx + 10, 24, t0, 28u};
    g->tabs[1] = (struct gui_rect){qx + 14 + (int32_t)t0, 24, t1, 28u};
    g->tabs[2] = (struct gui_rect){g->tabs[1].x + (int32_t)t1 + 4, 24, t2, 28u};
    g->list_y = 88;
}

static void mp_draw_segs(struct gui_surface *s, int32_t cx, int32_t cy,
                         const int8_t (*segs)[4], size_t n, uint32_t col) {
    for (size_t i = 0; i < n; ++i) {
        comp2_draw_line_aa(s, NULL, cx + segs[i][0], cy + segs[i][1],
                           cx + segs[i][2], cy + segs[i][3], col, 255u);
    }
}

static void mp_draw_slider(struct gui_surface *s, const struct gui_rect *tr,
                           uint32_t pct, uint32_t bg, uint32_t fg, uint32_t rim) {
    uint32_t fw = (tr->width * (pct > 100u ? 100u : pct)) / 100u;
    struct gui_rect fill = {tr->x, tr->y, fw, tr->height};
    comp2_fill_rounded_rect(s, NULL, tr, 2u, bg, 255u);
    if (fw > 0u) comp2_fill_rounded_rect(s, NULL, &fill, 2u, fg, 255u);
    comp2_draw_circle_aa(s, NULL, tr->x + (int32_t)fw, tr->y + 2, 7, rim, 255u);
    comp2_draw_circle_aa(s, NULL, tr->x + (int32_t)fw, tr->y + 2, 6, 0x00FFFFFFu, 255u);
}

static void mp_draw_eq(struct gui_surface *s, int32_t x, int32_t y,
                       uint32_t col, int playing) {
    uint32_t h[3] = {
        playing ? (5u + (g_media.level_left >> 12)) : 7u,
        playing ? (7u + ((g_media.level_left + g_media.level_right) >> 13)) : 12u,
        playing ? (5u + (g_media.level_right >> 12)) : 9u
    };
    for (int i = 0; i < 3; ++i) {
        if (h[i] > 14u) h[i] = 14u;
        struct gui_rect b = {x + i * 4, y + 14 - (int32_t)h[i], 2u, h[i]};
        comp2_fill_rounded_rect(s, NULL, &b, 1u, col, 255u);
    }
}

static const char *mp_t(const char *pt, const char *en, const char *es) {
    return localization_select(app_current_language(), pt, en, es);
}

static void mp_fill(struct gui_surface *s, int32_t x, int32_t y,
                    uint32_t width, uint32_t height, uint32_t color) {
    uint32_t by;
    for (by = 0; by < height; ++by) {
        int32_t py = y + (int32_t)by;
        uint32_t bx;
        uint32_t *line;
        if (py < 0 || (uint32_t)py >= s->height) continue;
        line = (uint32_t *)((uint8_t *)s->pixels + (uint32_t)py * s->pitch);
        for (bx = 0; bx < width; ++bx) {
            int32_t px = x + (int32_t)bx;
            if (px >= 0 && (uint32_t)px < s->width) line[px] = color;
        }
    }
}

static void mp_button(struct gui_surface *s, const struct font *font,
                      int32_t x, int32_t y, int32_t width,
                      const char *label, uint32_t bg, uint32_t fg) {
    mp_fill(s, x, y, (uint32_t)width, 28u, bg);
    font_draw_string(s, font, x + 8, y + 7, label, fg);
}

static const char *mp_basename(const char *path) {
    const char *base = path;
    if (!path) return "";
    while (*path) {
        if (*path == '/') base = path + 1;
        ++path;
    }
    return base;
}

static int mp_paint_aguas(struct gui_window *win) {
    static const uint8_t k_wave[20] = {11,18,28,22,34,15,24,30,19,14,29,21,35,17,25,32,20,27,16,12};
    static const int8_t k_shuf[8][4] = {{-6,-4,-1,-4},{-1,-4,2,4},{2,4,6,4},{-6,4,-1,4},
                                        {-1,4,2,-4},{2,-4,6,-4},{4,-6,6,-4},{4,6,6,4}};
    static const int8_t k_rep[6][4] = {{-5,-4,5,-4},{5,-4,5,0},{3,-6,5,-4},
                                       {5,4,-5,4},{-5,4,-5,0},{-3,6,-5,4}};
    static const char *const k_tabs[3] = {"Fila de reprodu\xc3\xa7\xc3\xa3o", "Biblioteca", "Explorar"};
    const struct gui_theme_v2 *t2 = comp2_theme();
    struct gui_surface *s;
    struct audio_service_status audio;
    struct mp_aguas_geom g;
    uint32_t sw, sh, vol_pct = 75u;
    uint64_t el_s = 0u, tot_s = 0u;
    int playing = 0;
    uint32_t p_bg, p_rim, r_bg, tr_bg, acc, t_rim, h_mul;

    if (!win || t2->shell_mode != CAPY_SHELL_AGUAS || win->surface.width < 360u) return -1;
    win->glass_style = CAPY_GLASS_LIGHT;
    win->bg_color = t2->dark_mode ? t2->panel_bg : 0x00EBF4F3u;
    s = &win->surface; sw = s->width; sh = s->height;
    mp_aguas_layout(sw, sh, &g);

    if (audio_service_get_status(&audio) == 0) {
        uint32_t sr = audio.sample_rate ? audio.sample_rate : 48000u;
        playing = (!g_media.paused && audio.playing && audio.active_app_id == MEDIA_PLAYER_APP_ID &&
                   audio.playback_id == g_media.playback_id) ? 1 : 0;
        vol_pct = (uint32_t)((audio.global_volume + 5u) / 10u);
        if (vol_pct > 100u) vol_pct = 100u;
        if (audio.active_app_id == MEDIA_PLAYER_APP_ID && audio.source_frames > 0u) {
            el_s = audio.played_frames / sr; tot_s = audio.source_frames / sr;
        }
    }
    p_bg = t2->dark_mode ? 0x00182636u : 0x00EEF6F6u;
    p_rim = t2->dark_mode ? 0x00344A61u : 0x00FFFFFFu;
    r_bg = t2->dark_mode ? 0x00203042u : 0x00F4FAFAu;
    tr_bg = t2->dark_mode ? 0x002A3E50u : 0x00C4D5D8u;
    acc = t2->dark_mode ? 0x0024C99Eu : 0x00168A76u;
    t_rim = t2->dark_mode ? 0x0062B5A8u : 0x008EB0B5u;
    h_mul = t2->dark_mode ? 118u : 104u;
    { struct gui_rect bg = {0, 0, sw, sh}; comp2_fill_rect_alpha(s, NULL, &bg, win->bg_color, 255u); }

    /* Left Now-Playing card */
    comp2_fill_rounded_rect(s, NULL, &g.card, 16u, p_bg, 232u);
    comp2_stroke_rounded_rect(s, NULL, &g.card, 16u, 1u, p_rim, 200u);
    comp2_draw_shadow(s, NULL, &g.art, 14u, 3, 7u, t2->shadow_rgb, 36u);
    comp2_fill_rounded_rect_vgrad(s, NULL, &g.art, 14u, 0x002D8482u, 0x00155259u, 255u);
    comp2_stroke_rounded_rect(s, NULL, &g.art, 14u, 1u, 0x007BC9C4u, 115u);
    comp2_draw_icon(s, NULL, g.art.x + 15, g.art.y + 15, 28u, CAPY_ICON_MUSIC, 0x00FFFFFFu, 255u);
    {
        const char *trk = (g_media.selected >= 0 && (size_t)g_media.selected < g_media.count)
                              ? mp_basename(g_media.queue[g_media.selected]) : "Nenhuma faixa";
        char t_el[8], t_tot[8], v_lbl[8];
        int32_t step = (int32_t)((g.card.width - 36u) / 20u);
        if (step < 6) step = 6;
        int32_t wx0 = g.card.x + ((int32_t)g.card.width - (step * 19 + 4)) / 2;
        uint32_t act_b = (g_media.progress * 20u) / 100u;

        comp2_draw_text_ellipsized(s, NULL, g.art.x + 68, g.art.y + 8, g.card.width - 96u,
                                   CAPY_FONT_HEADING, trk, t2->text_primary, 255u);
        comp2_draw_text_ellipsized(s, NULL, g.art.x + 68, g.art.y + 32, g.card.width - 96u,
                                   CAPY_FONT_CAPTION,
                                   playing ? "Reproduzindo \xc2\xb7 48 kHz" : g_media.status,
                                   playing ? acc : t2->text_secondary, 255u);
        for (int b = 0; b < 20; ++b) {
            uint32_t hb = k_wave[b];
            if (playing && !t2->reduce_motion) {
                uint32_t pk = (b & 1) ? g_media.level_right : g_media.level_left;
                hb = 7u + (uint32_t)((uint64_t)pk * (uint64_t)k_wave[b] / 24576u);
            }
            if (hb > 40u) hb = 40u;
            int on = playing ? ((uint32_t)b <= act_b || (b & 1) == 0) : ((b % 3) != 0);
            uint32_t bc = on ? (t2->dark_mode ? 0x002AD4A5u : 0x00168A76u)
                             : (t2->dark_mode ? 0x002A6965u : 0x006CC4B2u);
            struct gui_rect br = {wx0 + b * step, g.card.y + 142 - (int32_t)hb, 4u, hb};
            comp2_fill_rounded_rect(s, NULL, &br, 2u, bc, 255u);
        }
        mp_draw_slider(s, &g.seek, g_media.progress, tr_bg, acc, t_rim);
        mp_fmt_mmss(el_s, t_el); mp_fmt_mmss(tot_s, t_tot);
        comp2_draw_text(s, NULL, g.seek.x, g.seek.y + 12, CAPY_FONT_CAPTION, t_el, t2->text_secondary, 255u);
        comp2_draw_text(s, NULL, g.seek.x + (int32_t)g.seek.width - (int32_t)comp2_measure_text(CAPY_FONT_CAPTION, t_tot),
                        g.seek.y + 12, CAPY_FONT_CAPTION, t_tot, t2->text_secondary, 255u);

        if (g_media.shuffle || g_media.hover_id == 7)
            comp2_fill_rounded_rect(s, NULL, &g.shuffle, 14u, g_media.shuffle ? t2->selection_bg : r_bg, 220u);
        mp_draw_segs(s, g.shuffle.x + 14, g.shuffle.y + 14, k_shuf, 8u, g_media.shuffle ? acc : t2->text_secondary);
        if (g_media.hover_id == 1) comp2_fill_rounded_rect(s, NULL, &g.prev, 16u, r_bg, 235u);
        comp2_draw_icon(s, NULL, g.prev.x + 8, g.prev.y + 8, 16u, CAPY_ICON_SKIP_PREVIOUS, t2->text_primary, 255u);
        comp2_draw_shadow(s, NULL, &g.play, 23u, 4, 10u, t2->shadow_rgb, t2->dark_mode ? 80u : 46u);
        comp2_fill_rounded_rect_vgrad(s, NULL, &g.play, 23u,
                                      g_media.hover_id == 2 ? 0x001EB196u : 0x00189A82u,
                                      g_media.hover_id == 2 ? 0x0012806Du : 0x000D6B5Cu, 255u);
        comp2_stroke_rounded_rect(s, NULL, &g.play, 23u, 1u, 0x0082E5D2u, 120u);
        comp2_draw_icon(s, NULL, g.play.x + 14, g.play.y + 14, 18u,
                        playing ? CAPY_ICON_PAUSE : CAPY_ICON_PLAY, 0x00FFFFFFu, 255u);
        if (g_media.hover_id == 3) comp2_fill_rounded_rect(s, NULL, &g.next, 16u, r_bg, 235u);
        comp2_draw_icon(s, NULL, g.next.x + 8, g.next.y + 8, 16u, CAPY_ICON_SKIP_NEXT, t2->text_primary, 255u);
        if (g_media.repeat || g_media.hover_id == 8)
            comp2_fill_rounded_rect(s, NULL, &g.repeat, 14u, g_media.repeat ? t2->selection_bg : r_bg, 220u);
        mp_draw_segs(s, g.repeat.x + 14, g.repeat.y + 14, k_rep, 6u, g_media.repeat ? acc : t2->text_secondary);

        if (g_media.hover_id == 4) comp2_fill_rounded_rect(s, NULL, &g.vol_mute, 8u, r_bg, 220u);
        comp2_draw_icon(s, NULL, g.vol_mute.x + 4, g.vol_mute.y + 4, 16u,
                        vol_pct == 0u ? CAPY_ICON_VOLUME_OFF : CAPY_ICON_VOLUME, t2->text_primary, 255u);
        mp_draw_slider(s, &g.vol_track, vol_pct, tr_bg, acc, t_rim);
        v_lbl[0] = '\0'; kbuf_append_u32(v_lbl, sizeof(v_lbl), vol_pct); kbuf_append(v_lbl, sizeof(v_lbl), "%");
        comp2_draw_text(s, NULL, g.vol_track.x + (int32_t)g.vol_track.width + 10, g.vol_track.y - 5,
                        CAPY_FONT_CAPTION, v_lbl, t2->text_primary, 255u);

        comp2_fill_rounded_rect(s, NULL, &g.add_btn, 10u,
                                g_media.hover_id == 6 ? comp2_adjust_brightness(r_bg, h_mul) : r_bg, 245u);
        comp2_stroke_rounded_rect(s, NULL, &g.add_btn, 10u, 1u, g_media.hover_id == 6 ? acc : p_rim, 210u);
        comp2_draw_icon(s, NULL, g.add_btn.x + 12, g.add_btn.y + 9, 14u, CAPY_ICON_PLUS, acc, 255u);
        comp2_draw_text(s, NULL, g.add_btn.x + 32, g.add_btn.y + 7, CAPY_FONT_BODY,
                        "Adicionar WAV/OGG...", t2->text_primary, 255u);
    }

    /* Right Pane: 3 top tabs + mint active queue row + equalizer icon */
    comp2_fill_rounded_rect(s, NULL, &g.qpanel, 16u, p_bg, 232u);
    comp2_stroke_rounded_rect(s, NULL, &g.qpanel, 16u, 1u, p_rim, 200u);
    for (int t = 0; t < 3; ++t) {
        int act = (g_media.active_tab == t), hov = (g_media.hover_id == 20 + t);
        uint32_t tw = comp2_measure_text(CAPY_FONT_CAPTION, k_tabs[t]);
        int32_t tx = g.tabs[t].x + ((int32_t)g.tabs[t].width - (int32_t)tw) / 2;
        if (tx < g.tabs[t].x + 6) tx = g.tabs[t].x + 6;
        if (act) comp2_fill_rounded_rect(s, NULL, &g.tabs[t], 14u, 0x00168571u, 255u);
        else if (hov) comp2_fill_rounded_rect(s, NULL, &g.tabs[t], 14u, r_bg, 215u);
        comp2_draw_text_ellipsized(s, NULL, tx, g.tabs[t].y + 7,
                                   g.tabs[t].width > 12u ? g.tabs[t].width - 12u : 24u,
                                   CAPY_FONT_CAPTION, k_tabs[t], act ? 0x00FFFFFFu : t2->text_primary, 255u);
    }
    if (g_media.active_tab == 2) {
        static const char *const acts[2] = {"Adicionar arquivo WAV/OGG...", "Reproduzir tom de teste (48 kHz)"};
        comp2_draw_text(s, NULL, g.qpanel.x + 14, g.qpanel.y + 48, CAPY_FONT_HEADING, "Explorar", t2->text_primary, 255u);
        for (int a = 0; a < 2; ++a) {
            struct gui_rect rr = {g.qpanel.x + 10, g.list_y + a * 40, g.qpanel.width - 20u, 34u};
            int hov = (g_media.hover_id == 100 + a);
            comp2_fill_rounded_rect(s, NULL, &rr, 10u, hov ? comp2_adjust_brightness(r_bg, h_mul) : r_bg, 245u);
            comp2_stroke_rounded_rect(s, NULL, &rr, 10u, 1u, hov ? acc : p_rim, 200u);
            comp2_draw_icon(s, NULL, rr.x + 10, rr.y + 9, 16u, a == 0 ? CAPY_ICON_PLUS : CAPY_ICON_MUSIC, acc, 255u);
            comp2_draw_text_ellipsized(s, NULL, rr.x + 32, rr.y + 8, rr.width - 42u, CAPY_FONT_BODY, acts[a], t2->text_primary, 255u);
        }
    } else {
        comp2_draw_text(s, NULL, g.qpanel.x + 14, g.qpanel.y + 48, CAPY_FONT_HEADING,
                        g_media.active_tab == 0 ? "A seguir" : "Biblioteca", t2->text_primary, 255u);
        for (size_t i = 0; i < g_media.count; ++i) {
            int32_t ry = g.list_y + (int32_t)i * 38;
            struct gui_rect rr = {g.qpanel.x + 10, ry, g.qpanel.width - 20u, 32u};
            int sel = ((int)i == g_media.selected), hov = (g_media.hover_id == 100 + (int)i);
            uint32_t bg = sel ? (t2->dark_mode ? 0x001B4944u : 0x009FD3C4u)
                              : (hov ? comp2_adjust_brightness(r_bg, h_mul) : r_bg);
            uint32_t fg = sel ? (t2->dark_mode ? 0x00ECFFF9u : 0x000D2E2Cu) : t2->text_primary;
            if (ry + 36 > (int32_t)sh - 18) break;
            comp2_fill_rounded_rect(s, NULL, &rr, 10u, bg, 248u);
            if (sel || hov) comp2_stroke_rounded_rect(s, NULL, &rr, 10u, 1u, sel ? acc : p_rim, sel ? 72u : 110u);
            comp2_draw_icon(s, NULL, rr.x + 10, rr.y + 8, 16u, CAPY_ICON_MUSIC, sel ? fg : t2->text_secondary, 255u);
            comp2_draw_text_ellipsized(s, NULL, rr.x + 32, rr.y + 7, rr.width - (sel ? 58u : 42u),
                                       CAPY_FONT_BODY, mp_basename(g_media.queue[i]), fg, 255u);
            if (sel) mp_draw_eq(s, rr.x + (int32_t)rr.width - 22, rr.y + 9,
                                t2->dark_mode ? 0x0064F7D9u : 0x000B6B5Au, playing);
        }
    }
    return 0;
}

static void mp_paint(struct gui_window *win) {
    if (mp_paint_aguas(win) == 0) return;
    const struct gui_theme_palette *theme = compositor_theme();
    const struct font *font = font_default();
    struct audio_service_status audio;
    size_t i;
    if (!win || !font) return;
    mp_fill(&win->surface, 0, 0, win->surface.width, win->surface.height,
            theme->window_bg);
    font_draw_string(&win->surface, font, 14, 12,
                     mp_t("Lista de reproducao", "Playlist", "Lista de reproduccion"),
                     theme->text);
    for (i = 0; i < g_media.count; ++i) {
        int32_t y = 38 + (int32_t)i * 26;
        if ((int)i == g_media.selected)
            mp_fill(&win->surface, 10, y - 3, win->surface.width - 20u, 24u,
                    theme->accent_alt);
        font_draw_string(&win->surface, font, 16, y,
                         mp_basename(g_media.queue[i]), theme->text);
    }
    mp_button(&win->surface, font, 10, 262, 92,
              mp_t("Adicionar", "Add file", "Agregar"),
              theme->accent_alt, theme->text);
    mp_button(&win->surface, font, 108, 262, 72,
              mp_t("Tocar", "Play", "Tocar"), theme->accent_alt, theme->text);
    mp_button(&win->surface, font, 186, 262, 72,
              mp_t("Parar", "Stop", "Parar"), theme->accent_alt, theme->text);
    mp_button(&win->surface, font, 264, 262, 66, "Vol -",
              theme->accent_alt, theme->text);
    mp_button(&win->surface, font, 336, 262, 66, "Vol +",
              theme->accent_alt, theme->text);
    mp_button(&win->surface, font, 408, 262, 104,
              mp_t("Tom teste", "Test tone", "Tono test"),
              theme->accent_alt, theme->text);
    mp_fill(&win->surface, 14, 298, win->surface.width - 28u, 6u, theme->accent_alt);
    mp_fill(&win->surface, 14, 298,
            (win->surface.width - 28u) * g_media.progress / 100u, 6u, theme->accent);
    if (audio_service_get_status(&audio) == 0 && audio.playing &&
        audio.active_app_id == MEDIA_PLAYER_APP_ID &&
        audio.playback_id == g_media.playback_id)
        font_draw_string(&win->surface, font, 14, 310,
                         mp_t("Reproduzindo", "Playing", "Reproduciendo"),
                         theme->accent);
    font_draw_string(&win->surface, font, 14, 334, g_media.status,
                     theme->text_muted);
    if (win->surface.width > 56u) {
        uint32_t width = win->surface.width - 56u;
        uint16_t levels[2] = {g_media.level_left, g_media.level_right};
        for (unsigned ch = 0; ch < 2; ++ch) {
            int32_t y = 354 + (int32_t)ch * 16;
            uint32_t peak = levels[ch] > 32768u ? 32768u : levels[ch];
            font_draw_string(&win->surface, font, 14, y - 3, ch ? "R" : "L", theme->text_muted);
            mp_fill(&win->surface, 28, y, width, 6u, theme->accent_alt);
            mp_fill(&win->surface, 28, y, (uint32_t)((uint64_t)width * peak / 32768u), 6u, theme->accent);
        }
    }
}

static void mp_set_status(const char *status) {
    kstrcpy(g_media.status, sizeof(g_media.status), status);
    if (g_media.window) compositor_invalidate(g_media.window->id);
}

int media_player_enqueue(const char *path) {
    size_t i;
    if (!path || !path[0] || kstrlen(path) >= MEDIA_PLAYER_PATH_MAX) return -1;
    for (i = 0; i < g_media.count; ++i) {
        if (kstreq(g_media.queue[i], path)) {
            g_media.selected = (int)i;
            return 0;
        }
    }
    if (g_media.count >= MEDIA_PLAYER_QUEUE_MAX) return -1;
    kstrcpy(g_media.queue[g_media.count], MEDIA_PLAYER_PATH_MAX, path);
    g_media.selected = (int)g_media.count;
    ++g_media.count;
    if (g_media.auto_advance && g_media.playing_index >= 0 &&
        (size_t)(g_media.playing_index + 1) < g_media.count)
        audio_service_expect_next(g_media.playback_id);
    return 0;
}

size_t media_player_queue_count(void) { return g_media.count; }

static void mp_cancel_request(void) {
    uint64_t playback_id;
    if (!g_media.request) return;
    if (audio_service_file_result(g_media.request, &playback_id) > 0)
        g_media.playback_id = playback_id;
    audio_service_cancel_file(g_media.request);
    g_media.request = 0;
}

static void mp_stop_owned(void) {
    struct audio_service_status audio;
    g_media.paused = 0;
    mp_cancel_request();
    g_media.auto_advance = 0;
    g_media.level_left = g_media.level_right = 0;
    if (audio_service_get_status(&audio) == 0 && audio.playing &&
        audio.active_app_id == MEDIA_PLAYER_APP_ID &&
        audio.playback_id == g_media.playback_id)
        audio_service_stop();
}

static int mp_play_selected(void) {
    if (g_media.selected < 0 || (size_t)g_media.selected >= g_media.count)
        return -1;
    mp_cancel_request();
    g_media.auto_advance = 0;
    g_media.requested_index = g_media.selected;
    g_media.request = audio_service_queue_file(MEDIA_PLAYER_APP_ID,
                                               g_media.queue[g_media.selected]);
    if (!g_media.request) {
        mp_set_status(mp_t("Falha: use WAV/OGG 48 kHz", "Failed: use 48 kHz WAV/OGG",
                           "Fallo: use WAV/OGG 48 kHz"));
        return -1;
    }
    g_media.progress = 0;
    mp_set_status(mp_t("Carregando audio", "Loading audio", "Cargando audio"));
    return 0;
}

void media_player_poll(void) {
    struct audio_service_status audio;
    uint32_t progress;
    if (!g_media.window) return;
    if (g_media.request) {
        uint64_t playback_id;
        int result = audio_service_file_result(g_media.request, &playback_id);
        if (result) {
            g_media.request = 0;
            if (result > 0) {
                g_media.playback_id = playback_id;
                g_media.paused = 0;
                g_media.playing_index = g_media.requested_index;
                if ((size_t)g_media.playing_index < g_media.count)
                    file_activity_note(g_media.queue[g_media.playing_index], FILE_OPENED);
                g_media.auto_advance = 1;
                if ((size_t)(g_media.playing_index + 1) < g_media.count)
                    audio_service_expect_next(playback_id);
                mp_set_status(mp_t("Audio iniciado", "Audio started", "Audio iniciado"));
            } else {
                mp_set_status(mp_t("Falha: use WAV/OGG 48 kHz", "Failed: use 48 kHz WAV/OGG",
                                   "Fallo: use WAV/OGG 48 kHz"));
            }
        }
    }
    if (audio_service_get_status(&audio) != 0) return;
    g_media.volume = audio.global_volume;
    uint16_t left = 0, right = 0;
    if (audio.playing && !audio.last_error && audio.active_app_id == MEDIA_PLAYER_APP_ID &&
        audio.playback_id == g_media.playback_id)
        (void)audio_service_get_app_levels(MEDIA_PLAYER_APP_ID, &left, &right);
    if (left != g_media.level_left || right != g_media.level_right) {
        g_media.level_left = left;
        g_media.level_right = right;
        if (comp2_theme()->shell_mode == CAPY_SHELL_AGUAS) {
            compositor_invalidate(g_media.window->id);
        } else {
            struct gui_rect meters = {0, 354, g_media.window->surface.width, 22};
            compositor_invalidate_rect(g_media.window->id, &meters);
        }
    }
    if (!g_media.auto_advance) return;
    if (audio.playback_id != g_media.playback_id || audio.last_error ||
        (audio.playing && audio.active_app_id != MEDIA_PLAYER_APP_ID)) {
        g_media.auto_advance = 0;
        mp_set_status(mp_t("Reproducao interrompida", "Playback interrupted",
                           "Reproduccion interrumpida"));
        return;
    }
    /* Source frames are bounded by the service's 8 MiB PCM policy. */
    progress = !audio.source_frames ? 0u :
        (audio.played_frames >= audio.source_frames ? 100u :
         (uint32_t)(audio.played_frames * 100u / audio.source_frames));
    if (progress != g_media.progress) {
        g_media.progress = progress;
        if (comp2_theme()->shell_mode == CAPY_SHELL_AGUAS) {
            struct gui_rect bar = {14, 96, 280, 108};
            compositor_invalidate_rect(g_media.window->id, &bar);
        } else {
            struct gui_rect bar = {0, 298, g_media.window->surface.width, 6};
            compositor_invalidate_rect(g_media.window->id, &bar);
        }
    }
    if (audio.playing) return;
    g_media.auto_advance = 0; /* Consume EOF once, including the final item. */
    if (!audio.completed) {
        mp_set_status(mp_t("Parado", "Stopped", "Detenido"));
    } else if (g_media.playing_index >= 0 &&
               (size_t)(g_media.playing_index + 1) < g_media.count) {
        g_media.selected = g_media.playing_index + 1;
        (void)mp_play_selected();
    } else if (g_media.repeat && g_media.count > 0u) {
        g_media.selected = 0;
        (void)mp_play_selected();
    } else {
        mp_set_status(mp_t("Lista concluida", "Playlist completed", "Lista completada"));
    }
}

static void mp_start_tone(void) {
    struct audio_service_status audio;
    mp_cancel_request();
    g_media.auto_advance = 0; g_media.progress = 0;
    if (audio_service_play_test_tone(MEDIA_PLAYER_APP_ID) == 0) {
        if (audio_service_get_status(&audio) == 0) g_media.playback_id = audio.playback_id;
        mp_set_status(mp_t("Tom de teste ativo", "Test tone active", "Tono de prueba activo"));
    } else {
        mp_set_status(mp_t("Dispositivo de audio indisponivel",
                           "Audio device unavailable", "Dispositivo de audio no disponible"));
    }
}

static void mp_toggle(void) {
    if (g_media.request) return;
    if (!g_media.auto_advance) {
        (void)mp_play_selected();
        return;
    }
    if (audio_service_set_paused(MEDIA_PLAYER_APP_ID, g_media.playback_id,
                                 !g_media.paused) == 0) {
        g_media.paused = !g_media.paused;
        mp_set_status(g_media.paused ? mp_t("Pausado", "Paused", "En pausa")
                                     : mp_t("Reproduzindo", "Playing", "Reproduciendo"));
    }
}

static void mp_key(struct gui_window *win, uint32_t key, uint8_t mods) {
    if (win == g_media.window && key == ' ' && !mods) mp_toggle();
}

static void mp_mouse(struct gui_window *win, int32_t x, int32_t y, uint8_t buttons) {
    if (!win || !(buttons & 1u)) return;
    if (comp2_theme()->shell_mode == CAPY_SHELL_AGUAS && win->surface.width >= 360u) {
        struct mp_aguas_geom g;
        mp_aguas_layout(win->surface.width, win->surface.height, &g);
        for (int t = 0; t < 3; ++t) {
            if (mp_pt_in(&g.tabs[t], x, y)) { g_media.active_tab = t; compositor_invalidate(win->id); return; }
        }
        if (x >= g.qpanel.x) {
            if (g_media.active_tab == 2 && y >= g.list_y) {
                int a = (y - g.list_y) / 40;
                if (a == 0) fm_pick_audio(win);
                else if (a == 1) mp_start_tone();
            } else if (y >= g.list_y) {
                int idx = (y - g.list_y) / 38;
                if (idx >= 0 && (size_t)idx < g_media.count) {
                    int same = (g_media.selected == idx);
                    g_media.selected = idx;
                    if (same) (void)mp_play_selected();
                    compositor_invalidate(win->id);
                }
            }
            return;
        }
        if (mp_pt_in(&g.shuffle, x, y)) g_media.shuffle = !g_media.shuffle;
        else if (mp_pt_in(&g.repeat, x, y)) g_media.repeat = !g_media.repeat;
        else if (mp_pt_in(&g.prev, x, y)) {
            mp_stop_owned();
            if (g_media.selected > 0) g_media.selected--;
            else if (g_media.repeat && g_media.count > 0u) g_media.selected = (int)g_media.count - 1;
            (void)mp_play_selected();
        } else if (mp_pt_in(&g.play, x, y)) {
            mp_toggle();
        } else if (mp_pt_in(&g.next, x, y) && g_media.count > 0u) {
            if (g_media.shuffle && g_media.count > 1u) g_media.selected = (g_media.selected + 2) % (int)g_media.count;
            else if ((size_t)(g_media.selected + 1) < g_media.count) g_media.selected++;
            else if (g_media.repeat) g_media.selected = 0;
            (void)mp_play_selected();
        } else if (mp_pt_in(&g.vol_mute, x, y)) {
            if (g_media.volume > 0u) { g_media.saved_volume = g_media.volume; g_media.volume = 0u; }
            else g_media.volume = g_media.saved_volume ? g_media.saved_volume : 750u;
            (void)audio_service_set_global_volume(g_media.volume);
        } else if (x >= g.vol_track.x - 6 && x <= g.vol_track.x + (int32_t)g.vol_track.width + 6 &&
                   y >= g.vol_track.y - 10 && y <= g.vol_track.y + 14) {
            int32_t rel = x - g.vol_track.x;
            if (rel < 0) rel = 0;
            if (rel > (int32_t)g.vol_track.width) rel = (int32_t)g.vol_track.width;
            g_media.volume = (uint16_t)(((uint32_t)rel * 1000u) / (g.vol_track.width ? g.vol_track.width : 1u));
            (void)audio_service_set_global_volume(g_media.volume);
        } else if (mp_pt_in(&g.add_btn, x, y)) fm_pick_audio(win);
        compositor_invalidate(win->id);
        return;
    }
    if (y >= 35 && y < 35 + (int32_t)g_media.count * 26) {
        g_media.selected = (y - 35) / 26;
    } else if (y >= 262 && y < 290) {
        if (x >= 10 && x < 102) fm_pick_audio(win);
        else if (x >= 108 && x < 180) (void)mp_play_selected();
        else if (x >= 186 && x < 258) { mp_stop_owned(); g_media.progress = 0; mp_set_status(mp_t("Parado", "Stopped", "Detenido")); }
        else if (x >= 264 && x < 330) {
            g_media.volume = g_media.volume >= 100u ? g_media.volume - 100u : 0u;
            (void)audio_service_set_global_volume(g_media.volume);
            mp_set_status(mp_t("Volume reduzido", "Volume lowered", "Volumen reducido"));
        } else if (x >= 336 && x < 402) {
            g_media.volume = g_media.volume <= 900u ? g_media.volume + 100u : 1000u;
            (void)audio_service_set_global_volume(g_media.volume);
            mp_set_status(mp_t("Volume aumentado", "Volume raised", "Volumen aumentado"));
        } else if (x >= 408 && x < 512) mp_start_tone();
    }
    compositor_invalidate(win->id);
}

static void mp_hover(struct gui_window *win, int32_t x, int32_t y) {
    struct mp_aguas_geom g;
    int next = -1;
    if (!win || comp2_theme()->shell_mode != CAPY_SHELL_AGUAS || win->surface.width < 360u) {
        return;
    }
    mp_aguas_layout(win->surface.width, win->surface.height, &g);
    for (int t = 0; t < 3; ++t) {
        if (mp_pt_in(&g.tabs[t], x, y)) next = 20 + t;
    }
    if (next < 0 && x >= g.qpanel.x && y >= g.list_y) {
        if (g_media.active_tab == 2) {
            int a = (y - g.list_y) / 40;
            if (a >= 0 && a < 2) next = 100 + a;
        } else {
            int idx = (y - g.list_y) / 38;
            if (idx >= 0 && (size_t)idx < g_media.count) next = 100 + idx;
        }
    } else if (next < 0) {
        if (mp_pt_in(&g.prev, x, y)) next = 1;
        else if (mp_pt_in(&g.play, x, y)) next = 2;
        else if (mp_pt_in(&g.next, x, y)) next = 3;
        else if (mp_pt_in(&g.vol_mute, x, y)) next = 4;
        else if (mp_pt_in(&g.add_btn, x, y)) next = 6;
        else if (mp_pt_in(&g.shuffle, x, y)) next = 7;
        else if (mp_pt_in(&g.repeat, x, y)) next = 8;
    }
    if (next != g_media.hover_id) {
        g_media.hover_id = next;
        compositor_invalidate(win->id);
    }
}

static void mp_close(struct gui_window *win) {
    fm_picker_detach(win);
    mp_stop_owned();
    g_media.progress = 0;
    g_media.window = 0;
}

void media_player_open(void) {
    struct audio_service_status audio;
    if (g_media.window) {
        compositor_show_window(g_media.window->id);
        compositor_focus_window(g_media.window->id);
        return;
    }
    if (audio_service_get_status(&audio) == 0)
        g_media.volume = audio.global_volume;
    if (g_media.count == 0) {
        static const char *const presets[] = {
            "/Music/Capy Acoustic.ogg", "/Music/Capy Opera.ogg", "/Music/Capy Sound.ogg"
        };
        g_media.selected = -1;
        for (size_t i = 0; i < sizeof(presets) / sizeof(presets[0]); ++i) {
            struct vfs_stat st;
            if (vfs_stat_path(presets[i], &st) == VFS_OK && st.mode == VFS_MODE_FILE)
                (void)media_player_enqueue(presets[i]);
        }
        if (g_media.count) g_media.selected = 0;
    }
    g_media.window = compositor_create_window(
        "Media Player", 120, 84,
        (comp2_theme()->shell_mode == CAPY_SHELL_AGUAS) ? 600u : 540u,
        (comp2_theme()->shell_mode == CAPY_SHELL_AGUAS) ? 416u : 390u);
    if (!g_media.window) return;
    g_media.hover_id = -1;
    g_media.window->app_plaque_id = CAPY_PLAQUE_MEDIA;
    g_media.window->glass_style =
        (comp2_theme()->shell_mode == CAPY_SHELL_AGUAS) ? CAPY_GLASS_LIGHT
                                                        : CAPY_GLASS_NONE;
    g_media.window->user_data = &g_media;
    g_media.window->on_paint = mp_paint;
    g_media.window->on_key = mp_key;
    g_media.window->on_mouse = mp_mouse;
    g_media.window->on_hover = mp_hover;
    g_media.window->on_close = mp_close;
    mp_set_status(mp_t("Adicione WAV/OGG ou use o tom de teste",
                       "Add WAV/OGG or use the test tone",
                       "Agregue WAV/OGG o use el tono de prueba"));
    compositor_show_window(g_media.window->id);
    compositor_focus_window(g_media.window->id);
}

int media_player_open_path(const char *path) {
    media_player_open();
    if (!g_media.window || media_player_enqueue(path) != 0) return -1;
    compositor_invalidate(g_media.window->id);
    return mp_play_selected();
}

int media_player_smoke_roundtrip(void) {
    struct media_player_state saved = g_media;
    static const char *extra[] = {
        "/home/c.wav", "/home/d.wav", "/home/e.wav",
        "/home/f.wav", "/home/g.wav", "/home/h.wav"
    };
    size_t i;
    int result = 0;
    kmemzero(&g_media, sizeof(g_media));
    g_media.selected = -1;
    if (media_player_enqueue("/home/a.wav") != 0 ||
        media_player_enqueue("/home/b.wav") != 0 ||
        media_player_enqueue("/home/a.wav") != 0 ||
        g_media.count != 2u || g_media.selected != 0 ||
        !kstreq(mp_basename(g_media.queue[1]), "b.wav")) result = 1;
    if (media_player_enqueue(0) == 0 || media_player_enqueue("") == 0)
        result = 1;
    for (i = 0; i < sizeof(extra) / sizeof(extra[0]); ++i) {
        if (media_player_enqueue(extra[i]) != 0) result = 1;
    }
    if (media_player_enqueue("/home/a.wav") != 0 ||
        media_player_enqueue("/home/new.wav") == 0 ||
        g_media.count != MEDIA_PLAYER_QUEUE_MAX) result = 1;
    g_media = saved;
    return result;
}

#ifdef CAPYOS_MEDIA_PLAYER_SMOKE
#include "arch/x86_64/timebase.h"
#include "drivers/serial/serial_com1.h"
#include "gui/desktop_runtime.h"
#include "kernel/log/klog.h"
static uint64_t mp_smoke_started;
static unsigned mp_smoke_frames, mp_smoke_progress, mp_smoke_levels;
static unsigned mp_smoke_loading_frames;
static int mp_smoke_guarded;
static int mp_smoke_result = -1;

int media_player_smoke_start(void) {
    mp_smoke_started = x64_timebase_ticks_100hz();
    mp_smoke_frames = mp_smoke_progress = mp_smoke_levels = 0;
    mp_smoke_loading_frames = 0;
    mp_smoke_guarded = 0;
    mp_smoke_result = -1;
    com1_puts("[smoke] media-player-playlist starting\n");
    if (audio_service_smoke_preemption() != 0) {
        com1_puts("[smoke] media-player-playlist FAIL preemption-SIMD\n");
        desktop_stop();
        return -1;
    }
    com1_puts("[smoke] media-player-playlist preemption-SIMD ready\n");
#ifdef CAPYOS_BUILTIN_MUSIC_SMOKE
    media_player_open();
    if (!g_media.window || g_media.count != 3 || mp_play_selected() != 0) {
        com1_puts("[smoke] media-player-playlist FAIL presets\n");
        desktop_stop();
        return -1;
    }
#else
#ifdef CAPYOS_AUDIO_OGG_SMOKE
    const char *first_track = "/audio-smoke.ogg";
#else
    const char *first_track = "/audio-smoke.wav";
#endif
    media_player_open();
    /* Fixture smoke owns its queue; preset discovery is tested separately. */
    g_media.count = 0;
    g_media.selected = -1;
    if (media_player_open_path(first_track) != 0 ||
        media_player_enqueue("/audio-smoke-next.wav") != 0) {
        com1_puts("[smoke] media-player-playlist FAIL start\n");
        desktop_stop();
        return -1;
    }
#endif
    return 0;
}

void media_player_smoke_note_frame(void) {
    if (mp_smoke_result == 0) return;
    struct audio_service_status audio = {0};
#ifdef CAPYOS_BUILTIN_MUSIC_SMOKE
    const int tracks = 3;
    const uint64_t timeout = 60000u;
#else
    const int tracks = 2;
    const uint64_t timeout = 1500u;
#endif
    const unsigned all_tracks = (1u << tracks) - 1u;
    ++mp_smoke_frames;
    if (g_media.request) ++mp_smoke_loading_frames;
    if (g_media.auto_advance && !mp_smoke_guarded) {
#ifndef CAPYOS_DESKTOP_LOAD_SMOKE
        if (audio_service_smoke_guarded_playback() != 0) {
            com1_puts("[smoke] media-player-playlist FAIL guarded-DMA\n");
            mp_stop_owned();
            desktop_stop();
            return;
        }
        mp_smoke_guarded = 1;
        com1_puts("[smoke] media-player-playlist guarded-DMA ready\n");
#else
        mp_smoke_guarded = 1;
#endif
    }
    if (g_media.playing_index >= 0 && g_media.playing_index < tracks &&
        g_media.level_left > 0 && g_media.level_right > 0 &&
        g_media.level_left <= 32768u && g_media.level_right <= 32768u)
        mp_smoke_levels |= 1u << g_media.playing_index;
    if (g_media.playing_index >= 0 && g_media.playing_index < tracks &&
        g_media.progress > 0 && g_media.progress < 100)
        mp_smoke_progress |= 1u << g_media.playing_index;
    if (audio_service_get_status(&audio) == 0 && !audio.last_error &&
        audio.completed && !g_media.auto_advance && g_media.playing_index == tracks - 1 &&
        g_media.progress == 100 && mp_smoke_progress == all_tracks && mp_smoke_levels == all_tracks &&
        !g_media.level_left && !g_media.level_right && mp_smoke_frames >= 4u &&
        mp_smoke_loading_frames >= 2u) {
        mp_smoke_result = 0;
#ifdef CAPYOS_BUILTIN_MUSIC_SMOKE
        com1_puts("[smoke] media-player-playlist rendered-three-presets\n");
#else
        com1_puts("[smoke] media-player-playlist rendered-two-tracks\n");
#endif
#ifndef CAPYOS_DESKTOP_LOAD_SMOKE
        desktop_stop();
#endif
    } else if (audio.last_error || (!g_media.auto_advance && !g_media.request) ||
               x64_timebase_ticks_100hz() - mp_smoke_started > timeout) {
        com1_puts("[smoke] media-player-playlist FAIL playback-or-progress\n");
        klog_dump(com1_puts);
        mp_stop_owned();
        desktop_stop();
    }
}

int media_player_smoke_result(void) { return mp_smoke_result; }
#endif
