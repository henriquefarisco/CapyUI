/*
 * CapyAI graphical chat app — TaskPlan v1 confirmation, multi-step grant
 * construction, async v3 job submission and typed dispatch bridges.
 */
#include "internal/capyai_chat_internal.h"

#ifdef CAPYOS_CAPYAI_GUI_ASYNC_SMOKE
#include "drivers/serial/serial_com1.h"
#include "kernel/task.h"
#endif

#ifdef CAPYOS_HAVE_CAPYAI
struct capyai_chat_dispatch_context {
    struct session_context session;
    struct shell_context shell;
};

struct capyai_chat_typed_operation {
    struct shell_context *shell;
    const struct capy_ai_output *tool_call;
    char *detail;
    size_t detail_size;
};

static struct capyai_chat_dispatch_context g_dispatch_context;
static int g_dispatch_context_in_use = 0;
static char *g_capture_buffer = NULL;
static size_t g_capture_capacity = 0u;
static size_t g_capture_length = 0u;

static int g_has_pending_plan = 0;
static uint64_t g_pending_plan_generation = 0u;
static uint64_t g_next_grant_id = 1u;
static struct capyai_sequence_proposal_v1 g_pending_plan;
static uint32_t g_last_plan_status = CAPYAI_TASK_PLANNED;
static uint32_t g_last_plan_steps = 0u;
static struct capyai_async_request_v3 g_submit_request;

#ifdef CAPYOS_CAPYAI_GUI_ASYNC_SMOKE
extern volatile uint32_t capyai_chat_smoke_frames_get(void);
extern uint32_t capyai_chat_smoke_submit_frame_get(void);
extern int capyai_chat_smoke_active_get(void);
#endif
#endif

void capyai_chat_confirm_rect(struct gui_window *win, int idx,
                              int32_t *bx, int32_t *by,
                              int32_t *bw, int32_t *bh) {
    int32_t w = (int32_t)win->frame.width;
    int32_t h = (int32_t)win->frame.height;
    int32_t avail = w - CHAT_PAD * 3;
    int32_t bwid = avail / 2;
    *by = h - CHAT_INPUT_H - CHAT_BTN_H - 6;
    *bh = CHAT_BTN_H;
    *bw = bwid;
    *bx = CHAT_PAD + idx * (bwid + CHAT_PAD);
}

int capyai_chat_dispatch_in_use(void) {
#ifdef CAPYOS_HAVE_CAPYAI
    return g_dispatch_context_in_use;
#else
    return 0;
#endif
}

void capyai_chat_dispatch_reset(void) {
#ifdef CAPYOS_HAVE_CAPYAI
    capyai_chat_zero(&g_dispatch_context, sizeof(g_dispatch_context));
    g_dispatch_context_in_use = 0;
#endif
}

void capyai_chat_clear_pending_plan(struct capyai_chat_app *app) {
#ifdef CAPYOS_HAVE_CAPYAI
    g_has_pending_plan = 0;
    g_pending_plan_generation = 0u;
    capyai_chat_zero(&g_pending_plan, sizeof(g_pending_plan));
#endif
    if (app) app->awaiting_plan_confirm = 0u;
}

#ifdef CAPYOS_HAVE_CAPYAI
static void chat_capture_putc(char ch) {
    if (!g_capture_buffer || g_capture_capacity == 0u) return;
    if (g_capture_length + 1u >= g_capture_capacity) return;
    g_capture_buffer[g_capture_length++] = ch;
    g_capture_buffer[g_capture_length] = '\0';
}

static void chat_capture_write(const char *text) {
    size_t i;
    if (!text) return;
    for (i = 0u; text[i]; ++i) chat_capture_putc(text[i]);
}

static void chat_capture_clear(void) {
    g_capture_length = 0u;
    if (g_capture_buffer && g_capture_capacity > 0u) g_capture_buffer[0] = '\0';
}

