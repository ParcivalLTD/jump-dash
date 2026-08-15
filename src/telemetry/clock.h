#pragma once

#include <chrono>
#include <cstdint>

namespace jd {

using Clock = std::chrono::steady_clock;
using TimePoint = Clock::time_point;

// All timestamps are stored as nanoseconds relative to a process-wide epoch taken
// once at startup. Absolute steady_clock values are meaningless across runs and
// large enough to lose precision when a tool parses them as a double; relative
// nanoseconds stay exact in an int64 for ~292 years.
inline TimePoint epoch() {
  static const TimePoint kEpoch = Clock::now();
  return kEpoch;
}

inline int64_t to_ns(TimePoint t) {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(t - epoch()).count();
}

inline TimePoint now() { return Clock::now(); }

inline int64_t now_ns() { return to_ns(now()); }

inline double ns_to_ms(int64_t ns) { return static_cast<double>(ns) * 1e-6; }

}  // namespace jd
