#pragma once

#include <cstddef>
#include <cstdint>

#include "game/level.h"

namespace jd {

struct StepResult {
  bool jump_applied = false;  // an impulse was applied on this tick
  bool died = false;
  bool completed = false;
};

// Fixed-timestep cube simulation. Deterministic, allocation-free, and unaware of
// rendering or wall-clock time: it advances exactly one kSimDt per step() call.
class Sim {
 public:
  void reset(const Level* level);
  void restart();  // back to the level start, keeps counters

  // Advances one tick. `jump_requested` is consumed by this tick only; it is not
  // buffered across ticks (see DECISIONS.md).
  StepResult step(bool jump_requested);

  float x() const { return x_; }
  float y() const { return y_; }
  float vel_y() const { return vel_y_; }
  bool grounded() const { return grounded_; }
  uint64_t tick() const { return tick_; }
  uint32_t deaths() const { return deaths_; }
  uint32_t completions() const { return completions_; }
  const Level* level() const { return level_; }

 private:
  void resolve_contacts(float prev_y, StepResult* out);

  const Level* level_ = nullptr;
  float x_ = 0.0f;
  float y_ = 0.0f;
  float vel_y_ = 0.0f;
  bool grounded_ = true;
  uint64_t tick_ = 0;
  uint32_t deaths_ = 0;
  uint32_t completions_ = 0;
  // Monotone scan cursor into the x-sorted obstacle list. The cube only ever
  // moves right, so collision stays O(1) amortised with no allocation.
  size_t cursor_ = 0;
};

}  // namespace jd
