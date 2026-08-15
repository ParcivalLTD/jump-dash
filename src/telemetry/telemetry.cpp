#include "telemetry/telemetry.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <vector>

namespace jd {
namespace {

size_t round_up_pow2(size_t v) {
  size_t p = 1;
  while (p < v) p <<= 1;
  return p;
}

struct Stage {
  const char* name;
  int64_t InputEvent::*from;
  int64_t InputEvent::*to;
};

constexpr Stage kStages[] = {
    {"signal -> decision", &InputEvent::t_signal_origin, &InputEvent::t_decision},
    {"decision -> sim", &InputEvent::t_decision, &InputEvent::t_consumed_by_sim},
    {"sim -> present", &InputEvent::t_consumed_by_sim, &InputEvent::t_present_returned},
    {"TOTAL signal -> present", &InputEvent::t_signal_origin, &InputEvent::t_present_returned},
};

// Nearest-rank percentile on an already-sorted vector.
double percentile(const std::vector<double>& sorted, double p) {
  if (sorted.empty()) return 0.0;
  size_t idx = static_cast<size_t>(p * static_cast<double>(sorted.size() - 1) + 0.5);
  return sorted[std::min(idx, sorted.size() - 1)];
}

}  // namespace

TelemetryBuffer::TelemetryBuffer(size_t capacity_pow2) {
  size_t cap = round_up_pow2(std::max<size_t>(capacity_pow2, 64));
  mask_ = cap - 1;
  events_ = std::make_unique<InputEvent[]>(cap);
}

bool TelemetryBuffer::live(uint64_t seq) const {
  uint64_t head = write_cursor_.load(std::memory_order_acquire);
  uint64_t capacity = mask_ + 1;
  if (seq >= head) return false;
  return head - seq <= capacity;
}

uint64_t TelemetryBuffer::dropped() const {
  uint64_t head = write_cursor_.load(std::memory_order_relaxed);
  uint64_t capacity = mask_ + 1;
  return head > capacity ? head - capacity : 0;
}

EventHandle TelemetryBuffer::begin_event(InputSource source, int64_t t_signal_origin,
                                         int64_t t_decision, bool vsync,
                                         int32_t sdl_queue_age_us) {
  uint64_t seq = write_cursor_.fetch_add(1, std::memory_order_acq_rel);
  InputEvent* e = slot(seq);
  e->id = seq;
  e->t_signal_origin = t_signal_origin;
  e->t_decision = t_decision;
  e->t_consumed_by_sim = kNoStamp;
  e->t_present_returned = kNoStamp;
  e->sim_tick = 0;
  e->frame_index = 0;
  e->sdl_queue_age_us = sdl_queue_age_us;
  e->source = static_cast<uint8_t>(source);
  e->applied = 0;
  e->vsync = vsync ? 1u : 0u;
  return EventHandle{seq};
}

void TelemetryBuffer::stamp_consumed(EventHandle h, int64_t t, uint64_t sim_tick,
                                     bool applied) {
  if (!h.valid() || !live(h.seq)) return;
  InputEvent* e = slot(h.seq);
  if (e->id != h.seq) return;
  e->t_consumed_by_sim = t;
  e->sim_tick = sim_tick;
  e->applied = applied ? 1u : 0u;
}

void TelemetryBuffer::stamp_presented(EventHandle h, int64_t t, uint64_t frame_index) {
  if (!h.valid() || !live(h.seq)) return;
  InputEvent* e = slot(h.seq);
  if (e->id != h.seq) return;
  e->t_present_returned = t;
  e->frame_index = frame_index;
}

bool TelemetryBuffer::write_csv(const char* path) const {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out) return false;

  out << "event_id,source,vsync,applied,sim_tick,frame_index,sdl_queue_age_us,"
         "t_signal_origin_ns,t_decision_ns,t_consumed_by_sim_ns,t_present_returned_ns\n";

  uint64_t head = write_cursor_.load(std::memory_order_acquire);
  uint64_t capacity = mask_ + 1;
  uint64_t first = head > capacity ? head - capacity : 0;

  auto field = [&out](int64_t v) {
    if (v == kNoStamp) {
      out << ',';
    } else {
      out << v << ',';
    }
  };

  for (uint64_t seq = first; seq < head; ++seq) {
    const InputEvent& e = *slot(seq);
    if (e.id != seq) continue;  // torn/recycled slot
    out << e.id << ','
        << to_string(static_cast<InputSource>(e.source)) << ','
        << static_cast<int>(e.vsync) << ','
        << static_cast<int>(e.applied) << ','
        << e.sim_tick << ','
        << e.frame_index << ','
        << e.sdl_queue_age_us << ',';
    field(e.t_signal_origin);
    field(e.t_decision);
    field(e.t_consumed_by_sim);
    // Last column: no trailing comma.
    if (e.t_present_returned == kNoStamp) {
      out << '\n';
    } else {
      out << e.t_present_returned << '\n';
    }
  }
  return static_cast<bool>(out);
}

void TelemetryBuffer::print_summary() const {
  uint64_t head = write_cursor_.load(std::memory_order_acquire);
  uint64_t capacity = mask_ + 1;
  uint64_t first = head > capacity ? head - capacity : 0;

  std::printf("\n=== jumpdash input latency (%llu events)",
              static_cast<unsigned long long>(head - first));
  if (dropped() > 0) {
    std::printf(", %llu dropped by ring wrap", static_cast<unsigned long long>(dropped()));
  }
  std::printf(" ===\n");

  if (head == first) {
    std::printf("  (no input events recorded)\n");
    return;
  }

  std::printf("%-26s %8s %8s %8s %8s %8s\n", "stage", "n", "mean", "p50", "p95", "max");
  for (const Stage& stage : kStages) {
    std::vector<double> ms;
    ms.reserve(static_cast<size_t>(head - first));
    for (uint64_t seq = first; seq < head; ++seq) {
      const InputEvent& e = *slot(seq);
      if (e.id != seq) continue;
      int64_t a = e.*(stage.from);
      int64_t b = e.*(stage.to);
      if (a == kNoStamp || b == kNoStamp) continue;
      ms.push_back(ns_to_ms(b - a));
    }
    if (ms.empty()) {
      std::printf("%-26s %8d %8s %8s %8s %8s\n", stage.name, 0, "-", "-", "-", "-");
      continue;
    }
    std::sort(ms.begin(), ms.end());
    double sum = 0.0;
    for (double v : ms) sum += v;
    std::printf("%-26s %8zu %8.3f %8.3f %8.3f %8.3f\n", stage.name, ms.size(),
                sum / static_cast<double>(ms.size()), percentile(ms, 0.50),
                percentile(ms, 0.95), ms.back());
  }
  std::printf("(milliseconds; software stages only — display latency after present is\n"
              " invisible here and is what the 240fps protocol in phase 4 measures)\n");
}

}  // namespace jd
