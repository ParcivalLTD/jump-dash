#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>

#include "input/input_source.h"
#include "telemetry/clock.h"

namespace jd {

// Sentinel for a stage that never happened (event dropped, or run ended before the
// event reached that stage). Analysis tools treat this as "missing", not as zero.
inline constexpr int64_t kNoStamp = INT64_MIN;

// One input event, tracked across every stage of the pipeline. Timestamps are
// nanoseconds relative to the process epoch (see clock.h).
//
// Stage meanings, in order:
//   t_signal_origin   the earliest instant software can attribute the intent to.
//                     Keyboard: the moment SDL_PollEvent handed us the event.
//                     Synthetic: the scheduled fire time.
//                     Camera (phase 2): VideoCapture::read return.
//   t_decision        the moment we classified it as a jump and published it.
//   t_consumed_by_sim the sim tick that read the mailbox.
//   t_present_returned the moment SDL_RenderPresent returned for the frame that
//                     drew the resulting state.
struct InputEvent {
  uint64_t id = 0;
  int64_t t_signal_origin = kNoStamp;
  int64_t t_decision = kNoStamp;
  int64_t t_consumed_by_sim = kNoStamp;
  int64_t t_present_returned = kNoStamp;
  uint64_t sim_tick = 0;
  uint64_t frame_index = 0;
  // Gap between SDL's own event timestamp and our poll instant. Reveals events
  // sitting in the OS/SDL queue because the loop polled too late. Millisecond
  // source resolution, so it is observability only, never a latency stage.
  int32_t sdl_queue_age_us = -1;
  uint8_t source = 0;
  uint8_t applied = 0;   // did the sim actually apply a jump impulse?
  uint8_t vsync = 0;     // vsync state at the time of the event
};

// A stable reference to a claimed slot. Carries the sequence number so a late
// stamp cannot corrupt a slot that has since been recycled by a wrapped ring.
struct EventHandle {
  uint64_t seq = UINT64_MAX;
  bool valid() const { return seq != UINT64_MAX; }
};

// Single-producer-friendly lock-free ring. Slots are claimed with one atomic
// fetch_add and then written in place; later stages stamp the same slot through
// its handle. Nothing here allocates or locks after construction, so it is safe
// to call from the game loop.
//
// Phase 2 note: the camera thread will claim and fill the origin/decision stages
// while the game thread stamps the sim/present stages. Those are disjoint fields
// of a slot whose handle is published through the mailbox, so no field is ever
// written by two threads.
class TelemetryBuffer {
 public:
  explicit TelemetryBuffer(size_t capacity_pow2 = 1u << 16);

  // Claims a slot and initialises it with the origin/decision stages.
  EventHandle begin_event(InputSource source, int64_t t_signal_origin,
                          int64_t t_decision, bool vsync, int32_t sdl_queue_age_us = -1);

  // Stamps a later stage. Silently ignores handles whose slot has been recycled.
  void stamp_consumed(EventHandle h, int64_t t, uint64_t sim_tick, bool applied);
  void stamp_presented(EventHandle h, int64_t t, uint64_t frame_index);

  uint64_t claimed() const { return write_cursor_.load(std::memory_order_relaxed); }
  uint64_t dropped() const;

  // Writes every retained event as CSV. Allocates; call at shutdown only.
  bool write_csv(const char* path) const;

  // Prints per-stage mean/p50/p95/max to stdout. Allocates; shutdown only.
  void print_summary() const;

 private:
  InputEvent* slot(uint64_t seq) { return &events_[seq & mask_]; }
  const InputEvent* slot(uint64_t seq) const { return &events_[seq & mask_]; }
  bool live(uint64_t seq) const;

  size_t mask_;
  std::unique_ptr<InputEvent[]> events_;
  std::atomic<uint64_t> write_cursor_{0};
};

}  // namespace jd
