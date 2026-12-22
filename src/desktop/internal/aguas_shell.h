#ifndef DESKTOP_INTERNAL_AGUAS_SHELL_H
#define DESKTOP_INTERNAL_AGUAS_SHELL_H

#include "gui/compositor.h"
#include "gui/compositor_assets_ids.h"
#include "gui/compositor_v2.h"
#include "gui/desktop.h"
#include <stdint.h>

#define AGUAS_MENUBAR_H 32
#define AGUAS_DOCK_H 68
#define AGUAS_DOCK_BOTTOM_MARGIN 10
#define AGUAS_DOCK_SAFE_BOTTOM (AGUAS_DOCK_H + AGUAS_DOCK_BOTTOM_MARGIN + 6)
#define AGUAS_SEARCH_MAX_RESULTS 7

enum aguas_overlay_kind {
  AGUAS_OV_NONE = 0,
  AGUAS_OV_CAPY_MENU = 1,
  AGUAS_OV_MENUBAR_DROP = 2,
  AGUAS_OV_CONTROL_CENTER = 3,
  AGUAS_OV_CAPY_SEARCH = 4,
  AGUAS_OV_WORKSPACES = 5,
  AGUAS_OV_DOCK_CONTEXT = 6,
  AGUAS_OV_LOCK_SCREEN = 7,
  AGUAS_OV_ABOUT = 8
};

enum aguas_search_item_kind {
  AGUAS_SR_APP = 0,
  AGUAS_SR_FILE = 1,
  AGUAS_SR_MUSIC = 2,
  AGUAS_SR_SETTING = 3,
  AGUAS_SR_CAPYAI = 4
};

struct aguas_app_entry {
  uint8_t plaque_id;
  uint16_t icon_id;
  const char *label;
  const char *window_title;
};

struct aguas_search_result {
  enum aguas_search_item_kind kind;
  uint8_t plaque_id;
  char title[48];
  char subtitle[64];
  char path[96];
};

struct aguas_shell {
  struct desktop_session *ds;
  enum aguas_overlay_kind overlay;
  int active_menubar_menu; /* -1 none, 0..4 Arquivo/Editar/Exibir/Janela/Ajuda */
  int hover_menubar_item;
  int hover_menu_row;
  int aplicativos_open;
  int hover_app_grid_idx;
  uint64_t aplicativos_leave_us;
  int power_menu_open;
  int power_menu_pinned;
  int hover_power_row;
  uint64_t power_menu_leave_us;

  int dock_hover_idx;
  int dock_hover_slot;
  int32_t dock_hover_x;
  int dock_press_plaque;
  uint64_t dock_hover_since_us;
  int dock_preview_open;
  int dock_preview_idx;
  int dock_preview_hover_card;
  int dock_preview_hover_close;
  int dock_context_idx;
  int32_t dock_ctx_x;
  int32_t dock_ctx_y;
  int hover_dock_ctx_row;

  int cc_dnd;
  int cc_power_open;
  int cc_drag_slider; /* 0=none, 1=brightness, 2=volume */
  int cc_hover_id;

  char search_query[64];
  uint32_t search_len;
  int search_selected;
  struct aguas_search_result search_results[AGUAS_SEARCH_MAX_RESULTS];
  int search_result_count;

  int ws_count;
  int ws_hover_idx;
  int ws_hover_pill;
  int32_t last_mouse_x;
  int32_t last_mouse_y;

  char last_wallpaper[16];
  uint32_t last_accent;
  uint8_t last_rt;
  uint8_t last_rm;
  uint8_t last_mp;
  uint8_t last_sm;
  uint8_t last_br;
  uint8_t last_dark_mode;
  uint8_t last_dock_mag;
  uint8_t settings_synced;
  uint8_t has_battery;
  uint8_t battery_pct;
  uint8_t battery_charging;
  uint64_t next_hw_poll_tick;
};

extern struct aguas_shell g_aguas;

void aguas_shell_init(struct desktop_session *ds);
void aguas_shell_shutdown(struct desktop_session *ds);
void aguas_shell_tick(struct desktop_session *ds);
void aguas_shell_sync_settings(struct desktop_session *ds);
int aguas_shell_is_overlay_active(void);
void aguas_shell_close_overlays(void);
void aguas_shell_open_overlay(enum aguas_overlay_kind kind);
void aguas_shell_paint_overlay(struct gui_surface *surf);

int aguas_shell_handle_mouse_move(struct desktop_session *ds, int32_t x,
                                  int32_t y, uint8_t buttons);
