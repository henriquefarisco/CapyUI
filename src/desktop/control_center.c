#include "internal/aguas_shell.h"

#include "apps/media_player.h"
#include "apps/settings.h"
#include "audio/audio_service.h"
#include "core/system_init.h"
#include "net/stack.h"

#include <stddef.h>

#define CC_W 376
#define CC_BASE_H 414
#define CC_POWER_H 52

extern struct system_settings g_shell_settings;
static int g_cc_press_id = -1;

static void cc_bounds(struct gui_rect *out) {
  uint32_t sw = g_aguas.ds ? g_aguas.ds->screen_w : 1280u;
  int32_t x = (int32_t)sw - CC_W - 12;
  if (x < 8) x = 8;
  if (!out) return;
  out->x = x;
  out->y = AGUAS_MENUBAR_H + 6;
  out->width = CC_W;
  out->height = (uint32_t)(CC_BASE_H + (g_aguas.cc_power_open ? CC_POWER_H : 0));
}

static void cc_pct_str(uint32_t pct, char *out, size_t cap) {
  size_t p = 0u;
  char tmp[8];
  int tp = 0;
  if (!out || cap < 3u) return;
  if (pct > 100u) pct = 100u;
  if (pct == 0u) tmp[tp++] = '0';
  while (pct > 0u && tp < 7) {
    tmp[tp++] = (char)('0' + (pct % 10u));
    pct /= 10u;
  }
  for (int i = tp - 1; i >= 0 && p + 2u < cap; --i) out[p++] = tmp[i];
  out[p++] = '%';
  out[p] = '\0';
}

static void cc_draw_restart_icon(struct gui_surface *s,
                                 const struct gui_rect *clip,
                                 int32_t x, int32_t y, uint32_t color) {
  struct gui_rect ring = {x + 2, y + 2, 10u, 10u};
  comp2_stroke_rounded_rect(s, clip, &ring, 5u, 2u, color, 255u);
  comp2_draw_line_aa(s, clip, x + 11, y + 2, x + 11, y + 6, color, 255u);
  comp2_draw_line_aa(s, clip, x + 8, y + 6, x + 11, y + 6, color, 255u);
}

static void cc_paint_glass_card(struct gui_surface *s,
                                const struct gui_rect *clip,
                                const struct gui_rect *r, uint32_t radius,
                                int active, int hovered, int pressed,
                                const struct gui_theme_v2 *t2) {
  int opaque = (t2->reduce_transparency || t2->max_performance) ? 1 : 0;
  uint32_t bg, rim;
  uint8_t bg_a, rim_a, sheen_a;
  if (t2->dark_mode) {
    if (pressed) bg = 0x00101D2Au;
    else if (active && hovered) bg = 0x001F4A4Eu;
    else if (active) bg = 0x00183A3Eu;
    else if (hovered) bg = 0x001E3548u;
    else bg = 0x00162736u;
    bg_a = opaque ? 255u : ((active || hovered || pressed) ? 224u : 202u);
    rim = (active || hovered) ? 0x0064F7D9u : 0x009AF2F5u;
    rim_a = (active || hovered) ? 205u : 62u;
    sheen_a = opaque ? 0u : 38u;
  } else {
    if (pressed) bg = 0x00DFEFEAu;
    else if (active && hovered) bg = 0x00C6EEDEu;
    else if (active) bg = 0x00D8F4E7u;
    else if (hovered) bg = 0x00FFFFFFu;
    else bg = 0x00F3FAFAu;
    bg_a = opaque ? 255u : ((active || hovered || pressed) ? 236u : 212u);
    rim = (active || hovered) ? t2->accent : 0x00FFFFFFu;
    rim_a = (active || hovered) ? 215u : 175u;
    sheen_a = opaque ? 0u : 102u;
  }
  comp2_fill_rounded_rect(s, clip, r, radius, bg, bg_a);
  comp2_draw_glass_rim(s, clip, r, radius, rim, rim_a, sheen_a);
}

