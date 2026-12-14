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

static uint32_t cc_hover_bg(uint32_t base, int hovered) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  if (!hovered) return base;
  return comp2_adjust_brightness(base, t2->dark_mode ? 118u : 94u);
}

static void paint_slider_card(struct gui_surface *s, const struct gui_rect *card,
                              const char *title, uint16_t icon,
                              uint32_t pct, int hovered) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  char pbuf[8];
  uint32_t pw;
  struct gui_rect track = {card->x + 14, card->y + 38, card->width - 28u, 24u};
  uint32_t fill_w = (track.width * pct) / 100u;
  if (fill_w < 24u) fill_w = 24u;
  if (fill_w > track.width) fill_w = track.width;
  struct gui_rect fill = {track.x, track.y, fill_w, track.height};
  int32_t knob_x = track.x + (int32_t)fill_w - 12;

  comp2_fill_rounded_rect(s, NULL, card, 14u, cc_hover_bg(t2->card_bg, hovered),
                          t2->dark_mode ? 215u : 235u);
  comp2_stroke_rounded_rect(s, NULL, card, 14u, 1u,
                            hovered ? t2->accent : t2->border_subtle,
                            hovered ? 220u : 180u);
  comp2_draw_text(s, NULL, card->x + 14, card->y + 12, CAPY_FONT_BODY, title,
                  t2->text_primary, 255u);
  cc_pct_str(pct, pbuf, sizeof(pbuf));
  pw = comp2_measure_text(CAPY_FONT_CAPTION, pbuf);
  comp2_draw_text(s, NULL, card->x + (int32_t)card->width - (int32_t)pw - 14,
                  card->y + 13, CAPY_FONT_CAPTION, pbuf, t2->text_secondary,
                  255u);

  comp2_fill_rounded_rect(s, NULL, &track, 12u, t2->sidebar_bg, 255u);
  comp2_stroke_rounded_rect(s, NULL, &track, 12u, 1u, t2->border_subtle, 160u);
  comp2_fill_rounded_rect(s, NULL, &fill, 12u, t2->accent, 235u);
  comp2_draw_icon(s, NULL, track.x + 7, track.y + 4, 16u, icon, 0x00FFFFFFu,
                  255u);
  comp2_draw_circle_aa(s, NULL, knob_x, track.y + 12, 9, 0x00FFFFFFu, 255u);
}

