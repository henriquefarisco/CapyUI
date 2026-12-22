#include "internal/aguas_shell.h"

#include "apps/file_manager.h"
#include "apps/media_player.h"
#include "apps/settings.h"
#include "auth/session.h"
#include "auth/user.h"
#include "drivers/input/keyboard_compose.h"
#include "drivers/input/keyboard_layout.h"
#include "fs/vfs.h"
#include "gui/desktop_runtime.h"
#include "util/kstring.h"

#include <stddef.h>

static int ci_contains(const char *hay, const char *needle) {
  if (!needle || !needle[0]) return 1;
  if (!hay || !hay[0]) return 0;
  for (size_t i = 0; hay[i]; ++i) {
    size_t j = 0;
    while (needle[j] && hay[i + j]) {
      char a = hay[i + j];
      char b = needle[j];
      if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
      if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
      if (a != b) break;
      j++;
    }
    if (!needle[j]) return 1;
  }
  return 0;
}

struct search_vfs_ctx {
  const char *dir;
  int is_music;
  int seen;
};

static int search_vfs_cb(const char *name, uint16_t mode, void *ctx_ptr) {
  struct search_vfs_ctx *ctx = (struct search_vfs_ctx *)ctx_ptr;
  struct aguas_search_result *r;
  if (!ctx || !name || name[0] == '.' || ctx->seen >= 24) return 0;
  if (g_aguas.search_result_count >= AGUAS_SEARCH_MAX_RESULTS - 1) return 1;
  if (!ci_contains(name, g_aguas.search_query)) return 0;
  ctx->seen++;
  r = &g_aguas.search_results[g_aguas.search_result_count++];
  r->kind = (mode & VFS_MODE_DIR) ? AGUAS_SR_FILE
                                   : (ctx->is_music ? AGUAS_SR_MUSIC : AGUAS_SR_FILE);
  r->plaque_id = ctx->is_music ? CAPY_PLAQUE_MEDIA : CAPY_PLAQUE_FILES;
  kstrcpy(r->title, sizeof(r->title), name);
  kstrcpy(r->subtitle, sizeof(r->subtitle), ctx->dir);
  kstrcpy(r->path, sizeof(r->path), ctx->dir);
  if (!kstreq(ctx->dir, "/")) kbuf_append(r->path, sizeof(r->path), "/");
  kbuf_append(r->path, sizeof(r->path), name);
  return 0;
}

