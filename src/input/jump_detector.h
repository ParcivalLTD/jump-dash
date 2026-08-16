#pragma once

#include <chrono>
#include <optional>

#include <opencv2/core.hpp>

namespace jd {

// A detected jump. `t_frame_captured` is the instant VideoCapture::read returned
// the frame the decision was derived from — it is the signal origin, not the
// moment the detector finished thinking. Keeping both means the detector's own
// compute cost is always visible as t_decision - t_frame_captured.
struct JumpEvent {
  std::chrono::steady_clock::time_point t_frame_captured;
  std::chrono::steady_clock::time_point t_decision;
  float confidence;
};

class JumpDetector {
 public:
  virtual ~JumpDetector() = default;
  virtual std::optional<JumpEvent> update(const cv::Mat&,
      std::chrono::steady_clock::time_point t_captured) = 0;
  virtual void reset() = 0;
  virtual const char* name() const = 0;
};

}  // namespace jd
