#ifndef APPS_TASK_MANAGER_CONTAINERS_H
#define APPS_TASK_MANAGER_CONTAINERS_H

#include "kernel/container.h"
#include <stddef.h>
#include <stdint.h>

int task_manager_containers_count(void);
uint64_t task_manager_containers_snapshot_hash(uint64_t seed);
int task_manager_container_for_row(int row, struct capy_container_stats *out);
int task_manager_containers_force_kill_row(int row);
void task_manager_containers_format_banner(char *buf, size_t cap);
void task_manager_containers_format_usage(const struct capy_container_stats *st,
                                          char *ram_buf, size_t ram_cap,
                                          char *cpu_buf, size_t cpu_cap);

#endif /* APPS_TASK_MANAGER_CONTAINERS_H */