static void search_rebuild_results(void) {
  uint32_t app_count = 0u;
  const struct aguas_app_entry *apps = aguas_shell_apps(&app_count);
  g_aguas.search_result_count = 0;

  if (g_aguas.search_len == 0u) {
    static const uint8_t defaults[4] = {
        CAPY_PLAQUE_FILES, CAPY_PLAQUE_BROWSER, CAPY_PLAQUE_MEDIA, CAPY_PLAQUE_TASKS};
    for (int i = 0; i < 4; ++i) {
      uint8_t pid = defaults[i];
      struct aguas_search_result *r =
          &g_aguas.search_results[g_aguas.search_result_count++];
      r->kind = AGUAS_SR_APP;
      r->plaque_id = pid;
      kstrcpy(r->title, sizeof(r->title), apps[pid].label);
      kstrcpy(r->subtitle, sizeof(r->subtitle), "Aplicativo CapyOS");
      r->path[0] = '\0';
    }
  } else {
    for (uint32_t i = 0u;
         i < app_count && g_aguas.search_result_count < AGUAS_SEARCH_MAX_RESULTS - 1;
         ++i) {
      if (ci_contains(apps[i].label, g_aguas.search_query) ||
          ci_contains(apps[i].window_title, g_aguas.search_query)) {
        struct aguas_search_result *r =
            &g_aguas.search_results[g_aguas.search_result_count++];
        r->kind = AGUAS_SR_APP;
        r->plaque_id = apps[i].plaque_id;
        kstrcpy(r->title, sizeof(r->title), apps[i].label);
        kstrcpy(r->subtitle, sizeof(r->subtitle), "Aplicativo");
        r->path[0] = '\0';
      }
    }
    if (g_aguas.search_result_count < AGUAS_SEARCH_MAX_RESULTS - 1) {
      struct search_vfs_ctx mctx = {"/Music", 1, 0};
      (void)vfs_listdir("/Music", search_vfs_cb, &mctx);
    }
    {
      struct session_context *sess = session_active();
      const struct user_record *user = sess ? session_user(sess) : NULL;
      if (user && user->home[0] && !kstreq(user->home, "/")) {
        static const char *const k_sub[5] = {
            "Documentos", "Downloads", "Imagens", "Musicas", "Videos"};
        char hpath[96];
        struct search_vfs_ctx hctx = {user->home, 0, 0};
        if (g_aguas.search_result_count < AGUAS_SEARCH_MAX_RESULTS - 1) {
          (void)vfs_listdir(user->home, search_vfs_cb, &hctx);
        }
        for (int sidx = 0; sidx < 5 && g_aguas.search_result_count < AGUAS_SEARCH_MAX_RESULTS - 1;
             ++sidx) {
          struct search_vfs_ctx sctx;
          kstrcpy(hpath, sizeof(hpath), user->home);
          kbuf_append(hpath, sizeof(hpath), "/");
          kbuf_append(hpath, sizeof(hpath), k_sub[sidx]);
          sctx.dir = hpath;
          sctx.is_music = (sidx == 3);
          sctx.seen = 0;
          (void)vfs_listdir(hpath, search_vfs_cb, &sctx);
        }
      }
    }
  }

  /* Explicit user-confirmed CapyAI prompt row always last. */
  if (g_aguas.search_result_count < AGUAS_SEARCH_MAX_RESULTS) {
    struct aguas_search_result *ai =
        &g_aguas.search_results[g_aguas.search_result_count++];
    ai->kind = AGUAS_SR_CAPYAI;
    ai->plaque_id = CAPY_PLAQUE_CAPYAI;
    kstrcpy(ai->title, sizeof(ai->title), "Perguntar ao CapyAI");
    if (g_aguas.search_query[0]) {
      kstrcpy(ai->subtitle, sizeof(ai->subtitle), "Abrir assistente para: ");
      kbuf_append(ai->subtitle, sizeof(ai->subtitle), g_aguas.search_query);
    } else {
      kstrcpy(ai->subtitle, sizeof(ai->subtitle), "Assistente local CapyAI");
    }
    ai->path[0] = '\0';
  }
  if (g_aguas.search_selected >= g_aguas.search_result_count) {
    g_aguas.search_selected = 0;
  }
}

static void search_bounds(struct gui_rect *out) {
  uint32_t sw = g_aguas.ds ? g_aguas.ds->screen_w : 1280u;
  uint32_t w = sw > 680u ? 640u : (sw > 80u ? sw - 40u : sw);
  uint32_t h = 56u + (uint32_t)g_aguas.search_result_count * 50u + 44u;
  if (!out) return;
  out->x = (int32_t)(sw - w) / 2;
  out->y = 108;
  out->width = w;
  out->height = h;
}

static void search_invalidate_self(void) {
  struct gui_rect box;
  search_bounds(&box);
  struct gui_rect r = {box.x - 24, box.y - 24, box.width + 48u, 464u};
  compositor_invalidate_desktop_rect(&r);
}

static void search_activate_index(int idx) {
  struct aguas_search_result item;
  if (idx < 0 || idx >= g_aguas.search_result_count) return;
  item = g_aguas.search_results[idx];
  aguas_shell_close_overlays();
  if (item.kind == AGUAS_SR_APP) {
    aguas_shell_launch_app_by_plaque(item.plaque_id);
  } else if (item.kind == AGUAS_SR_MUSIC && item.path[0]) {
    (void)media_player_open_path(item.path);
  } else if (item.kind == AGUAS_SR_FILE && item.path[0]) {
    file_manager_open_at(item.path);
  } else if (item.kind == AGUAS_SR_CAPYAI) {
    (void)desktop_launch_capyai();
  } else if (item.kind == AGUAS_SR_SETTING) {
    settings_open();
  }
}

