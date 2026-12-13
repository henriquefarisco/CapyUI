#include "task_manager_containers.h"
#include "kernel/container.h"
#include <stddef.h>
#include <stdint.h>

static int tm_append_str(char *dst, int pos, int cap, const char *s) {
  if (!dst || !s || cap <= 0) return pos;
  for (int i = 0; s[i] && pos < cap - 1; ++i) dst[pos++] = s[i];
  dst[pos] = '\0';
  return pos;
}

static int tm_append_u64(char *dst, int pos, int cap, uint64_t val) {
  char tmp[24];
  int tp = 0;
  if (!dst || cap <= 0) return pos;
  if (val == 0u) {
    if (pos < cap - 1) dst[pos++] = '0';
    dst[pos] = '\0';
    return pos;
  }
  while (val > 0u && tp < (int)sizeof(tmp)) {
    tmp[tp++] = (char)('0' + (val % 10u));
    val /= 10u;
  }
  for (int i = tp - 1; i >= 0 && pos < cap - 1; --i) dst[pos++] = tmp[i];
  dst[pos] = '\0';
  return pos;
}

int task_manager_containers_count(void) {
  struct container_iter it;
  struct capy_container_stats st;
  int n = 0;
  for (int ok = container_iter_first(&it, &st); ok;
       ok = container_iter_next(&it, &st)) {
    n++;
  }
  return n;
}

uint64_t task_manager_containers_snapshot_hash(uint64_t seed) {
  struct container_iter it;
  struct capy_container_stats st;
  struct capy_system_qos_summary sum;
  container_system_summary_get(&sum);
  seed ^= sum.active_containers + (sum.unresponsive_count << 8) +
          (sum.force_kills_total << 16);
  for (int ok = container_iter_first(&it, &st); ok;
       ok = container_iter_next(&it, &st)) {
    seed ^= (uint64_t)st.id * 0x9E3779B97F4A7C15ull;
    seed ^= (st.rss_pages << 12) ^ (uint64_t)st.state ^
            ((uint64_t)st.unresponsive << 24);
    seed ^= (st.cpu_ticks_bsp + st.cpu_ticks_ap) << 4;
  }
  return seed;
}

int task_manager_container_for_row(int row, struct capy_container_stats *out) {
  struct container_iter it;
  struct capy_container_stats st;
  int idx = 0;
  if (row < 0 || !out) return -1;
  for (int ok = container_iter_first(&it, &st); ok;
       ok = container_iter_next(&it, &st)) {
    if (idx == row) {
      *out = st;
      return 0;
    }
    idx++;
  }
  return -1;
}

int task_manager_containers_force_kill_row(int row) {
  struct capy_container_stats st;
  if (task_manager_container_for_row(row, &st) != 0) return -1;
  if (st.tier < CAPY_TIER_APP_CONTAINER) return -1;
  return container_force_kill(st.id, 0);
}

void task_manager_containers_format_banner(char *buf, size_t cap) {
  struct capy_system_qos_summary sum;
  int p = 0;
  int c = (int)cap;
  if (!buf || cap == 0u) return;
  container_system_summary_get(&sum);
  buf[0] = '\0';
  p = tm_append_str(buf, p, c, "CPUs:");
  p = tm_append_u64(buf, p, c, sum.online_cpus);
  p = tm_append_str(buf, p, c, " Core:");
  p = tm_append_u64(buf, p, c, sum.core_reserve_kib / 1024u);
  p = tm_append_str(buf, p, c, "M Desk:");
  p = tm_append_u64(buf, p, c, sum.desktop_reserve_kib / 1024u);
  p = tm_append_str(buf, p, c, "M Free:");
  p = tm_append_u64(buf, p, c, sum.free_ram_kib / 1024u);
  p = tm_append_str(buf, p, c, "M Hung:");
  (void)tm_append_u64(buf, p, c, sum.unresponsive_count);
}

void task_manager_containers_format_usage(const struct capy_container_stats *st,
                                          char *ram_buf, size_t ram_cap,
                                          char *cpu_buf, size_t cpu_cap) {
  if (ram_buf && ram_cap > 0u && st) {
    uint64_t rss_kib = st->rss_pages * 4u;
    uint64_t max_mib = (st->max_ram_pages * 4u) / 1024u;
    int p = 0;
    int c = (int)ram_cap;
    ram_buf[0] = '\0';
    p = tm_append_u64(ram_buf, p, c, rss_kib >= 1024u ? rss_kib / 1024u : rss_kib);
    p = tm_append_str(ram_buf, p, c, rss_kib >= 1024u ? "M/" : "K/");
    if (st->max_ram_pages == 0u) {
      (void)tm_append_str(ram_buf, p, c, "unlim");
    } else {
      p = tm_append_u64(ram_buf, p, c, max_mib > 0u ? max_mib : (st->max_ram_pages * 4u));
      (void)tm_append_str(ram_buf, p, c, max_mib > 0u ? "M" : "K");
    }
  }
  if (cpu_buf && cpu_cap > 0u && st) {
    int p = 0;
    int c = (int)cpu_cap;
    cpu_buf[0] = '\0';
    p = tm_append_u64(cpu_buf, p, c, st->cpu_ticks_ap);
    p = tm_append_str(cpu_buf, p, c, "/");
    (void)tm_append_u64(cpu_buf, p, c, st->cpu_ticks_bsp);
  }
}