int aguas_shell_handle_mouse_down(struct desktop_session *ds, int32_t x,
                                  int32_t y, uint8_t buttons);
int aguas_shell_handle_mouse_up(struct desktop_session *ds, int32_t x,
                                int32_t y);
int aguas_shell_handle_right_click(struct desktop_session *ds, int32_t x,
                                   int32_t y);
int aguas_shell_handle_scroll(struct desktop_session *ds, int32_t x, int32_t y,
                              int32_t dz);
int aguas_shell_handle_key(struct desktop_session *ds, uint32_t keycode,
                           char ch);
enum comp_cursor_kind aguas_shell_cursor_hint(struct desktop_session *ds,
                                              int32_t x, int32_t y);

const struct aguas_app_entry *aguas_shell_apps(uint32_t *out_count);
void aguas_shell_launch_app_by_plaque(uint8_t plaque_id);
struct gui_window *aguas_shell_find_app_window(uint8_t plaque_id);
int aguas_shell_count_app_windows(uint8_t plaque_id, struct gui_window **out,
                                  int max_out);
const char *aguas_shell_focused_app_label(void);
int desktop_request_reboot(void);
int desktop_request_shutdown(void);

void aguas_shell_trigger_logout(void);
void aguas_shell_trigger_reboot(void);
void aguas_shell_trigger_shutdown(void);

/* Shared translucent panel / glass helper used by shell modules. */
void aguas_draw_glass_panel(struct gui_surface *s, const struct gui_rect *rect,
                            uint32_t radius, uint8_t alpha_override);
int aguas_pt_in_rect(int32_t x, int32_t y, const struct gui_rect *r);

/* Individual shell components. */
void aguas_menubar_paint(struct gui_surface *s);
int aguas_menubar_handle_mouse_down(int32_t x, int32_t y);
int aguas_menubar_handle_mouse_move(int32_t x, int32_t y);
void aguas_menubar_dropdown_rect(struct gui_rect *out);

void aguas_capy_menu_paint(struct gui_surface *s);
int aguas_capy_menu_handle_mouse_down(int32_t x, int32_t y);
int aguas_capy_menu_handle_right_click(int32_t x, int32_t y);
int aguas_capy_menu_handle_mouse_move(int32_t x, int32_t y);
int aguas_capy_menu_handle_key(uint32_t keycode);

void aguas_dock_paint(struct gui_surface *s);
void aguas_dock_bounds(struct gui_rect *out);
int aguas_dock_slot_center_x(uint8_t plaque_id);
int aguas_dock_is_pinned(uint8_t plaque_id);
void aguas_dock_toggle_pin(uint8_t plaque_id);
void aguas_dock_move_pin(uint8_t plaque_id, int dir);
void aguas_dock_reset_default_pins(void);
int aguas_dock_icon_at(int32_t x, int32_t y);
int aguas_dock_handle_mouse_down(int32_t x, int32_t y);
int aguas_dock_handle_right_click(int32_t x, int32_t y);
int aguas_dock_handle_mouse_move(int32_t x, int32_t y);
void aguas_dock_context_paint(struct gui_surface *s);
int aguas_dock_context_handle_mouse_down(int32_t x, int32_t y);
int aguas_dock_context_handle_mouse_move(int32_t x, int32_t y);

void aguas_dock_preview_paint(struct gui_surface *s);
int aguas_dock_preview_bounds(struct gui_rect *out);
int aguas_dock_preview_handle_mouse_down(int32_t x, int32_t y);
int aguas_dock_preview_handle_mouse_move(int32_t x, int32_t y);

void aguas_control_center_paint(struct gui_surface *s);
int aguas_control_center_handle_mouse_down(int32_t x, int32_t y);
int aguas_control_center_handle_mouse_move(int32_t x, int32_t y, uint8_t btns);
void aguas_control_center_handle_mouse_up(void);

void aguas_capy_search_open(void);
void aguas_capy_search_paint(struct gui_surface *s);
int aguas_capy_search_handle_mouse_down(int32_t x, int32_t y);
int aguas_capy_search_handle_mouse_move(int32_t x, int32_t y);
int aguas_capy_search_handle_key(uint32_t keycode, char ch);

void aguas_workspaces_paint(struct gui_surface *s);
int aguas_workspaces_handle_mouse_down(int32_t x, int32_t y);
int aguas_workspaces_handle_mouse_move(int32_t x, int32_t y);
int aguas_workspaces_handle_key(uint32_t keycode);

#endif /* DESKTOP_INTERNAL_AGUAS_SHELL_H */