void aguas_capy_search_open(void) {
  g_aguas.search_query[0] = '\0';
  g_aguas.search_len = 0u;
  g_aguas.search_selected = 0;
  search_rebuild_results();
}

void aguas_capy_search_paint(struct gui_surface *s) {
  const struct gui_theme_v2 *t2 = comp2_theme();
  struct gui_rect box;
  struct gui_rect esc_pill;
  int32_t ry;
  search_bounds(&box);
  aguas_draw_glass_panel(s, &box, 20u, t2->dark_mode ? 236u : 228u);

  /* Input header */
  comp2_draw_icon(s, NULL, box.x + 20, box.y + 17, 22u, CAPY_ICON_SEARCH,
                  t2->accent, 255u);
  if (g_aguas.search_query[0]) {
    comp2_draw_text_ellipsized(s, NULL, box.x + 54, box.y + 18, box.width - 130u,
                               CAPY_FONT_HEADING, g_aguas.search_query,
                               t2->text_primary, 255u);
  } else {
    comp2_draw_text_ellipsized(s, NULL, box.x + 54, box.y + 18, box.width - 130u,
                               CAPY_FONT_HEADING,
                               "Buscar apps, arquivos, m\xc3\xbasicas ou CapyAI...",
                               t2->text_secondary, 210u);
  }
  esc_pill = (struct gui_rect){box.x + (int32_t)box.width - 60, box.y + 15, 42u, 24u};
  comp2_fill_rounded_rect(s, NULL, &esc_pill, 7u, t2->sidebar_bg, 240u);
  comp2_draw_text(s, NULL, esc_pill.x + 10, esc_pill.y + 5, CAPY_FONT_CAPTION,
                  "Esc", t2->text_secondary, 255u);

  {
    struct gui_rect sep = {box.x + 16, box.y + 55, box.width - 32u, 1u};
    comp2_fill_rect_alpha(s, NULL, &sep, t2->border_subtle, 180u);
  }

  ry = box.y + 62;
  for (int i = 0; i < g_aguas.search_result_count; ++i) {
    const struct aguas_search_result *r = &g_aguas.search_results[i];
    struct gui_rect rr = {box.x + 12, ry, box.width - 24u, 44u};
    int sel = (i == g_aguas.search_selected);
    int is_ai = (r->kind == AGUAS_SR_CAPYAI);
    if (sel) {
      comp2_fill_rounded_rect(s, NULL, &rr, 12u, t2->selection_bg, 235u);
    }
    comp2_draw_app_plaque(s, NULL, rr.x + 10, rr.y + 6, 32u, r->plaque_id, 255u);
    comp2_draw_text_ellipsized(s, NULL, rr.x + 54, rr.y + 6, rr.width - 140u,
                               CAPY_FONT_BODY, r->title,
                               is_ai ? t2->capyai_accent : t2->text_primary,
                               255u);
    comp2_draw_text_ellipsized(s, NULL, rr.x + 54, rr.y + 24, rr.width - 140u,
                               CAPY_FONT_CAPTION, r->subtitle,
                               t2->text_secondary, 230u);
    if (is_ai) {
      struct gui_rect badge = {rr.x + (int32_t)rr.width - 86, rr.y + 10, 76u, 24u};
      comp2_fill_rounded_rect(s, NULL, &badge, 8u, t2->capyai_accent, 235u);
      comp2_draw_icon(s, NULL, badge.x + 6, badge.y + 5, 14u,
                      CAPY_ICON_SPARKLE, 0x00FFFFFFu, 255u);
      comp2_draw_text(s, NULL, badge.x + 23, badge.y + 5, CAPY_FONT_CAPTION,
                      "CapyAI", 0x00FFFFFFu, 255u);
    }
    ry += 50;
  }

  /* Footer bar */
  {
    int32_t fy = box.y + (int32_t)box.height - 34;
    struct gui_rect fsep = {box.x + 16, fy - 6, box.width - 32u, 1u};
    comp2_fill_rect_alpha(s, NULL, &fsep, t2->border_subtle, 160u);
    comp2_draw_text(s, NULL, box.x + 20, fy + 4, CAPY_FONT_CAPTION,
                    "Setas Navegar   Enter Abrir   Esc Fechar",
                    t2->text_secondary, 255u);
  }
}

