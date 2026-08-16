#pragma once

#include <opencv2/core.hpp>
#include <opencv2/video.hpp>

namespace jd {

// What one frame's foreground looks like. Everything downstream — calibration,
// robustness, and the phase 3 detectors — works from this and nothing else.
struct Silhouette {
  bool found = false;
  cv::Rect bbox;             // of the largest foreground blob
  float area_px = 0.0f;      // area of that blob
  float mask_area_px = 0.0f; // total foreground across the whole frame
  float centroid_x = 0.0f;
  float centroid_y = 0.0f;   // image row; grows downward
  float mean_grey = 0.0f;    // whole-frame mean luminance, for lighting shifts
};

// Greyscale -> MOG2 background subtraction -> morphological open -> largest blob.
// All scratch buffers are members so a steady-state frame costs no allocation.
class SilhouetteExtractor {
 public:
  SilhouetteExtractor();

  void reset();

  // `learning_rate` follows the OpenCV convention: -1 lets MOG2 choose, 0 freezes
  // the model, 1 replaces it outright.
  Silhouette process(const cv::Mat& frame, double learning_rate = -1.0);

  const cv::Mat& mask() const { return mask_; }
  const cv::Mat& grey() const { return grey_; }

 private:
  cv::Ptr<cv::BackgroundSubtractorMOG2> bg_;
  cv::Mat grey_;
  cv::Mat mask_;
  cv::Mat kernel_;
};

}  // namespace jd
