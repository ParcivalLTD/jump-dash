#include "input/silhouette.h"

#include <opencv2/imgproc.hpp>

#include <vector>

namespace jd {
namespace {
// Shadow detection is off: it costs time and, worse, it inflates the foreground
// area with a region whose size depends on the light, which is exactly the signal
// the robustness monitor watches.
constexpr int kHistory = 300;
constexpr double kVarThreshold = 16.0;
}  // namespace

SilhouetteExtractor::SilhouetteExtractor() {
  bg_ = cv::createBackgroundSubtractorMOG2(kHistory, kVarThreshold, false);
  kernel_ = cv::getStructuringElement(cv::MORPH_RECT, {3, 3});
}

void SilhouetteExtractor::reset() {
  bg_ = cv::createBackgroundSubtractorMOG2(kHistory, kVarThreshold, false);
}

Silhouette SilhouetteExtractor::process(const cv::Mat& frame, double learning_rate) {
  Silhouette out;
  if (frame.empty()) return out;

  if (frame.channels() == 1) {
    grey_ = frame;
  } else {
    cv::cvtColor(frame, grey_, cv::COLOR_BGR2GRAY);
  }
  out.mean_grey = static_cast<float>(cv::mean(grey_)[0]);

  bg_->apply(grey_, mask_, learning_rate);
  cv::morphologyEx(mask_, mask_, cv::MORPH_OPEN, kernel_);
  out.mask_area_px = static_cast<float>(cv::countNonZero(mask_));

  std::vector<std::vector<cv::Point>> contours;
  cv::findContours(mask_, contours, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);
  if (contours.empty()) return out;

  size_t best = 0;
  double best_area = 0.0;
  for (size_t i = 0; i < contours.size(); ++i) {
    const double a = cv::contourArea(contours[i]);
    if (a > best_area) {
      best_area = a;
      best = i;
    }
  }
  if (best_area <= 0.0) return out;

  out.found = true;
  out.area_px = static_cast<float>(best_area);
  out.bbox = cv::boundingRect(contours[best]);

  const cv::Moments m = cv::moments(contours[best]);
  if (m.m00 > 0.0) {
    out.centroid_x = static_cast<float>(m.m10 / m.m00);
    out.centroid_y = static_cast<float>(m.m01 / m.m00);
  } else {
    out.centroid_x = static_cast<float>(out.bbox.x + out.bbox.width * 0.5);
    out.centroid_y = static_cast<float>(out.bbox.y + out.bbox.height * 0.5);
  }
  return out;
}

}  // namespace jd
