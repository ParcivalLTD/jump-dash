#pragma once

#include <opencv2/core.hpp>

#include <string>

#include "input/silhouette.h"
#include "telemetry/clock.h"

namespace jd {

// Everything the detectors need in order to express thresholds as fractions of
// body height, so the system does not care how far back the player stands.
struct CalibrationProfile {
  bool valid = false;
  float floor_y_px = 0.0f;            // image row of the feet
  float body_top_y_px = 0.0f;
  float body_height_px = 0.0f;
  float resting_centroid_y_px = 0.0f;
  float resting_area_px = 0.0f;
  float noise_sigma = 0.0f;           // per-pixel temporal stddev, grey levels
  float centroid_jitter_px = 0.0f;    // how much the centroid moved while still
  int frames_used = 0;

  // The only sanctioned way to turn a threshold into pixels.
  float fraction_of_body(float fraction) const { return fraction * body_height_px; }
};

enum class CalibrationStage {
  LearningBackground,  // scene must be empty and still
  WaitingForSubject,   // step into frame
  Measuring,           // stand still for kHoldSeconds
  Done,
  Failed,
};

const char* to_string(CalibrationStage stage);

// Three seconds of standing still, as the spec requires. The background is
// learned first, while the frame is empty, because a subject who is already
// standing still cannot be separated from an unknown background — with no motion
// and no prior model there is simply nothing to separate them by. So the protocol
// is: empty scene, then step in, then hold.
class Calibrator {
 public:
  void begin();

  // Feed one frame. Returns the current stage; check profile() once it is Done.
  CalibrationStage update(const Silhouette& sil, const cv::Mat& grey, TimePoint t);

  CalibrationStage stage() const { return stage_; }
  const CalibrationProfile& profile() const { return profile_; }
  // Human-readable reason for the most recent restart or transition.
  const std::string& note() const { return note_; }
  // Seconds still to hold, for the on-screen/console prompt.
  double hold_remaining_s(TimePoint t) const;

 private:
  void restart_measuring(const std::string& why, TimePoint t);
  void finish(TimePoint t);

  CalibrationStage stage_ = CalibrationStage::LearningBackground;
  CalibrationProfile profile_;
  std::string note_;

  TimePoint stage_started_{};
  TimePoint measure_started_{};

  int quiet_frames_ = 0;
  int subject_frames_ = 0;
  int frames_ = 0;

  // Accumulators over the hold window.
  double sum_floor_ = 0.0, sum_top_ = 0.0, sum_height_ = 0.0;
  double sum_centroid_ = 0.0, sum_area_ = 0.0;
  double min_height_ = 0.0, max_height_ = 0.0;
  double min_centroid_ = 0.0, max_centroid_ = 0.0;

  // Per-pixel temporal statistics, for the noise figure.
  cv::Mat sum_;    // CV_32F
  cv::Mat sum_sq_; // CV_32F
  int noise_frames_ = 0;
};

}  // namespace jd
