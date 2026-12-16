#!/usr/bin/env python3
"""Static cross-repo wiring contract for graphical desktop logout."""

from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


def function_body(source: str, signature: str) -> str:
    start = source.find(signature)
    if start < 0:
        raise AssertionError(f"missing function: {signature}")
    opening = source.find("{", start)
    if opening < 0:
        raise AssertionError(f"missing function body: {signature}")
    depth = 0
    for index in range(opening, len(source)):
        if source[index] == "{":
            depth += 1
        elif source[index] == "}":
            depth -= 1
            if depth == 0:
                return source[opening + 1 : index]
    raise AssertionError(f"unterminated function body: {signature}")


def main() -> None:
    desktop = (ROOT / "src/desktop/desktop.c").read_text(encoding="utf-8")
    runtime = (ROOT / "src/desktop/desktop_runtime.c").read_text(
        encoding="utf-8"
    )
    menu_logout = function_body(desktop, "static void menu_action_logout(")
    assert "desktop_request_logout()" in menu_logout
    assert "desktop_stop()" not in menu_logout

    menu_reboot = function_body(desktop, "static void menu_action_reboot(")
    assert "desktop_request_reboot()" in menu_reboot
    assert "desktop_stop()" not in menu_reboot

    menu_shutdown = function_body(desktop, "static void menu_action_shutdown(")
    assert "desktop_request_shutdown()" in menu_shutdown
    assert "desktop_stop()" not in menu_shutdown

    request_logout = function_body(runtime, "int desktop_request_logout(")
    guard = request_logout.find("!g_desktop_active || !g_desktop_shell_ctx")
    mark = request_logout.find("shell_request_logout(g_desktop_shell_ctx)")
    stop = request_logout.find("desktop_stop();")
    assert guard >= 0, "logout must fail closed without a live desktop context"
    assert guard < mark < stop, "logout must mark the session before stopping GUI"
    assert "return -1" in request_logout
    assert "return 0" in request_logout

    request_reboot = function_body(runtime, "int desktop_request_reboot(")
    r_guard = request_reboot.find("!g_desktop_active")
    r_mark = request_reboot.find("kernel_request_reboot()")
    r_stop = request_reboot.find("desktop_stop();")
    assert 0 <= r_guard < r_mark < r_stop, "reboot must guard and mark before stopping GUI"
    assert "return -1" in request_reboot and "return 0" in request_reboot

    request_shutdown = function_body(runtime, "int desktop_request_shutdown(")
    s_guard = request_shutdown.find("!g_desktop_active")
    s_mark = request_shutdown.find("kernel_request_shutdown()")
    s_stop = request_shutdown.find("desktop_stop();")
    assert 0 <= s_guard < s_mark < s_stop, "shutdown must guard and mark before stopping GUI"
    assert "return -1" in request_shutdown and "return 0" in request_shutdown

    aguas_shell = (ROOT / "src/desktop/aguas_shell.c").read_text(encoding="utf-8")
    assert "desktop_request_logout()" in function_body(
        aguas_shell, "void aguas_shell_trigger_logout("
    )
    assert "desktop_request_reboot()" in function_body(
        aguas_shell, "void aguas_shell_trigger_reboot("
    )
    assert "desktop_request_shutdown()" in function_body(
        aguas_shell, "void aguas_shell_trigger_shutdown("
    )

    capy_menu = (ROOT / "src/desktop/capy_menu.c").read_text(encoding="utf-8")
    activate_row = function_body(capy_menu, "static void activate_capy_row(")
    shutdown_case_start = activate_row.find("case CM_ROW_SHUTDOWN:")
    shutdown_case_end = activate_row.find("break;", shutdown_case_start)
    assert shutdown_case_start >= 0 and shutdown_case_end > shutdown_case_start
    shutdown_case = activate_row[shutdown_case_start:shutdown_case_end]
    assert "power_menu_open" in shutdown_case, (
        "Start menu shutdown button must open interactive power options"
    )
    assert "aguas_shell_trigger_shutdown()" not in shutdown_case, (
        "Start menu shutdown button must not power off immediately"
    )

    activate_power = function_body(capy_menu, "static void activate_power_opt(")
    assert "aguas_shell_trigger_logout()" in activate_power
    assert "aguas_shell_trigger_reboot()" in activate_power
    assert "aguas_shell_trigger_shutdown()" in activate_power

    open_term = function_body(desktop, "void desktop_open_terminal(")
    assert "AGUAS_DOCK_SAFE_BOTTOM" in open_term, (
        "Terminal geometry must account for Dock safe area"
    )
    assert "AGUAS_MENUBAR_H" in open_term, (
        "Terminal geometry must account for top menubar"
    )
    assert "compositor_window_title_height()" in open_term, (
        "Terminal geometry must account for window title bar height"
    )
    assert "960u" in open_term and "544u" in open_term, (
        "Terminal default dimensions must be bounded so it never fills the screen"
    )

    runtime_start = function_body(runtime, "int desktop_runtime_start(")
    adopt = runtime_start.find("desktop_scheduler_adopt_current()")
    rebind = runtime_start.find(
        "session_set_active(shell_context_session(ctx))", adopt
    )
    preempt_off = runtime_start.find("scheduler_preempt_disable()", rebind)
    initial_frame = runtime_start.find(
        "desktop_present_initial_frame", preempt_off
    )
    preempt_on = runtime_start.find("scheduler_preempt_enable()", initial_frame)
    assert adopt >= 0 and rebind > adopt, "adopted desktop task must receive session"
    assert preempt_off >= 0 and preempt_off < initial_frame < preempt_on, (
        "initial frame must be guarded"
    )
    adopt_failure = runtime_start[
        runtime_start.find("if (desktop_scheduler_adopt_current()") : rebind
    ]
    assert "desktop_shutdown(&g_desktop)" in adopt_failure
    assert "session_set_active(previous_session)" in adopt_failure

    scoped_shell = function_body(
        runtime, "int kernel_desktop_dispatch_shell_command_scoped("
    )
    shell_lookup = scoped_shell.find("desktop_session = shell_context_session(ctx)")
    shell_guard = scoped_shell.find("if (!desktop_session)", shell_lookup)
    shell_bind = scoped_shell.find("session_set_active(desktop_session)", shell_guard)
    assert 0 <= shell_lookup < shell_guard < shell_bind
    assert "ctx == g_desktop_shell_ctx" not in scoped_shell

    scoped_typed = function_body(
        runtime, "int kernel_desktop_run_session_operation_scoped("
    )
    typed_lookup = scoped_typed.find("operation_session = shell_context_session(ctx)")
    typed_guard = scoped_typed.find("if (!operation_session)", typed_lookup)
    typed_bind = scoped_typed.find("session_set_active(operation_session)", typed_guard)
    assert 0 <= typed_lookup < typed_guard < typed_bind

    print("[tests] desktop logout contract OK")


if __name__ == "__main__":
    main()