static void cc_paint_mini_toggle(struct gui_surface *s,
                                 const struct gui_rect *clip,
                                 int32_t x, int32_t y, int on,
                                 const struct gui_theme_v2 *t2) {
  struct gui_rect pill = {x, y, 30u, 16u};
  uint32_t track_c = on ? (t2->dark_mode ? 0x0022B89Cu : 0x000CA17Fu)
                        : (t2->dark_mode ? 0x00273A4Au : 0x00C4D2D6u);
  int32_t kx = on ? (x + 22) : (x + 8);
  comp2_fill_rounded_rect(s, clip, &pill, 8u, track_c, 255u);
  comp2_stroke_rounded_rect(s, clip, &pill, 8u, 1u,
                            on ? (t2->dark_mode ? 0x0064F7D9u : 0x000A8268u)
                               : t2->border_subtle,
                            165u);
  comp2_draw_circle_aa(s, clip, kx, y + 8, 6, 0x00FFFFFFu, 255u);
}

static void paint_slider_card(struct gui_surface *s, const struct gui_rect *clip,
                              const struct gui_rect *card, const char *title,
                              uint16_t icon, uint32_t pct, int hovered,
                              int dragging) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  int opaque = (t2->reduce_transparency || t2->max_performance) ? 1 : 0;
  char pbuf[8];
  uint32_t pw;
  struct gui_rect track = {card->x + 14, card->y + 38, card->width - 28u, 24u};
  uint32_t fill_w = (track.width * pct) / 100u;
  if (fill_w < 26u) fill_w = 26u;
  if (fill_w > track.width) fill_w = track.width;
  struct gui_rect fill = {track.x, track.y, fill_w, track.height};
  int32_t knob_x = track.x + (int32_t)fill_w - 12;
  uint32_t fill_base = t2->dark_mode ? 0x001EA68Cu : t2->accent;
  uint32_t fill_top = comp2_adjust_brightness(fill_base, 114u);
  uint32_t fill_bot = comp2_adjust_brightness(fill_base, 88u);
  uint32_t track_bg = t2->dark_mode ? 0x000D1B27u : 0x00D4E6E4u;
  uint32_t track_rim = t2->dark_mode ? 0x00335162u : 0x00AAC6C2u;
  int32_t knob_r = (dragging || hovered) ? 10 : 9;

  cc_paint_glass_card(s, clip, card, 14u, dragging, hovered, 0, t2);
  comp2_draw_text(s, clip, card->x + 14, card->y + 11, CAPY_FONT_BODY, title,
                  t2->text_primary, 255u);

  cc_pct_str(pct, pbuf, sizeof(pbuf));
  pw = comp2_measure_text(CAPY_FONT_CAPTION, pbuf);
  {
    struct gui_rect badge = {card->x + (int32_t)card->width - (int32_t)pw - 24,
                             card->y + 10, pw + 12u, 20u};
    comp2_fill_rounded_rect(s, clip, &badge, 6u,
                            t2->dark_mode ? 0x00122230u : 0x00E4F2EFu,
                            opaque ? 255u : 210u);
    comp2_draw_text(s, clip, badge.x + 6, badge.y + 3, CAPY_FONT_CAPTION,
                    pbuf, t2->text_secondary, 255u);
  }

  comp2_fill_rounded_rect(s, clip, &track, 12u, track_bg,
                          opaque ? 255u : 225u);
  comp2_stroke_rounded_rect(s, clip, &track, 12u, 1u, track_rim, 155u);
  comp2_fill_rounded_rect_vgrad(s, clip, &fill, 12u, fill_top, fill_bot, 245u);
  comp2_draw_glass_rim(s, clip, &fill, 12u,
                       t2->dark_mode ? 0x0064F7D9u : 0x00FFFFFFu,
                       t2->dark_mode ? 135u : 85u,
                       opaque ? 0u : 72u);
  comp2_draw_icon(s, clip, track.x + 7, track.y + 4, 16u, icon, 0x00FFFFFFu,
                  255u);

  if (!opaque) {
    struct gui_rect kbox = {knob_x - knob_r, track.y + 12 - knob_r,
                            (uint32_t)(knob_r * 2), (uint32_t)(knob_r * 2)};
    comp2_draw_shadow(s, clip, &kbox, (uint32_t)knob_r, 1, 3u,
                      0x00020B12u, 65u);
  }
  comp2_draw_circle_aa(s, clip, knob_x, track.y + 12, knob_r, 0x00FFFFFFu, 255u);
  {
    struct gui_rect kring = {knob_x - knob_r, track.y + 12 - knob_r,
                             (uint32_t)(knob_r * 2 + 1),
                             (uint32_t)(knob_r * 2 + 1)};
    comp2_stroke_rounded_rect(s, clip, &kring, (uint32_t)knob_r, 1u,
                              t2->dark_mode ? 0x0064F7D9u : 0x000D876Eu,
                              dragging ? 235u : 150u);
  }
}