static int chat_command_is_graphical(const char *line) {
    static const char *const names[] = {
        "desktop", "desktopstart", "desktop-start", "open-calculator",
        "open-files", "open-editor", "open-tasks", "open-capyai",
        "open-settings", "open-browser-graphical", "capyai", NULL
    };
    size_t i;
    for (i = 0u; names[i]; ++i) {
        size_t j = 0u;
        while (line && line[j] && names[i][j] && line[j] == names[i][j]) ++j;
        if (!names[i][j] && (!line[j] || line[j] == ' ' || line[j] == '\t')) {
            return 1;
        }
    }
    return 0;
}

static int capyai_chat_dispatch(void *ctx, const char *command_line,
                                char *detail, size_t detail_size) {
    struct capyai_chat_dispatch_context *dispatch_ctx =
        (struct capyai_chat_dispatch_context *)ctx;
    char line[CAPYAI_COMMAND_MAX];
    int rc = 127;
    int status;
    if (!dispatch_ctx || !command_line || !detail || detail_size == 0u) {
        return 127;
    }
    if (chat_command_is_graphical(command_line)) return 127;
#ifdef CAPYOS_CAPYAI_GUI_ASYNC_SMOKE
    while (capyai_chat_smoke_active_get() &&
           (uint32_t)(capyai_chat_smoke_frames_get() -
                      capyai_chat_smoke_submit_frame_get()) < 3u) {
        task_yield();
    }
#endif
    capyai_chat_strlcpy(line, command_line, sizeof(line));
    g_capture_buffer = detail;
    g_capture_capacity = detail_size;
    g_capture_length = 0u;
    detail[0] = '\0';
    status = kernel_desktop_dispatch_shell_command_scoped(
        &dispatch_ctx->shell, line, &rc, 1, chat_capture_write,
        chat_capture_putc, chat_capture_clear);
    g_capture_buffer = NULL;
    g_capture_capacity = 0u;
    g_capture_length = 0u;
    if (status != DESKTOP_SHELL_DISPATCH_HANDLED) return 127;
    return rc;
}

static int capyai_chat_run_typed_operation(void *opaque) {
    struct capyai_chat_typed_operation *op =
        (struct capyai_chat_typed_operation *)opaque;
    const char *act;
    if (!op || !op->shell || !op->tool_call) return 127;
    act = op->tool_call->action;
    if (capyai_chat_streq(act, "file_read") ||
        capyai_chat_streq(act, "dir_list") ||
        capyai_chat_streq(act, "dir_find") ||
        capyai_chat_streq(act, "dir_create") ||
        capyai_chat_streq(act, "dir_delete") ||
        capyai_chat_streq(act, "file_create") ||
        capyai_chat_streq(act, "file_edit_text") ||
        capyai_chat_streq(act, "file_move") ||
        capyai_chat_streq(act, "file_copy") ||
        capyai_chat_streq(act, "file_delete")) {
        return capyai_native_file_dispatch(op->shell, op->tool_call,
                                           op->detail, op->detail_size);
    }
    if (capyai_chat_streq(act, "net_status") ||
        capyai_chat_streq(act, "pkg_list") ||
        capyai_chat_streq(act, "pkg_install") ||
        capyai_chat_streq(act, "pkg_remove") ||
        capyai_chat_streq(act, "system_info") ||
        capyai_chat_streq(act, "system_customize")) {
        return capyai_native_ops_dispatch(op->shell, op->tool_call,
                                          op->detail, op->detail_size);
    }
    return capyai_native_system_dispatch(op->shell, op->tool_call,
                                         op->detail, op->detail_size);
}

static int capyai_chat_typed_dispatch(void *ctx,
                                      const struct capy_ai_output *tool_call,
                                      char *detail, size_t detail_size) {
    struct capyai_chat_dispatch_context *dispatch_ctx =
        (struct capyai_chat_dispatch_context *)ctx;
    struct capyai_chat_typed_operation op;
    int rc = 127;
    int status;
    if (!dispatch_ctx || !tool_call || !detail || detail_size == 0u) return 127;
    op.shell = &dispatch_ctx->shell;
    op.tool_call = tool_call;
    op.detail = detail;
    op.detail_size = detail_size;
    detail[0] = '\0';
#ifdef CAPYOS_CAPYAI_GUI_ASYNC_SMOKE
    while (capyai_chat_smoke_active_get() &&
           (uint32_t)(capyai_chat_smoke_frames_get() -
                      capyai_chat_smoke_submit_frame_get()) < 3u) {
        task_yield();
    }
#endif
    status = kernel_desktop_run_session_operation_scoped(
        &dispatch_ctx->shell, capyai_chat_run_typed_operation, &op, 1, &rc);
    return status == DESKTOP_SHELL_DISPATCH_HANDLED ? rc : 127;
}