void aguas_control_center_paint(struct gui_surface *s) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  struct gui_rect panel;
  struct net_stack_status ns;
  struct audio_service_status audio;
  int net_ok = (net_stack_status(&ns) == 0 && ns.ready) ? 1 : 0;
  uint32_t vol_pct = g_shell_settings.volume_pct <= 100u ? g_shell_settings.volume_pct : 80u;
  int playing = 0;
  if (audio_service_get_status(&audio) == 0) {
    vol_pct = (uint32_t)((audio.global_volume + 5u) / 10u);
    if (vol_pct > 100u) vol_pct = 100u;
    playing = audio.playing ? 1 : 0;
  }

  cc_bounds(&panel);
  aguas_draw_glass_panel(s, &panel, 20u, t2->dark_mode ? 228u : 220u);

  /* Row 1: Rede + Nao perturbe cards */
  {
    struct gui_rect c_net = {panel.x + 14, panel.y + 14, 168u, 74u};
    struct gui_rect c_dnd = {panel.x + 194, panel.y + 14, 168u, 74u};
    struct gui_rect b_net = {c_net.x + 12, c_net.y + 19, 36u, 36u};
    struct gui_rect b_dnd = {c_dnd.x + 12, c_dnd.y + 19, 36u, 36u};
    uint32_t on_acc = t2->dark_mode ? 0x000A191Eu : 0x00FFFFFFu;
    int h1 = (g_aguas.cc_hover_id == 1);
    int h2 = (g_aguas.cc_hover_id == 2);

    comp2_fill_rounded_rect(s, NULL, &c_net, 14u, cc_hover_bg(t2->card_bg, h1), 228u);
    comp2_stroke_rounded_rect(s, NULL, &c_net, 14u, 1u,
                              h1 ? t2->accent : t2->border_subtle, h1 ? 220u : 180u);
    comp2_fill_rounded_rect(s, NULL, &b_net, 18u,
                            net_ok ? t2->accent : t2->sidebar_bg, 255u);
    comp2_draw_icon(s, NULL, b_net.x + 9, b_net.y + 9, 18u,
                    net_ok ? CAPY_ICON_WIFI : CAPY_ICON_WIFI_OFF,
                    net_ok ? on_acc : t2->text_secondary, 255u);
    comp2_draw_text(s, NULL, c_net.x + 56, c_net.y + 18, CAPY_FONT_BODY,
                    "Rede", t2->text_primary, 255u);
    comp2_draw_text(s, NULL, c_net.x + 56, c_net.y + 39, CAPY_FONT_CAPTION,
                    net_ok ? "Conectada" : "Sem enlace", t2->text_secondary,
                    255u);

    comp2_fill_rounded_rect(s, NULL, &c_dnd, 14u, cc_hover_bg(t2->card_bg, h2), 228u);
    comp2_stroke_rounded_rect(s, NULL, &c_dnd, 14u, 1u,
                              (g_aguas.cc_dnd || h2) ? t2->accent : t2->border_subtle,
                              210u);
    comp2_fill_rounded_rect(s, NULL, &b_dnd, 18u,
                            g_aguas.cc_dnd ? t2->accent : t2->sidebar_bg, 255u);
    comp2_draw_icon(s, NULL, b_dnd.x + 9, b_dnd.y + 9, 18u, CAPY_ICON_MOON,
                    g_aguas.cc_dnd ? on_acc : t2->text_secondary, 255u);
    comp2_draw_text(s, NULL, c_dnd.x + 56, c_dnd.y + 18, CAPY_FONT_BODY,
                    "Sil\xc3\xaa" "ncio", t2->text_primary, 255u);
    comp2_draw_text(s, NULL, c_dnd.x + 56, c_dnd.y + 39, CAPY_FONT_CAPTION,
                    g_aguas.cc_dnd ? "Ativo" : "Desativado",
                    t2->text_secondary, 255u);
  }

  /* Row 2: Brilho slider */
  {
    struct gui_rect r_br = {panel.x + 14, panel.y + 100, CC_W - 28u, 74u};
    paint_slider_card(s, &r_br, "Brilho", CAPY_ICON_SUN, t2->brightness_pct,
                      g_aguas.cc_hover_id == 3);
  }

  /* Row 3: Volume slider */
  {
    struct gui_rect r_vol = {panel.x + 14, panel.y + 186, CC_W - 28u, 74u};
    paint_slider_card(s, &r_vol, "Som",
                      vol_pct == 0u ? CAPY_ICON_VOLUME_OFF : CAPY_ICON_VOLUME,
                      vol_pct, g_aguas.cc_hover_id == 4);
  }

  /* Row 4: Now Playing card */
  {
    struct gui_rect r_mp = {panel.x + 14, panel.y + 272, CC_W - 28u, 82u};
    struct gui_rect b_prev = {r_mp.x + 216, r_mp.y + 23, 34u, 34u};
    struct gui_rect b_play = {r_mp.x + 256, r_mp.y + 21, 38u, 38u};
    struct gui_rect b_next = {r_mp.x + 300, r_mp.y + 23, 34u, 34u};

    comp2_fill_rounded_rect(s, NULL, &r_mp, 14u, t2->card_bg, 225u);
    comp2_stroke_rounded_rect(s, NULL, &r_mp, 14u, 1u, t2->border_subtle, 180u);
    comp2_draw_app_plaque(s, NULL, r_mp.x + 12, r_mp.y + 19, 44u,
                          CAPY_PLAQUE_MEDIA, 255u);
    comp2_draw_text(s, NULL, r_mp.x + 66, r_mp.y + 20, CAPY_FONT_BODY,
                    playing ? "Reproduzindo" : "Capy Acoustic",
                    t2->text_primary, 255u);
    comp2_draw_text(s, NULL, r_mp.x + 66, r_mp.y + 42, CAPY_FONT_CAPTION,
                    playing ? "\xc3\x81" "udio 48 kHz" : "Reprodutor de M\xc3\xad" "dia",
                    t2->text_secondary, 255u);

    comp2_fill_rounded_rect(s, NULL, &b_prev, 17u,
                            cc_hover_bg(t2->sidebar_bg, g_aguas.cc_hover_id == 5),
                            245u);
    comp2_draw_icon(s, NULL, b_prev.x + 9, b_prev.y + 9, 16u,
                    CAPY_ICON_SKIP_PREVIOUS, t2->text_primary, 255u);

    comp2_fill_rounded_rect(s, NULL, &b_play, 19u,
                            g_aguas.cc_hover_id == 6
                                ? comp2_adjust_brightness(t2->accent, 115u)
                                : t2->accent,
                            255u);
    comp2_draw_icon(s, NULL, b_play.x + 10, b_play.y + 10, 18u,
                    playing ? CAPY_ICON_PAUSE : CAPY_ICON_PLAY,
                    t2->dark_mode ? 0x000A191Eu : 0x00FFFFFFu,
                    255u);

    comp2_fill_rounded_rect(s, NULL, &b_next, 17u,
                            cc_hover_bg(t2->sidebar_bg, g_aguas.cc_hover_id == 7),
                            245u);
    comp2_draw_icon(s, NULL, b_next.x + 9, b_next.y + 9, 16u,
                    CAPY_ICON_SKIP_NEXT, t2->text_primary, 255u);
  }

  /* Row 5: Modo (Claro/Escuro) + Energia + Ajustes buttons */
  {
    struct gui_rect b_thm = {panel.x + 14, panel.y + 366, 112u, 36u};
    struct gui_rect b_pwr = {panel.x + 132, panel.y + 366, 112u, 36u};
    struct gui_rect b_set = {panel.x + 250, panel.y + 366, 112u, 36u};

    comp2_fill_rounded_rect(s, NULL, &b_thm, 12u,
                            cc_hover_bg(t2->card_bg, g_aguas.cc_hover_id == 8),
                            235u);
    comp2_stroke_rounded_rect(s, NULL, &b_thm, 12u, 1u,
                              g_aguas.cc_hover_id == 8 ? t2->accent : t2->border_subtle,
                              195u);
    comp2_draw_icon(s, NULL, b_thm.x + 12, b_thm.y + 10, 16u,
                    t2->dark_mode ? CAPY_ICON_SUN : CAPY_ICON_MOON,
                    t2->accent, 255u);
    comp2_draw_text(s, NULL, b_thm.x + 34, b_thm.y + 10, CAPY_FONT_BODY,
                    t2->dark_mode ? "Claro" : "Escuro", t2->text_primary, 255u);

    comp2_fill_rounded_rect(s, NULL, &b_pwr, 12u,
                            g_aguas.cc_power_open
                                ? t2->selection_bg
                                : cc_hover_bg(t2->card_bg, g_aguas.cc_hover_id == 9),
                            235u);
    comp2_stroke_rounded_rect(s, NULL, &b_pwr, 12u, 1u,
                              g_aguas.cc_hover_id == 9 ? t2->accent : t2->border_subtle,
                              195u);
    comp2_draw_icon(s, NULL, b_pwr.x + 12, b_pwr.y + 10, 16u, CAPY_ICON_POWER,
                    t2->text_primary, 255u);
    comp2_draw_text(s, NULL, b_pwr.x + 34, b_pwr.y + 10, CAPY_FONT_BODY,
                    "Energia", t2->text_primary, 255u);

    comp2_fill_rounded_rect(s, NULL, &b_set, 12u,
                            cc_hover_bg(t2->card_bg, g_aguas.cc_hover_id == 10),
                            235u);
    comp2_stroke_rounded_rect(s, NULL, &b_set, 12u, 1u,
                              g_aguas.cc_hover_id == 10 ? t2->accent : t2->border_subtle,
                              195u);
    comp2_draw_icon(s, NULL, b_set.x + 12, b_set.y + 10, 16u,
                    CAPY_ICON_SETTINGS, t2->text_primary, 255u);
    comp2_draw_text(s, NULL, b_set.x + 34, b_set.y + 10, CAPY_FONT_BODY,
                    "Ajustes", t2->text_primary, 255u);
  }

  if (g_aguas.cc_power_open) {
    static const char *const plabels[3] = {"Sair", "Reiniciar", "Desligar"};
    for (int i = 0; i < 3; ++i) {
      struct gui_rect pb = {panel.x + 14 + i * 118, panel.y + 412, 110u, 34u};
      int hov = (g_aguas.cc_hover_id == 11 + i);
      uint32_t bg = (i == 2) ? t2->danger_bg : t2->sidebar_bg;
      comp2_fill_rounded_rect(s, NULL, &pb, 10u, cc_hover_bg(bg, hov), 242u);
      comp2_draw_text(s, NULL, pb.x + 22, pb.y + 8, CAPY_FONT_BODY, plabels[i],
                      i == 2 ? t2->danger_fg : t2->text_primary, 255u);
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
  struct gui_rect c_dnd, tr_br, tr_vol, r_mp, b_play, b_thm, b_pwr, b_set;
  cc_bounds(&panel);
  if (!aguas_pt_in_rect(x, y, &panel)) return 0;

  c_dnd = (struct gui_rect){panel.x + 194, panel.y + 14, 168u, 74u};
  tr_br = (struct gui_rect){panel.x + 20, panel.y + 132, CC_W - 40u, 34u};
  tr_vol = (struct gui_rect){panel.x + 20, panel.y + 218, CC_W - 40u, 34u};
  r_mp = (struct gui_rect){panel.x + 14, panel.y + 272, CC_W - 28u, 82u};
  b_play = (struct gui_rect){r_mp.x + 250, r_mp.y + 18, 46u, 46u};
  b_thm = (struct gui_rect){panel.x + 14, panel.y + 366, 112u, 36u};
  b_pwr = (struct gui_rect){panel.x + 132, panel.y + 366, 112u, 36u};
  b_set = (struct gui_rect){panel.x + 250, panel.y + 366, 112u, 36u};

  if (aguas_pt_in_rect(x, y, &c_dnd)) {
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
    g_shell_settings.dark_mode = next_dark;
    comp2_set_dark_mode(next_dark);
    (void)system_save_settings(&g_shell_settings);
    compositor_invalidate_all();
    return 1;
  }
  if (aguas_pt_in_rect(x, y, &b_pwr)) {
    g_aguas.cc_power_open = !g_aguas.cc_power_open;
    compositor_invalidate_all();
    return 1;
  }
  if (aguas_pt_in_rect(x, y, &b_set)) {
    aguas_shell_close_overlays();
    settings_open();
    return 1;
  }
  if (g_aguas.cc_power_open) {
    for (int i = 0; i < 3; ++i) {
      struct gui_rect pb = {panel.x + 14 + i * 118, panel.y + 412, 110u, 34u};
      if (aguas_pt_in_rect(x, y, &pb)) {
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
  g_aguas.cc_drag_slider = 0;
}