void aguas_control_center_paint(struct gui_surface *s) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  const struct gui_rect *clip = comp2_render_clip();
  struct gui_rect panel;
  struct net_stack_status ns;
  struct audio_service_status audio;
  int opaque = (t2->reduce_transparency || t2->max_performance) ? 1 : 0;
  int net_ok = (net_stack_status(&ns) == 0 && ns.ready) ? 1 : 0;
  uint32_t vol_pct = g_shell_settings.volume_pct <= 100u ? g_shell_settings.volume_pct : 80u;
  int playing = 0;
  int32_t body_h = (int32_t)comp2_text_line_height(CAPY_FONT_BODY);
  if (audio_service_get_status(&audio) == 0) {
    vol_pct = (uint32_t)((audio.global_volume + 5u) / 10u);
    if (vol_pct > 100u) vol_pct = 100u;
    playing = audio.playing ? 1 : 0;
  }

  cc_bounds(&panel);
  aguas_draw_glass_panel(s, &panel, 22u, t2->dark_mode ? 204u : 188u);
  if (!opaque) {
    struct gui_rect inner = {panel.x + 1, panel.y + 1,
                             panel.width > 2u ? panel.width - 2u : panel.width,
                             panel.height > 2u ? panel.height - 2u : panel.height};
    comp2_stroke_rounded_rect(s, clip, &inner, 21u, 1u, 0x00FFFFFFu,
                              t2->dark_mode ? 34u : 82u);
  }

  /* Row 1: Rede + Silencio toggle cards */
  {
    struct gui_rect c_net = {panel.x + 14, panel.y + 14, 168u, 74u};
    struct gui_rect c_dnd = {panel.x + 194, panel.y + 14, 168u, 74u};
    struct gui_rect b_net = {c_net.x + 12, c_net.y + 19, 36u, 36u};
    struct gui_rect b_dnd = {c_dnd.x + 12, c_dnd.y + 19, 36u, 36u};
    uint32_t acc_base = t2->dark_mode ? 0x001EA68Cu : t2->accent;
    uint32_t acc_top = comp2_adjust_brightness(acc_base, 114u);
    uint32_t acc_bot = comp2_adjust_brightness(acc_base, 86u);
    uint32_t off_bg = t2->dark_mode ? 0x00243647u : 0x00DFECEAu;

    cc_paint_glass_card(s, clip, &c_net, 14u, 0, g_aguas.cc_hover_id == 1,
                        g_cc_press_id == 1, t2);
    if (net_ok) {
      comp2_fill_rounded_rect_vgrad(s, clip, &b_net, 18u, acc_top, acc_bot, 255u);
      comp2_stroke_rounded_rect(s, clip, &b_net, 18u, 1u,
                                t2->dark_mode ? 0x0064F7D9u : 0x00FFFFFFu,
                                t2->dark_mode ? 130u : 80u);
    } else {
      comp2_fill_rounded_rect(s, clip, &b_net, 18u, off_bg, 255u);
    }
    comp2_draw_icon(s, clip, b_net.x + 9, b_net.y + 9, 18u,
                    net_ok ? CAPY_ICON_WIFI : CAPY_ICON_WIFI_OFF,
                    net_ok ? 0x00FFFFFFu : t2->text_secondary, 255u);
    comp2_draw_text(s, clip, c_net.x + 56, c_net.y + 18, CAPY_FONT_BODY,
                    "Rede", t2->text_primary, 255u);
    comp2_draw_text(s, clip, c_net.x + 56, c_net.y + 39, CAPY_FONT_CAPTION,
                    net_ok ? "Conectada" : "Sem enlace", t2->text_secondary,
                    255u);

    cc_paint_glass_card(s, clip, &c_dnd, 14u, g_aguas.cc_dnd,
                        g_aguas.cc_hover_id == 2, g_cc_press_id == 2, t2);
    if (g_aguas.cc_dnd) {
      comp2_fill_rounded_rect_vgrad(s, clip, &b_dnd, 18u, acc_top, acc_bot, 255u);
      comp2_stroke_rounded_rect(s, clip, &b_dnd, 18u, 1u,
                                t2->dark_mode ? 0x0064F7D9u : 0x00FFFFFFu,
                                t2->dark_mode ? 130u : 80u);
    } else {
      comp2_fill_rounded_rect(s, clip, &b_dnd, 18u, off_bg, 255u);
    }
    comp2_draw_icon(s, clip, b_dnd.x + 9, b_dnd.y + 9, 18u, CAPY_ICON_MOON,
                    g_aguas.cc_dnd ? 0x00FFFFFFu : t2->text_secondary, 255u);
    comp2_draw_text(s, clip, c_dnd.x + 56, c_dnd.y + 18, CAPY_FONT_BODY,
                    "Sil\xc3\xaa" "ncio", t2->text_primary, 255u);
    comp2_draw_text(s, clip, c_dnd.x + 56, c_dnd.y + 39, CAPY_FONT_CAPTION,
                    g_aguas.cc_dnd ? "Ativo" : "Desativado",
                    t2->text_secondary, 255u);
    cc_paint_mini_toggle(s, clip, c_dnd.x + 128, c_dnd.y + 10,
                         g_aguas.cc_dnd, t2);
  }

  /* Row 2: Brilho slider */
  {
    struct gui_rect r_br = {panel.x + 14, panel.y + 100, CC_W - 28u, 74u};
    paint_slider_card(s, clip, &r_br, "Brilho", CAPY_ICON_SUN,
                      t2->brightness_pct, g_aguas.cc_hover_id == 3,
                      g_aguas.cc_drag_slider == 1);
  }

  /* Row 3: Volume slider */
  {
    struct gui_rect r_vol = {panel.x + 14, panel.y + 186, CC_W - 28u, 74u};
    paint_slider_card(s, clip, &r_vol, "Som",
                      vol_pct == 0u ? CAPY_ICON_VOLUME_OFF : CAPY_ICON_VOLUME,
                      vol_pct, g_aguas.cc_hover_id == 4,
                      g_aguas.cc_drag_slider == 2);
  }

  /* Row 4: Now Playing card */
  {
    struct gui_rect r_mp = {panel.x + 14, panel.y + 272, CC_W - 28u, 82u};
    struct gui_rect b_prev = {r_mp.x + 216, r_mp.y + 23, 34u, 34u};
    struct gui_rect b_play = {r_mp.x + 256, r_mp.y + 21, 38u, 38u};
    struct gui_rect b_next = {r_mp.x + 300, r_mp.y + 23, 34u, 34u};
    uint32_t sub_bg = t2->dark_mode ? 0x00223446u : 0x00E4F1EEu;
    uint32_t sub_hov = t2->dark_mode ? 0x002C445Au : 0x00D0E8E2u;
    uint32_t play_base = t2->dark_mode ? 0x001EA68Cu : 0x000F826Fu;
    uint32_t play_top = comp2_adjust_brightness(
        play_base, g_aguas.cc_hover_id == 6 ? 124u : 112u);
    uint32_t play_bot = comp2_adjust_brightness(
        play_base, g_cc_press_id == 6 ? 76u : 86u);

    cc_paint_glass_card(s, clip, &r_mp, 14u, playing, 0, 0, t2);
    comp2_draw_app_plaque(s, clip, r_mp.x + 12, r_mp.y + 19, 44u,
                          CAPY_PLAQUE_MEDIA, 255u);
    comp2_draw_text(s, clip, r_mp.x + 66, r_mp.y + 20, CAPY_FONT_BODY,
                    playing ? "Reproduzindo" : "Capy Acoustic",
                    t2->text_primary, 255u);
    comp2_draw_text(s, clip, r_mp.x + 66, r_mp.y + 42, CAPY_FONT_CAPTION,
                    playing ? "\xc3\x81" "udio 48 kHz" : "Reprodutor de M\xc3\xad" "dia",
                    t2->text_secondary, 255u);

    comp2_fill_rounded_rect(s, clip, &b_prev, 17u,
                            g_aguas.cc_hover_id == 5 ? sub_hov : sub_bg, 240u);
    comp2_stroke_rounded_rect(s, clip, &b_prev, 17u, 1u,
                              g_aguas.cc_hover_id == 5 ? t2->accent : t2->border_subtle,
                              155u);
    comp2_draw_icon(s, clip, b_prev.x + 9, b_prev.y + 9, 16u,
                    CAPY_ICON_SKIP_PREVIOUS, t2->text_primary, 255u);

    comp2_fill_rounded_rect_vgrad(s, clip, &b_play, 19u, play_top, play_bot, 255u);
    comp2_stroke_rounded_rect(s, clip, &b_play, 19u, 1u,
                              t2->dark_mode ? 0x0064F7D9u : 0x00FFFFFFu,
                              t2->dark_mode ? 155u : 95u);
    comp2_draw_icon(s, clip, b_play.x + 10, b_play.y + 10, 18u,
                    playing ? CAPY_ICON_PAUSE : CAPY_ICON_PLAY,
                    0x00FFFFFFu, 255u);

    comp2_fill_rounded_rect(s, clip, &b_next, 17u,
                            g_aguas.cc_hover_id == 7 ? sub_hov : sub_bg, 240u);
    comp2_stroke_rounded_rect(s, clip, &b_next, 17u, 1u,
                              g_aguas.cc_hover_id == 7 ? t2->accent : t2->border_subtle,
                              155u);
    comp2_draw_icon(s, clip, b_next.x + 9, b_next.y + 9, 16u,
                    CAPY_ICON_SKIP_NEXT, t2->text_primary, 255u);
  }

  /* Row 5: Modo (Claro/Escuro) + Energia + Ajustes buttons */
  {
    struct gui_rect b_thm = {panel.x + 14, panel.y + 366, 112u, 36u};
    struct gui_rect b_pwr = {panel.x + 132, panel.y + 366, 112u, 36u};
    struct gui_rect b_set = {panel.x + 250, panel.y + 366, 112u, 36u};
    int32_t ty = b_thm.y + (36 - body_h) / 2;

    cc_paint_glass_card(s, clip, &b_thm, 12u, 0, g_aguas.cc_hover_id == 8,
                        g_cc_press_id == 8, t2);
    comp2_draw_icon(s, clip, b_thm.x + 12, b_thm.y + 10, 16u,
                    t2->dark_mode ? CAPY_ICON_SUN : CAPY_ICON_MOON,
                    t2->dark_mode ? 0x0064F7D9u : t2->accent, 255u);
    comp2_draw_text(s, clip, b_thm.x + 34, ty, CAPY_FONT_BODY,
                    t2->dark_mode ? "Claro" : "Escuro", t2->text_primary, 255u);

    cc_paint_glass_card(s, clip, &b_pwr, 12u, g_aguas.cc_power_open,
                        g_aguas.cc_hover_id == 9, g_cc_press_id == 9, t2);
    comp2_draw_icon(s, clip, b_pwr.x + 12, b_pwr.y + 10, 16u, CAPY_ICON_POWER,
                    g_aguas.cc_power_open
                        ? (t2->dark_mode ? 0x0064F7D9u : t2->accent)
                        : t2->text_primary,
                    255u);
    comp2_draw_text(s, clip, b_pwr.x + 34, ty, CAPY_FONT_BODY,
                    "Energia", t2->text_primary, 255u);

    cc_paint_glass_card(s, clip, &b_set, 12u, 0, g_aguas.cc_hover_id == 10,
                        g_cc_press_id == 10, t2);
    comp2_draw_icon(s, clip, b_set.x + 12, b_set.y + 10, 16u,
                    CAPY_ICON_SETTINGS, t2->text_primary, 255u);
    comp2_draw_text(s, clip, b_set.x + 34, ty, CAPY_FONT_BODY,
                    "Ajustes", t2->text_primary, 255u);
  }

  if (g_aguas.cc_power_open) {
    static const char *const plabels[3] = {"Sair", "Reiniciar", "Desligar"};
    for (int i = 0; i < 3; ++i) {
      struct gui_rect pb = {panel.x + 14 + i * 118, panel.y + 412, 110u, 34u};
      int hov = (g_aguas.cc_hover_id == 11 + i);
      int prs = (g_cc_press_id == 11 + i);
      uint32_t fg = (i == 2) ? 0x00FFFFFFu : t2->text_primary;
      uint32_t tw = comp2_measure_text(CAPY_FONT_BODY, plabels[i]);
      int32_t content_w = 18 + (int32_t)tw;
      int32_t sx = pb.x + ((int32_t)pb.width - content_w) / 2;
      int32_t ty = pb.y + (34 - body_h) / 2;
      if (i == 2) {
        uint32_t dt = prs ? 0x00A6242Du : (hov ? 0x00E44D56u : 0x00D33B44u);
        uint32_t db = prs ? 0x008A1C24u : (hov ? 0x00C2343Du : 0x00A82831u);
        comp2_fill_rounded_rect_vgrad(s, clip, &pb, 10u, dt, db, 248u);
        comp2_draw_glass_rim(s, clip, &pb, 10u, 0x00FF8A92u,
                             hov ? 200u : 130u, opaque ? 0u : 68u);
      } else {
        cc_paint_glass_card(s, clip, &pb, 10u, 0, hov, prs, t2);
      }
      if (i == 0) {
        comp2_draw_icon(s, clip, sx, pb.y + 10, 14u, CAPY_ICON_LOGOUT, fg, 255u);
      } else if (i == 1) {
        cc_draw_restart_icon(s, clip, sx, pb.y + 10, fg);
      } else {
        comp2_draw_icon(s, clip, sx, pb.y + 10, 14u, CAPY_ICON_POWER, fg, 255u);
      }
      comp2_draw_text(s, clip, sx + 18, ty, CAPY_FONT_BODY, plabels[i],
                      fg, 255u);
    }
  }
}

