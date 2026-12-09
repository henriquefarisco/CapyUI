#ifndef APPS_CAPYAI_CHAT_INTERNAL_H
#define APPS_CAPYAI_CHAT_INTERNAL_H

#include "apps/capyai_chat.h"
#include "auth/session.h"
#include "gui/compositor.h"
#include "gui/desktop_runtime.h"

#ifdef CAPYOS_HAVE_CAPYAI
#include "services/capyai.h"
#include "services/capyai_async.h"
#include "services/capyai_system_actions.h"
#endif

#ifdef CAPYOS_HAVE_FUNCTIONGEMMA
#include "services/capyai_model_store.h"
#include "services/capyai_model_worker.h"
#endif

#define CHAT_HEADER_H 44
#define CHAT_BTN_TOP 50
#define CHAT_BTN_H 26
#define CHAT_LINE_H 16
#define CHAT_INPUT_H 26
#define CHAT_PAD 8

enum {
    CHAT_CLARIFY_NONE = 0,
    CHAT_CLARIFY_CREATE_PATH = 1,
    CHAT_CLARIFY_EDIT_PATH = 2,
    CHAT_CLARIFY_DELETE_PATH = 3,
    CHAT_CLARIFY_CREATE_CONTENT = 4,
    CHAT_CLARIFY_EDIT_CONTENT = 5
};

void capyai_chat_strlcpy(char *dst, const char *src, size_t size);
void capyai_chat_zero(void *p, size_t n);
int capyai_chat_streq(const char *a, const char *b);
void capyai_chat_add_msg(struct capyai_chat_app *app, uint8_t role,
                         const char *text);

struct capyai_async_response;

void capyai_chat_confirm_rect(struct gui_window *win, int idx,
                              int32_t *bx, int32_t *by,
                              int32_t *bw, int32_t *bh);
void capyai_chat_clear_pending_plan(struct capyai_chat_app *app);
void capyai_chat_maybe_preload(struct capyai_chat_app *app);
void capyai_chat_plan_submit(struct capyai_chat_app *app);
void capyai_chat_plan_confirm(struct capyai_chat_app *app, int approve);
void capyai_chat_plan_handle_completion(
    struct capyai_chat_app *app, int poll_rc,
    const char *submitted_intent,
    const struct capyai_async_response *response);
int capyai_chat_dispatch_in_use(void);
void capyai_chat_dispatch_reset(void);

#endif /* APPS_CAPYAI_CHAT_INTERNAL_H */
