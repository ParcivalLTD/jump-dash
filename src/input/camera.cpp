#include "input/camera.h"

#include <cmath>

namespace jd {
namespace {

// OpenCV's convention on most Windows drivers: 0.75 = auto, 0.25 = manual.
constexpr double kAutoExposureManual = 0.25;

int default_backend() {
#ifdef _WIN32
  return cv::CAP_MSMF;
#else
  return cv::CAP_ANY;
#endif
}

bool nearly(double a, double b, double tol) { return std::fabs(a - b) <= tol; }

}  // namespace

const char* camera_backend_name(int backend) {
  switch (backend) {
    case cv::CAP_MSMF: return "msmf";
    case cv::CAP_DSHOW: return "dshow";
    case cv::CAP_V4L2: return "v4l2";
    case cv::CAP_AVFOUNDATION: return "avfoundation";
    case cv::CAP_ANY: return "any";
    default: return "other";
  }
}

int camera_backend_from_string(const std::string& name) {
  if (name == "msmf") return cv::CAP_MSMF;
  if (name == "dshow") return cv::CAP_DSHOW;
  if (name == "v4l2") return cv::CAP_V4L2;
  if (name == "avfoundation") return cv::CAP_AVFOUNDATION;
  if (name == "any") return cv::CAP_ANY;
  return -1;
}

bool Camera::open(const CameraConfig& config, CameraOpenReport* report,
                  std::string* error) {
  config_ = config;
  if (config_.backend == 0) config_.backend = default_backend();

  report_ = CameraOpenReport{};
  report_.backend_name = camera_backend_name(config_.backend);

  const TimePoint t0 = now();
  if (!cap_.open(config_.index, config_.backend)) {
    if (error) {
      *error = "cannot open camera index " + std::to_string(config_.index) + " via " +
               report_.backend_name;
    }
    return false;
  }
  report_.open_ms = std::chrono::duration<double, std::milli>(now() - t0).count();

  // FOURCC must be set before the frame size or MSMF silently ignores it.
  if (config_.mjpg) {
    cap_.set(cv::CAP_PROP_FOURCC, cv::VideoWriter::fourcc('M', 'J', 'P', 'G'));
  }
  cap_.set(cv::CAP_PROP_FRAME_WIDTH, config_.width);
  cap_.set(cv::CAP_PROP_FRAME_HEIGHT, config_.height);
  cap_.set(cv::CAP_PROP_FPS, config_.fps);
  // A queued frame is pure added latency: by the time we see it, it is already old.
  cap_.set(cv::CAP_PROP_BUFFERSIZE, 1);

  if (config_.fix_exposure) {
    // Drivers commonly return success here and then ignore the value, so every
    // one of these is verified by reading it back below.
    cap_.set(cv::CAP_PROP_AUTO_EXPOSURE, kAutoExposureManual);
    cap_.set(cv::CAP_PROP_EXPOSURE, config_.exposure);
    cap_.set(cv::CAP_PROP_AUTO_WB, 0);
  }

  // Let the pipeline settle before believing anything it reports.
  cv::Mat warm;
  for (int i = 0; i < 5; ++i) cap_.read(warm);

  report_.opened = true;
  report_.actual_width = static_cast<int>(cap_.get(cv::CAP_PROP_FRAME_WIDTH));
  report_.actual_height = static_cast<int>(cap_.get(cv::CAP_PROP_FRAME_HEIGHT));
  report_.reported_fps = cap_.get(cv::CAP_PROP_FPS);
  report_.buffersize = cap_.get(cv::CAP_PROP_BUFFERSIZE);

  const double fourcc = cap_.get(cv::CAP_PROP_FOURCC);
  report_.mjpg_applied =
      nearly(fourcc, cv::VideoWriter::fourcc('M', 'J', 'P', 'G'), 0.5);

  if (config_.fix_exposure) {
    report_.auto_exposure_disabled =
        nearly(cap_.get(cv::CAP_PROP_AUTO_EXPOSURE), kAutoExposureManual, 0.01);
    report_.exposure_applied = nearly(cap_.get(cv::CAP_PROP_EXPOSURE), config_.exposure, 0.51);
    const double wb = cap_.get(cv::CAP_PROP_AUTO_WB);
    report_.auto_wb_disabled = nearly(wb, 0.0, 0.01);
  }

  intervals_ms_.clear();
  intervals_ms_.reserve(1 << 14);
  frames_ = read_failures_ = stalls_ = 0;
  have_prev_ = false;

  if (report) *report = report_;
  return true;
}

void Camera::close() {
  if (cap_.isOpened()) cap_.release();
}

bool Camera::read(cv::Mat* frame, TimePoint* t_captured) {
  const TimePoint t_before = now();
  const bool ok = cap_.read(*frame);
  // Stamp the instant the frame is in our hands. Everything before this is the
  // sensor and the driver, and no software timestamp on this side can see it.
  const TimePoint t_after = now();

  last_read_ms_ = std::chrono::duration<double, std::milli>(t_after - t_before).count();
  last_read_stalled_ = last_read_ms_ > config_.stall_threshold_ms;
  if (last_read_stalled_) ++stalls_;

  if (!ok || frame->empty()) {
    ++read_failures_;
    return false;
  }

  if (t_captured) *t_captured = t_after;
  if (frames_ == 0) first_frame_ = t_after;
  if (have_prev_ && intervals_ms_.size() < intervals_ms_.capacity()) {
    intervals_ms_.push_back(
        std::chrono::duration<double, std::milli>(t_after - prev_frame_).count());
  }
  prev_frame_ = t_after;
  have_prev_ = true;
  ++frames_;
  return true;
}

CameraStats Camera::stats() const {
  CameraStats s;
  s.frames = frames_;
  s.read_failures = read_failures_;
  s.stalls = stalls_;
  s.interval_ms = summarize(intervals_ms_);
  if (frames_ > 1) {
    const double span =
        std::chrono::duration<double>(prev_frame_ - first_frame_).count();
    if (span > 0.0) s.achieved_fps = static_cast<double>(frames_ - 1) / span;
  }
  return s;
}

}  // namespace jd