static void cc_apply_slider_x(int slider, int32_t x, const struct gui_rect *panel) {
  int32_t tx0 = panel->x + 28;
  int32_t tw = (int32_t)panel->width - 56;
  int32_t pct;
  if (tw <= 0) return;
  pct = ((x - tx0) * 100) / tw;
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;

  if (slider == 1) {
    const struct gui_theme_v2 *t2 = comp2_theme();
    uint8_t br = (uint8_t)(pct < 25 ? 25 : pct);
    g_shell_settings.brightness_pct = br;
    comp2_set_visual_prefs(t2->accent, t2->wallpaper_id,
                           t2->reduce_transparency, t2->reduce_motion,
                           t2->max_performance, t2->shell_mode, br);
    compositor_invalidate_all();
  } else if (slider == 2) {
    g_shell_settings.volume_pct = (uint8_t)pct;
    (void)audio_service_set_global_volume((uint16_t)(pct * 10));
    compositor_invalidate_all();
  }
}

int aguas_control_center_handle_mouse_down(int32_t x, int32_t y) {
  struct gui_rect panel;
  struct gui_rect c_net, c_dnd, tr_br, tr_vol, r_mp, b_play, b_thm, b_pwr, b_set;
  cc_bounds(&panel);
  if (!aguas_pt_in_rect(x, y, &panel)) return 0;

  c_net = (struct gui_rect){panel.x + 14, panel.y + 14, 168u, 74u};
  c_dnd = (struct gui_rect){panel.x + 194, panel.y + 14, 168u, 74u};
  tr_br = (struct gui_rect){panel.x + 20, panel.y + 132, CC_W - 40u, 34u};
  tr_vol = (struct gui_rect){panel.x + 20, panel.y + 218, CC_W - 40u, 34u};
  r_mp = (struct gui_rect){panel.x + 14, panel.y + 272, CC_W - 28u, 82u};
  b_play = (struct gui_rect){r_mp.x + 250, r_mp.y + 18, 46u, 46u};
  b_thm = (struct gui_rect){panel.x + 14, panel.y + 366, 112u, 36u};
  b_pwr = (struct gui_rect){panel.x + 132, panel.y + 366, 112u, 36u};
  b_set = (struct gui_rect){panel.x + 250, panel.y + 366, 112u, 36u};

  if (aguas_pt_in_rect(x, y, &c_net)) {
    g_cc_press_id = 1;
    aguas_shell_close_overlays();
    settings_open();
    return 1;
  }
  if (aguas_pt_in_rect(x, y, &c_dnd)) {
    g_cc_press_id = 2;
    g_aguas.cc_dnd = !g_aguas.cc_dnd;
    compositor_invalidate_all();
    return 1;
  }
  if (aguas_pt_in_rect(x, y, &tr_br)) {
    g_aguas.cc_drag_slider = 1;
    cc_apply_slider_x(1, x, &panel);
    return 1;
  }
  if (aguas_pt_in_rect(x, y, &tr_vol)) {
    g_aguas.cc_drag_slider = 2;
    cc_apply_slider_x(2, x, &panel);
    return 1;
  }
  if (aguas_pt_in_rect(x, y, &b_play)) {
    struct audio_service_status audio;
    g_cc_press_id = 6;
    if (audio_service_get_status(&audio) == 0 && audio.playing &&
        audio.active_app_id != 0u) {
      (void)audio_service_stop_app(audio.active_app_id);
      compositor_invalidate_all();
    } else {
      aguas_shell_close_overlays();
      media_player_open();
    }
    return 1;
  }
  if (aguas_pt_in_rect(x, y, &r_mp)) {
    aguas_shell_close_overlays();
    media_player_open();
    return 1;
  }
  if (aguas_pt_in_rect(x, y, &b_thm)) {
    uint8_t next_dark = comp2_theme()->dark_mode ? 0u : 1u;
    g_cc_press_id = 8;
    g_shell_settings.dark_mode = next_dark;
    comp2_set_dark_mode(next_dark);
    (void)system_save_settings(&g_shell_settings);
    compositor_invalidate_all();
    return 1;
  }
  if (aguas_pt_in_rect(x, y, &b_pwr)) {
    g_cc_press_id = 9;
    g_aguas.cc_power_open = !g_aguas.cc_power_open;
    compositor_invalidate_all();
    return 1;
  }
  if (aguas_pt_in_rect(x, y, &b_set)) {
    g_cc_press_id = 10;
    aguas_shell_close_overlays();
    settings_open();
    return 1;
  }
  if (g_aguas.cc_power_open) {
    for (int i = 0; i < 3; ++i) {
      struct gui_rect pb = {panel.x + 14 + i * 118, panel.y + 412, 110u, 34u};
      if (aguas_pt_in_rect(x, y, &pb)) {
        g_cc_press_id = 11 + i;
        aguas_shell_close_overlays();
        if (i == 0) aguas_shell_trigger_logout();
        else if (i == 1) aguas_shell_trigger_reboot();
        else aguas_shell_trigger_shutdown();
        return 1;
      }
    }
  }
  return 1;
}