static char chat_lower(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

static int chat_icontains(const char *hay, const char *needle) {
    size_t i, j;
    if (!hay || !needle || !needle[0]) return 0;
    for (i = 0u; hay[i]; ++i) {
        for (j = 0u; needle[j] && hay[i + j]; ++j) {
            if (chat_lower(hay[i + j]) != chat_lower(needle[j])) break;
        }
        if (!needle[j]) return 1;
    }
    return 0;
}

static int chat_word_eq_ci(const char *a, const char *b) {
    size_t i = 0u;
    if (!a || !b) return 0;
    while (*a == ' ' || *a == '\t') ++a;
    while (a[i] && b[i] && chat_lower(a[i]) == chat_lower(b[i])) ++i;
    if (b[i] != '\0') return 0;
    while (a[i] == ' ' || a[i] == '\t' || a[i] == '.' || a[i] == '!') ++i;
    return a[i] == '\0';
}

static void chat_append(char *dst, size_t dst_size, const char *src) {
    size_t n = 0u, i = 0u;
    if (!dst || dst_size == 0u || !src) return;
    while (dst[n] && n + 1u < dst_size) ++n;
    while (src[i] && n + 1u < dst_size) dst[n++] = src[i++];
    dst[n] = '\0';
}

static int chat_starts_with_command(const char *input) {
    static const char *const prefixes[] = {
        "criar ", "crie ", "cria ", "editar ", "edite ", "escreva ",
        "escrever ", "adicione ", "adicionar ", "acrescente ", "excluir ",
        "exclua ", "deletar ", "delete ", "apagar ", "apague ", "remover ",
        "remova ", "mover ", "mova ", "copiar ", "copie ", "listar",
        "reiniciar", "desligar", "abrir ", "abra ", "fechar ", "feche ", NULL
    };
    size_t i, j;
    if (!input) return 0;
    while (*input == ' ' || *input == '\t') ++input;
    for (i = 0u; prefixes[i]; ++i) {
        const char *p = prefixes[i];
        for (j = 0u; p[j] && input[j]; ++j) {
            if (chat_lower(input[j]) != p[j]) break;
        }
        if (!p[j] && (!input[j] || p[j - 1u] == ' ' || input[j] == ' '))
            return 1;
    }
    return 0;
}

static int chat_single_token(const char *input) {
    size_t i = 0u;
    if (!input) return 0;
    while (input[i] == ' ' || input[i] == '\t') ++i;
    if (!input[i]) return 0;
    while (input[i] && input[i] != ' ' && input[i] != '\t') ++i;
    while (input[i] == ' ' || input[i] == '\t') ++i;
    return input[i] == '\0';
}

static void chat_resolve_intent(struct capyai_chat_app *app, char *out,
                                size_t out_size) {
    uint8_t kind = app->clarify_kind;
    app->clarify_kind = CHAT_CLARIFY_NONE;
    if (kind == CHAT_CLARIFY_NONE || chat_starts_with_command(app->input)) {
        capyai_chat_strlcpy(out, app->input, out_size);
        return;
    }
    out[0] = '\0';
    if (kind == CHAT_CLARIFY_CREATE_PATH && chat_single_token(app->input)) {
        chat_append(out, out_size, "criar arquivo ");
        chat_append(out, out_size, app->input);
        return;
    }
    if (kind == CHAT_CLARIFY_EDIT_PATH && chat_single_token(app->input)) {
        chat_append(out, out_size, "editar arquivo ");
        chat_append(out, out_size, app->input);
        return;
    }
    if (kind == CHAT_CLARIFY_DELETE_PATH && chat_single_token(app->input)) {
        chat_append(out, out_size, "excluir arquivo ");
        chat_append(out, out_size, app->input);
        return;
    }
    if (kind == CHAT_CLARIFY_CREATE_CONTENT && app->clarify_target[0]) {
        chat_append(out, out_size, "criar arquivo ");
        chat_append(out, out_size, app->clarify_target);
        chat_append(out, out_size, " com texto ");
        chat_append(out, out_size, app->input);
        return;
    }
    if (kind == CHAT_CLARIFY_EDIT_CONTENT && app->clarify_target[0]) {
        chat_append(out, out_size, "editar arquivo ");
        chat_append(out, out_size, app->clarify_target);
        chat_append(out, out_size, " com texto ");
        chat_append(out, out_size, app->input);
        return;
    }
    capyai_chat_strlcpy(out, app->input, out_size);
}

static void chat_record_clarification(struct capyai_chat_app *app,
                                      const char *submitted_intent,
                                      const struct capyai_plan *plan) {
    const char *target;
    app->clarify_kind = CHAT_CLARIFY_NONE;
    app->clarify_target[0] = '\0';
    if (plan->decision != CAPYAI_DECISION_NEEDS_CLARIFICATION) return;
    if (chat_icontains(plan->reason, "qual texto")) {
        target = plan->out.path[0] ? plan->out.path : app->last_file;
        if (!target[0]) return;
        capyai_chat_strlcpy(app->clarify_target, target,
                            sizeof(app->clarify_target));
        app->clarify_kind =
            (capyai_chat_streq(plan->out.action, "file_create") ||
             chat_icontains(submitted_intent, "cri"))
                ? CHAT_CLARIFY_CREATE_CONTENT
                : CHAT_CLARIFY_EDIT_CONTENT;
        return;
    }
    if (chat_icontains(plan->reason, "qual arquivo") ||
        chat_icontains(plan->reason, "caminho alvo")) {
        if (capyai_chat_streq(plan->out.action, "file_delete") ||
            chat_icontains(submitted_intent, "exclu") ||
            chat_icontains(submitted_intent, "apag") ||
            chat_icontains(submitted_intent, "delet") ||
            chat_icontains(submitted_intent, "remov")) {
            app->clarify_kind = CHAT_CLARIFY_DELETE_PATH;
        } else if (capyai_chat_streq(plan->out.action, "file_edit_text") ||
                   chat_icontains(submitted_intent, "edit") ||
                   chat_icontains(submitted_intent, "acresc") ||
                   chat_icontains(submitted_intent, "adicion") ||
                   chat_icontains(submitted_intent, "escrev")) {
            app->clarify_kind = CHAT_CLARIFY_EDIT_PATH;
        } else if (capyai_chat_streq(plan->out.action, "file_create") ||
                   chat_icontains(submitted_intent, "cri")) {
            app->clarify_kind = CHAT_CLARIFY_CREATE_PATH;
        }
    }
}
#endif

void capyai_chat_maybe_preload(struct capyai_chat_app *app) {
#if defined(CAPYOS_HAVE_CAPYAI) && defined(CAPYOS_HAVE_FUNCTIONGEMMA)
    struct capyai_async_request_v3 *req = &g_submit_request;
    uint64_t job_id = 0u;
    if (!app || !capyai_chat_runtime_is_ready() || !capyai_fg_available())
        return;
    if (app->pending || capyai_async_busy()) return;
    capyai_chat_zero(req, sizeof(*req));
    req->abi_version = CAPYAI_ASYNC_REQUEST_ABI_V3;
    req->struct_size = (uint32_t)sizeof(*req);
    req->mode = CAPYAI_ASYNC_MODE_PRELOAD_MODEL;
    req->v2.abi_version = CAPYAI_ASYNC_REQUEST_ABI_V2;
    req->v2.struct_size = (uint32_t)sizeof(req->v2);
    req->v2.base.client_generation = app->generation;
    if (capyai_async_submit_v3(req, &job_id) == CAPYAI_ASYNC_OK) {
        app->pending = 1;
        app->job_id = job_id;
        app->pending_intent[0] = '\0';
    }
#else
    (void)app;
#endif
}

void capyai_chat_plan_confirm(struct capyai_chat_app *app, int approve) {
#ifdef CAPYOS_HAVE_CAPYAI
    struct capyai_async_request_v3 *req = &g_submit_request;
    struct capyai_perms perms;
    uint64_t job_id = 0u;
    int submit_rc;
    if (!app || !g_has_pending_plan ||
        g_pending_plan_generation != app->generation) {
        capyai_chat_clear_pending_plan(app);
        return;
    }
    if (!approve) {
        g_last_plan_status = CAPYAI_TASK_CANCELLED;
        g_last_plan_steps = g_pending_plan.step_count;
        capyai_chat_clear_pending_plan(app);
        capyai_chat_add_msg(app, CAPYAI_CHAT_ROLE_SYSTEM,
                            "Plano cancelado pelo usuario.");
        return;
    }
    if (app->pending || capyai_async_busy()) {
        capyai_chat_add_msg(app, CAPYAI_CHAT_ROLE_SYSTEM,
                            "Aguarde o pedido anterior terminar.");
        return;
    }
    capyai_chat_zero(req, sizeof(*req));
    capyai_chat_zero(&g_dispatch_context, sizeof(g_dispatch_context));
    if (kernel_desktop_shell_snapshot(&g_dispatch_context.shell,
                                      &g_dispatch_context.session) != 0) {
        capyai_chat_add_msg(app, CAPYAI_CHAT_ROLE_SYSTEM,
                            "Sessao do terminal indisponivel.");
        return;
    }
    req->abi_version = CAPYAI_ASYNC_REQUEST_ABI_V3;
    req->struct_size = (uint32_t)sizeof(*req);
    req->mode = CAPYAI_ASYNC_MODE_EXECUTE_PLAN;
    req->user_id = g_dispatch_context.session.user.uid;
    req->now_ms = g_pending_plan.task_meta.updated_at_ms + 1u;
    req->proposal = g_pending_plan;

    perms.allow_write = app->allow_write;
    perms.allow_delete = app->allow_delete;
    perms.allow_system_change = app->allow_system;
    req->grant.abi_version = CAPYAI_POLICY_ABI_V1;
    req->grant.struct_size = (uint32_t)sizeof(req->grant);
    req->grant.grant_id = g_next_grant_id++;
    if (req->grant.grant_id == 0u) req->grant.grant_id = g_next_grant_id++;
    req->grant.task_id = req->proposal.task_meta.task_id;
    req->grant.plan_id = req->proposal.task_meta.plan_id;
    req->grant.user_id = req->user_id;
    req->grant.capabilities =
        capyai_capabilities_from_legacy_perms(&perms) &
        req->proposal.required_capabilities;
    if (req->grant.capabilities == CAPYAI_CAP_NONE)
        req->grant.capabilities = CAPYAI_CAP_READ;
    if (app->allow_delete || app->allow_system)
        req->grant.flags = CAPYAI_GRANT_ELEVATED;
    req->grant.step_mask =
        ((uint64_t)1u << req->proposal.step_count) - (uint64_t)1u;
    req->grant.issued_at_ms = req->proposal.task_meta.updated_at_ms;
    req->grant.expires_at_ms = req->proposal.task_meta.expires_at_ms;
    for (size_t i = 0u; i < CAPYAI_PLAN_DIGEST_SIZE; ++i) {
        req->grant.plan_digest[i] = req->proposal.plan_digest[i];
    }

    req->v2.abi_version = CAPYAI_ASYNC_REQUEST_ABI_V2;
    req->v2.struct_size = (uint32_t)sizeof(req->v2);
    req->v2.base.perms = perms;
    capyai_chat_strlcpy(req->v2.base.session.last_file, app->last_file,
                        sizeof(req->v2.base.session.last_file));
    req->v2.base.session.turns = app->turns;
    req->v2.base.dispatch = capyai_chat_dispatch;
    req->v2.base.dispatch_ctx = &g_dispatch_context;
    req->v2.typed_dispatch = capyai_chat_typed_dispatch;
    req->v2.typed_dispatch_ctx = &g_dispatch_context;
    req->v2.base.client_generation = app->generation;

    submit_rc = capyai_async_submit_v3(req, &job_id);
    if (submit_rc == CAPYAI_ASYNC_OK) {
        g_dispatch_context_in_use = 1;
        app->pending = 1;
        app->job_id = job_id;
        capyai_chat_clear_pending_plan(app);
        capyai_chat_add_msg(app, CAPYAI_CHAT_ROLE_SYSTEM,
                            "Executando plano confirmado...");
    } else {
        capyai_chat_zero(&g_dispatch_context, sizeof(g_dispatch_context));
        capyai_chat_add_msg(app, CAPYAI_CHAT_ROLE_SYSTEM,
                            "Falha ao executar plano confirmado.");
    }
#else
    (void)approve;
    capyai_chat_clear_pending_plan(app);
#endif
}

void capyai_chat_plan_submit(struct capyai_chat_app *app) {
#ifdef CAPYOS_HAVE_CAPYAI
    struct capyai_async_request_v3 *request = &g_submit_request;
    int submit_rc;
    if (app->awaiting_plan_confirm) {
        if (chat_word_eq_ci(app->input, "confirmar") ||
            chat_word_eq_ci(app->input, "sim") ||
            chat_word_eq_ci(app->input, "executar")) {
            capyai_chat_plan_confirm(app, 1);
            return;
        }
        if (chat_word_eq_ci(app->input, "cancelar") ||
            chat_word_eq_ci(app->input, "nao")) {
            capyai_chat_plan_confirm(app, 0);
            return;
        }
        capyai_chat_clear_pending_plan(app);
    }
    if (chat_icontains(app->input, "status da tarefa") ||
        chat_icontains(app->input, "estado da tarefa")) {
        const char *msg = "Nenhuma tarefa multi-etapa ativa.";
        if (g_has_pending_plan) msg = "Tarefa aguardando confirmacao.";
        else if (g_last_plan_status == CAPYAI_TASK_VERIFIED)
            msg = "Ultima tarefa multi-etapa concluida com sucesso.";
        else if (g_last_plan_status == CAPYAI_TASK_CANCELLED)
            msg = "Ultima tarefa multi-etapa foi cancelada.";
        else if (g_last_plan_status == CAPYAI_TASK_FAILED)
            msg = "Ultima tarefa multi-etapa falhou.";
        (void)g_last_plan_steps;
        capyai_chat_add_msg(app, CAPYAI_CHAT_ROLE_ASSISTANT, msg);
        return;
    }
    if (app->pending || capyai_async_busy()) {
        capyai_chat_add_msg(app, CAPYAI_CHAT_ROLE_SYSTEM,
                            "Aguarde o pedido anterior terminar.");
        return;
    }
    capyai_chat_zero(request, sizeof(*request));
    if (!capyai_chat_runtime_is_ready() && capyai_chat_runtime_init() != 0) {
        capyai_chat_add_msg(app, CAPYAI_CHAT_ROLE_SYSTEM,
                            "Servico CapyAI indisponivel nesta sessao.");
        return;
    }
    capyai_chat_zero(&g_dispatch_context, sizeof(g_dispatch_context));
    if (kernel_desktop_shell_snapshot(&g_dispatch_context.shell,
                                      &g_dispatch_context.session) != 0) {
        capyai_chat_add_msg(app, CAPYAI_CHAT_ROLE_SYSTEM,
                            "Sessao do terminal indisponivel.");
        return;
    }
    request->abi_version = CAPYAI_ASYNC_REQUEST_ABI_V3;
    request->struct_size = (uint32_t)sizeof(*request);
    request->mode = CAPYAI_ASYNC_MODE_INTENT;
    request->user_id = g_dispatch_context.session.user.uid;
    request->now_ms = (uint64_t)(app->turns + 1u) * 1000u;
    request->v2.abi_version = CAPYAI_ASYNC_REQUEST_ABI_V2;
    request->v2.struct_size = (uint32_t)sizeof(request->v2);
    chat_resolve_intent(app, request->v2.base.intent,
                        sizeof(request->v2.base.intent));
    request->v2.base.perms.allow_write = app->allow_write;
    request->v2.base.perms.allow_delete = app->allow_delete;
    request->v2.base.perms.allow_system_change = app->allow_system;
    capyai_chat_strlcpy(request->v2.base.session.last_file, app->last_file,
                        sizeof(request->v2.base.session.last_file));
    request->v2.base.session.turns = app->turns;
    request->v2.base.dispatch = capyai_chat_dispatch;
    request->v2.base.dispatch_ctx = &g_dispatch_context;
    request->v2.typed_dispatch = capyai_chat_typed_dispatch;
    request->v2.typed_dispatch_ctx = &g_dispatch_context;
    request->v2.base.client_generation = app->generation;

    submit_rc = capyai_async_submit_v3(request, &app->job_id);
    if (submit_rc == CAPYAI_ASYNC_OK) {
        g_dispatch_context_in_use = 1;
        app->pending = 1;
        capyai_chat_strlcpy(app->pending_intent, request->v2.base.intent,
                            sizeof(app->pending_intent));
        capyai_chat_add_msg(app, CAPYAI_CHAT_ROLE_SYSTEM, "Processando...");
    } else if (submit_rc == CAPYAI_ASYNC_ERR_BUSY) {
        capyai_chat_add_msg(app, CAPYAI_CHAT_ROLE_SYSTEM,
                            "Aguarde o pedido anterior terminar.");
    } else {
        app->job_id = 0u;
        capyai_chat_add_msg(app, CAPYAI_CHAT_ROLE_SYSTEM,
                            "Falha ao iniciar o worker CapyAI.");
    }
    if (submit_rc != CAPYAI_ASYNC_OK) {
        capyai_chat_zero(&g_dispatch_context, sizeof(g_dispatch_context));
    }
#else
    capyai_chat_add_msg(app, CAPYAI_CHAT_ROLE_SYSTEM,
                        "IA indisponivel nesta build (compile com ../CapyAI).");
#endif
}

void capyai_chat_plan_handle_completion(
    struct capyai_chat_app *app, int poll_rc,
    const char *submitted_intent,
    const struct capyai_async_response *response) {
#ifdef CAPYOS_HAVE_CAPYAI
    if (poll_rc < 0) {
        capyai_chat_add_msg(app, CAPYAI_CHAT_ROLE_SYSTEM,
                            "Resposta assincrona descartada com seguranca.");
        return;
    }
    if (response->mode == CAPYAI_ASYNC_MODE_PRELOAD_MODEL) return;
    if (response->has_plan_proposal) {
        g_pending_plan = response->proposal;
        g_pending_plan_generation = app->generation;
        g_has_pending_plan = 1;
        g_last_plan_status = CAPYAI_TASK_AWAITING_AUTHORIZATION;
        g_last_plan_steps = response->proposal.step_count;
        app->awaiting_plan_confirm = 1u;
        capyai_chat_add_msg(app, CAPYAI_CHAT_ROLE_ASSISTANT, response->summary);
        return;
    }
    if (response->mode == CAPYAI_ASYNC_MODE_EXECUTE_PLAN) {
        g_last_plan_status = response->proposal.task_meta.status;
        g_last_plan_steps = response->proposal.step_count;
    }
    capyai_chat_strlcpy(app->last_file, response->session.last_file,
                        sizeof(app->last_file));
    app->turns = response->session.turns;
    chat_record_clarification(app, submitted_intent, &response->plan);
    capyai_chat_add_msg(app,
                        response->status == CAPYAI_ASYNC_DONE
                            ? CAPYAI_CHAT_ROLE_ASSISTANT
                            : CAPYAI_CHAT_ROLE_SYSTEM,
                        response->summary);
#else
    (void)app; (void)poll_rc; (void)submitted_intent; (void)response;
#endif
}