int aguas_capy_search_handle_mouse_down(int32_t x, int32_t y) {
  struct gui_rect box;
  struct gui_rect esc_pill;
  search_bounds(&box);
  if (!aguas_pt_in_rect(x, y, &box)) return 0;
  esc_pill = (struct gui_rect){box.x + (int32_t)box.width - 60, box.y + 15, 42u, 24u};
  if (aguas_pt_in_rect(x, y, &esc_pill)) {
    aguas_shell_close_overlays();
    return 1;
  }
  for (int i = 0; i < g_aguas.search_result_count; ++i) {
    struct gui_rect rr = {box.x + 12, box.y + 62 + i * 50, box.width - 24u, 44u};
    if (aguas_pt_in_rect(x, y, &rr)) {
      search_activate_index(i);
      return 1;
    }
  }
  return 1;
}

int aguas_capy_search_handle_mouse_move(int32_t x, int32_t y) {
  struct gui_rect box;
  int next = g_aguas.search_selected;
  search_bounds(&box);
  if (!aguas_pt_in_rect(x, y, &box)) return 0;
  for (int i = 0; i < g_aguas.search_result_count; ++i) {
    struct gui_rect rr = {box.x + 12, box.y + 62 + i * 50, box.width - 24u, 44u};
    if (aguas_pt_in_rect(x, y, &rr)) {
      next = i;
      break;
    }
  }
  if (next != g_aguas.search_selected) {
    g_aguas.search_selected = next;
    search_invalidate_self();
  }
  return 1;
}

int aguas_capy_search_handle_key(uint32_t keycode, char ch) {
  if (keycode == KEY_DOWN) {
    if (g_aguas.search_result_count > 0) {
      g_aguas.search_selected =
          (g_aguas.search_selected + 1) % g_aguas.search_result_count;
      search_invalidate_self();
    }
    return 1;
  }
  if (keycode == KEY_UP) {
    if (g_aguas.search_result_count > 0) {
      g_aguas.search_selected =
          (g_aguas.search_selected + g_aguas.search_result_count - 1) %
          g_aguas.search_result_count;
      search_invalidate_self();
    }
    return 1;
  }
  if (ch == '\n' || keycode == '\n') {
    search_activate_index(g_aguas.search_selected);
    return 1;
  }
  if (ch == '\b' || keycode == '\b' || keycode == KEY_DELETE) {
    if (g_aguas.search_len > 0u) {
      while (g_aguas.search_len > 0u) {
        uint8_t prev = (uint8_t)g_aguas.search_query[--g_aguas.search_len];
        if ((prev & 0xC0u) != 0x80u) break;
      }
      g_aguas.search_query[g_aguas.search_len] = '\0';
      search_rebuild_results();
      search_invalidate_self();
    }
    return 1;
  }
  {
    char u8[4];
    unsigned n = keyboard_compose_cp850_to_utf8((uint8_t)ch, u8);
    if (n > 0u && keycode < 0x100u &&
        g_aguas.search_len + n < sizeof(g_aguas.search_query)) {
      for (unsigned k = 0u; k < n; ++k) {
        g_aguas.search_query[g_aguas.search_len++] = u8[k];
      }
      g_aguas.search_query[g_aguas.search_len] = '\0';
      search_rebuild_results();
      search_invalidate_self();
      return 1;
    }
  }
  return 1;
}