int aguas_control_center_handle_mouse_move(int32_t x, int32_t y, uint8_t btns) {
  struct gui_rect panel;
  int next_hover = -1;
  cc_bounds(&panel);
  if (g_aguas.cc_drag_slider && (btns & 1u)) {
    cc_apply_slider_x(g_aguas.cc_drag_slider, x, &panel);
    return 1;
  }
  if (aguas_pt_in_rect(x, y, &panel)) {
    struct gui_rect r_mp = {panel.x + 14, panel.y + 272, CC_W - 28u, 82u};
    struct gui_rect c_net = {panel.x + 14, panel.y + 14, 168u, 74u};
    struct gui_rect c_dnd = {panel.x + 194, panel.y + 14, 168u, 74u};
    struct gui_rect r_br = {panel.x + 14, panel.y + 100, CC_W - 28u, 74u};
    struct gui_rect r_vol = {panel.x + 14, panel.y + 186, CC_W - 28u, 74u};
    struct gui_rect b_prev = {r_mp.x + 216, r_mp.y + 23, 34u, 34u};
    struct gui_rect b_play = {r_mp.x + 256, r_mp.y + 21, 38u, 38u};
    struct gui_rect b_next = {r_mp.x + 300, r_mp.y + 23, 34u, 34u};
    struct gui_rect b_thm = {panel.x + 14, panel.y + 366, 112u, 36u};
    struct gui_rect b_pwr = {panel.x + 132, panel.y + 366, 112u, 36u};
    struct gui_rect b_set = {panel.x + 250, panel.y + 366, 112u, 36u};
    if (aguas_pt_in_rect(x, y, &c_net)) next_hover = 1;
    else if (aguas_pt_in_rect(x, y, &c_dnd)) next_hover = 2;
    else if (aguas_pt_in_rect(x, y, &r_br)) next_hover = 3;
    else if (aguas_pt_in_rect(x, y, &r_vol)) next_hover = 4;
    else if (aguas_pt_in_rect(x, y, &b_prev)) next_hover = 5;
    else if (aguas_pt_in_rect(x, y, &b_play)) next_hover = 6;
    else if (aguas_pt_in_rect(x, y, &b_next)) next_hover = 7;
    else if (aguas_pt_in_rect(x, y, &b_thm)) next_hover = 8;
    else if (aguas_pt_in_rect(x, y, &b_pwr)) next_hover = 9;
    else if (aguas_pt_in_rect(x, y, &b_set)) next_hover = 10;
    else if (g_aguas.cc_power_open) {
      for (int i = 0; i < 3; ++i) {
        struct gui_rect pb = {panel.x + 14 + i * 118, panel.y + 412, 110u, 34u};
        if (aguas_pt_in_rect(x, y, &pb)) { next_hover = 11 + i; break; }
      }
    }
  }
  if (next_hover != g_aguas.cc_hover_id) {
    g_aguas.cc_hover_id = next_hover;
    compositor_invalidate_all();
  }
  return next_hover >= 0;
}

void aguas_control_center_handle_mouse_up(void) {
  int dirty = (g_aguas.cc_drag_slider != 0 || g_cc_press_id >= 0);
  g_aguas.cc_drag_slider = 0;
  g_cc_press_id = -1;
  if (dirty) compositor_invalidate_all();
}
