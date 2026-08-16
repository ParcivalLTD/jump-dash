#include "input/calibration.h"

#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cmath>

namespace jd {
namespace {

constexpr double kHoldSeconds = 3.0;          // the spec's three seconds
constexpr int kQuietFramesNeeded = 30;        // ~1 s of empty, still scene
constexpr int kSubjectFramesNeeded = 8;
constexpr float kEmptyMaskFraction = 0.02f;   // <2% foreground counts as empty
constexpr float kSubjectMaskFraction = 0.04f; // >4% counts as somebody present
constexpr double kMaxHeightDriftFraction = 0.15;  // 15% of body height
constexpr double kBackgroundLearnTimeout = 30.0;
constexpr double kSubjectWaitTimeout = 60.0;

double seconds_between(TimePoint a, TimePoint b) {
  return std::chrono::duration<double>(b - a).count();
}

}  // namespace

const char* to_string(CalibrationStage stage) {
  switch (stage) {
    case CalibrationStage::LearningBackground: return "learning-background";
    case CalibrationStage::WaitingForSubject: return "waiting-for-subject";
    case CalibrationStage::Measuring: return "measuring";
    case CalibrationStage::Done: return "done";
    case CalibrationStage::Failed: return "failed";
  }
  return "?";
}

void Calibrator::begin() {
  stage_ = CalibrationStage::LearningBackground;
  profile_ = CalibrationProfile{};
  note_ = "step out of frame and keep the scene still";
  stage_started_ = now();
  quiet_frames_ = 0;
  subject_frames_ = 0;
  frames_ = 0;
  noise_frames_ = 0;
  sum_.release();
  sum_sq_.release();
}

double Calibrator::hold_remaining_s(TimePoint t) const {
  if (stage_ != CalibrationStage::Measuring) return kHoldSeconds;
  return std::max(0.0, kHoldSeconds - seconds_between(measure_started_, t));
}

void Calibrator::restart_measuring(const std::string& why, TimePoint t) {
  note_ = why;
  measure_started_ = t;
  sum_floor_ = sum_top_ = sum_height_ = sum_centroid_ = sum_area_ = 0.0;
  min_height_ = max_height_ = 0.0;
  min_centroid_ = max_centroid_ = 0.0;
  frames_ = 0;
  noise_frames_ = 0;
  sum_.release();
  sum_sq_.release();
}

CalibrationStage Calibrator::update(const Silhouette& sil, const cv::Mat& grey,
                                    TimePoint t) {
  const float total_px =
      grey.empty() ? 1.0f : static_cast<float>(grey.rows) * static_cast<float>(grey.cols);
  const float mask_fraction = sil.mask_area_px / total_px;

  switch (stage_) {
    case CalibrationStage::LearningBackground: {
      // MOG2 needs to see the empty scene long enough to call it background.
      if (mask_fraction < kEmptyMaskFraction) {
        ++quiet_frames_;
      } else {
        quiet_frames_ = 0;
      }
      if (quiet_frames_ >= kQuietFramesNeeded) {
        stage_ = CalibrationStage::WaitingForSubject;
        stage_started_ = t;
        note_ = "background learned - step into frame and stand still";
      } else if (seconds_between(stage_started_, t) > kBackgroundLearnTimeout) {
        stage_ = CalibrationStage::Failed;
        note_ = "scene never settled: something in view keeps moving";
      }
      break;
    }

    case CalibrationStage::WaitingForSubject: {
      if (sil.found && mask_fraction > kSubjectMaskFraction) {
        ++subject_frames_;
      } else {
        subject_frames_ = 0;
      }
      if (subject_frames_ >= kSubjectFramesNeeded) {
        stage_ = CalibrationStage::Measuring;
        restart_measuring("hold still", t);
      } else if (seconds_between(stage_started_, t) > kSubjectWaitTimeout) {
        stage_ = CalibrationStage::Failed;
        note_ = "nobody stepped into frame";
      }
      break;
    }

    case CalibrationStage::Measuring: {
      if (!sil.found || mask_fraction < kSubjectMaskFraction) {
        restart_measuring("subject left frame during calibration - restarting hold", t);
        break;
      }

      const double height = sil.bbox.height;
      const double floor_y = sil.bbox.y + sil.bbox.height;

      if (frames_ == 0) {
        min_height_ = max_height_ = height;
        min_centroid_ = max_centroid_ = sil.centroid_y;
      } else {
        min_height_ = std::min(min_height_, height);
        max_height_ = std::max(max_height_, height);
        min_centroid_ = std::min<double>(min_centroid_, sil.centroid_y);
        max_centroid_ = std::max<double>(max_centroid_, sil.centroid_y);
      }

      // Reject the window if the subject was not actually still. Judging drift
      // against the running mean height keeps the test scale-invariant.
      if (frames_ > 5) {
        const double mean_height = sum_height_ / frames_;
        if (mean_height > 1.0 &&
            (max_height_ - min_height_) / mean_height > kMaxHeightDriftFraction) {
          restart_measuring("too much movement - stand still and hold", t);
          break;
        }
      }

      sum_floor_ += floor_y;
      sum_top_ += sil.bbox.y;
      sum_height_ += height;
      sum_centroid_ += sil.centroid_y;
      sum_area_ += sil.area_px;
      ++frames_;

      // Per-pixel temporal noise, accumulated over the same window.
      if (!grey.empty()) {
        cv::Mat f;
        grey.convertTo(f, CV_32F);
        if (sum_.empty()) {
          sum_ = cv::Mat::zeros(f.size(), CV_32F);
          sum_sq_ = cv::Mat::zeros(f.size(), CV_32F);
        }
        if (f.size() == sum_.size()) {
          sum_ += f;
          cv::accumulateSquare(f, sum_sq_);
          ++noise_frames_;
        }
      }

      if (seconds_between(measure_started_, t) >= kHoldSeconds) {
        if (frames_ < 10) {
          restart_measuring("not enough usable frames - holding again", t);
        } else {
          finish(t);
        }
      }
      break;
    }

    case CalibrationStage::Done:
    case CalibrationStage::Failed:
      break;
  }
  return stage_;
}

void Calibrator::finish(TimePoint) {
  const double n = static_cast<double>(frames_);
  profile_.floor_y_px = static_cast<float>(sum_floor_ / n);
  profile_.body_top_y_px = static_cast<float>(sum_top_ / n);
  profile_.body_height_px = static_cast<float>(sum_height_ / n);
  profile_.resting_centroid_y_px = static_cast<float>(sum_centroid_ / n);
  profile_.resting_area_px = static_cast<float>(sum_area_ / n);
  profile_.centroid_jitter_px = static_cast<float>(max_centroid_ - min_centroid_);
  profile_.frames_used = frames_;

  // Mean per-pixel temporal standard deviation. Averaged over the whole frame,
  // which is dominated by background, so it characterises sensor noise rather
  // than the subject.
  if (noise_frames_ > 2 && !sum_.empty()) {
    cv::Mat mean = sum_ / noise_frames_;
    cv::Mat mean_sq = sum_sq_ / noise_frames_;
    cv::Mat var = mean_sq - mean.mul(mean);
    cv::max(var, 0.0, var);
    cv::Mat sd;
    cv::sqrt(var, sd);
    profile_.noise_sigma = static_cast<float>(cv::mean(sd)[0]);
  }

  profile_.valid = profile_.body_height_px > 1.0f;
  stage_ = profile_.valid ? CalibrationStage::Done : CalibrationStage::Failed;
  note_ = profile_.valid ? "calibrated" : "body height came out degenerate";
}

}  // namespace jd
