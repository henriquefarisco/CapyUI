#!/usr/bin/env python3
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def assert_contains(path: Path, needles: list[str]) -> None:
    text = path.read_text(encoding="utf-8")
    for n in needles:
        if n not in text:
            raise AssertionError(f"missing {n!r} in {path}")


def main() -> int:
    tm = ROOT / "src/apps/task_manager.c"
    tm_dl = ROOT / "src/apps/task_manager_display_list.c"
    tm_ct = ROOT / "src/apps/task_manager_containers.c"
    dr = ROOT / "src/desktop/desktop_runtime.c"

    assert_contains(
        tm,
        [
            "TASK_MANAGER_TAB_COUNT 4",
            "TASK_MANAGER_VIEW_CONTAINERS",
            "task_manager_containers_force_kill_row",
            "task_manager_open_view",
        ],
    )
    assert_contains(
        tm_dl,
        [
            "TASK_MANAGER_TAB_COUNT 4",
            "TASK_MANAGER_VIEW_CONTAINERS",
            "task_manager_dl_emit_containers_rows",
            "task_manager_containers_format_banner",
        ],
    )
    assert_contains(
        tm_ct,
        [
            "container_iter_first",
            "container_force_kill",
            "container_system_summary_get",
        ],
    )
    assert_contains(
        dr,
        [
            "KEY_FORCE_QUIT",
            "container_force_kill_unresponsive_or_focused",
            "task_manager_open_view(TASK_MANAGER_VIEW_CONTAINERS)",
            "CAPY_TIER_DESKTOP_INTERACTIVE",
        ],
    )
    print("[PASS] test_container_monitor_contract")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
