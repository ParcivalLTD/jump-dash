#pragma once

#include "input/calibration.h"
#include "input/silhouette.h"

namespace jd {

// Why the detector was hard-reset. Every one of these is logged with a timestamp;
// none of them is ever swallowed, because a reset the operator cannot see is
// indistinguishable from a detector that quietly stopped working.
enum class ResetReason {
  None,
  SubjectLost,    // nobody in frame
  AreaJump,       // foreground area changed abruptly
  LightingShift,  // scene luminance moved well outside sensor noise
  CameraStall,    // the device stopped delivering frames
};

const char* to_string(ResetReason reason);

// Watches the scene for the conditions under which any detector's output would
// be garbage. When one fires the caller must hard-reset the detector and pause
// the game rather than emit events it cannot stand behind.
//
// Every threshold is relative to the calibrated resting values, so the monitor
// is invariant to how far back the player stands and how bright the room is.
class SceneMonitor {
 public:
  void configure(const CalibrationProfile& profile);
  void reset();

  // Returns non-None on the frame a hard reset becomes necessary. It latches:
  // it will not fire again until recover() is called.
  ResetReason update(const Silhouette& sil);

  // Called once the scene looks usable again.
  void recover();

  bool tripped() const { return tripped_ != ResetReason::None; }
  ResetReason tripped_reason() const { return tripped_; }

  // True when the scene has looked normal for long enough to resume.
  bool looks_recovered() const { return healthy_frames_ >= kHealthyFramesToResume; }

 private:
  static constexpr int kLostFramesToTrip = 8;      // ~0.27 s at 30 fps
  static constexpr int kShiftFramesToTrip = 3;
  static constexpr int kHealthyFramesToResume = 20;

  CalibrationProfile profile_;
  bool configured_ = false;

  float prev_area_ = -1.0f;
  float grey_ema_ = -1.0f;
  int lost_frames_ = 0;
  int shift_frames_ = 0;
  int healthy_frames_ = 0;
  ResetReason tripped_ = ResetReason::None;
};

}  // namespace jd
