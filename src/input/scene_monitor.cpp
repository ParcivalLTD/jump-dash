#include "input/scene_monitor.h"

#include <algorithm>
#include <cmath>

namespace jd {
namespace {

// Fractions of the calibrated resting blob area / of sensor noise.
constexpr float kSubjectLostAreaFraction = 0.30f;
constexpr float kAreaJumpFraction = 0.60f;
constexpr float kLightingSigmas = 6.0f;
constexpr float kLightingFloorGreyLevels = 10.0f;  // never trip on sub-noise wobble
constexpr float kGreyEmaAlpha = 0.05f;

}  // namespace

const char* to_string(ResetReason reason) {
  switch (reason) {
    case ResetReason::None: return "none";
    case ResetReason::SubjectLost: return "subject-lost";
    case ResetReason::AreaJump: return "area-jump";
    case ResetReason::LightingShift: return "lighting-shift";
    case ResetReason::CameraStall: return "camera-stall";
  }
  return "?";
}

void SceneMonitor::configure(const CalibrationProfile& profile) {
  profile_ = profile;
  configured_ = profile.valid;
  reset();
}

void SceneMonitor::reset() {
  prev_area_ = -1.0f;
  grey_ema_ = -1.0f;
  lost_frames_ = 0;
  shift_frames_ = 0;
  healthy_frames_ = 0;
  tripped_ = ResetReason::None;
}

void SceneMonitor::recover() {
  tripped_ = ResetReason::None;
  lost_frames_ = 0;
  shift_frames_ = 0;
  healthy_frames_ = 0;
  prev_area_ = -1.0f;
  // Deliberately keep grey_ema_: the new lighting level is the baseline now.
}

ResetReason SceneMonitor::update(const Silhouette& sil) {
  if (!configured_) return ResetReason::None;

  // Lighting is judged against a slow EMA, so a gradual dusk does not trip it but
  // a lamp switching on does.
  const float shift_limit =
      std::max(kLightingSigmas * profile_.noise_sigma, kLightingFloorGreyLevels);
  bool lighting_bad = false;
  if (grey_ema_ < 0.0f) {
    grey_ema_ = sil.mean_grey;
  } else {
    if (std::fabs(sil.mean_grey - grey_ema_) > shift_limit) {
      lighting_bad = true;
    }
    grey_ema_ += kGreyEmaAlpha * (sil.mean_grey - grey_ema_);
  }

  const bool subject_missing =
      !sil.found || sil.area_px < kSubjectLostAreaFraction * profile_.resting_area_px;

  bool area_jumped = false;
  if (prev_area_ >= 0.0f && profile_.resting_area_px > 0.0f) {
    const float jump = std::fabs(sil.area_px - prev_area_);
    area_jumped = jump > kAreaJumpFraction * profile_.resting_area_px;
  }
  prev_area_ = sil.area_px;

  lost_frames_ = subject_missing ? lost_frames_ + 1 : 0;
  shift_frames_ = lighting_bad ? shift_frames_ + 1 : 0;

  if (tripped_ != ResetReason::None) {
    // Already tripped: count how long the scene has looked sane again.
    const bool healthy = !subject_missing && !lighting_bad && !area_jumped;
    healthy_frames_ = healthy ? healthy_frames_ + 1 : 0;
    return ResetReason::None;
  }

  // Order matters, and it is about diagnosis rather than detection. A subject
  // walking out of frame also makes the area collapse, so the area test would
  // otherwise win the race and log "area-jump" for what is plainly "subject
  // lost". Naming it correctly is the whole point of logging a reason, so an
  // abrupt collapse to nothing is attributed to the subject leaving — which also
  // trips on the first frame instead of waiting out the lost-frame counter.
  if (subject_missing && area_jumped) {
    tripped_ = ResetReason::SubjectLost;
  } else if (lost_frames_ >= kLostFramesToTrip) {
    tripped_ = ResetReason::SubjectLost;  // faded out gradually
  } else if (shift_frames_ >= kShiftFramesToTrip) {
    tripped_ = ResetReason::LightingShift;
  } else if (area_jumped) {
    tripped_ = ResetReason::AreaJump;  // subject still present, scene changed
  }

  if (tripped_ != ResetReason::None) healthy_frames_ = 0;
  return tripped_;
}

}  // namespace jd
