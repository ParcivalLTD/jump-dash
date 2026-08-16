#pragma once

#include <opencv2/core.hpp>
#include <opencv2/videoio.hpp>

#include <cstdint>
#include <string>
#include <vector>

#include "telemetry/clock.h"
#include "telemetry/stats.h"

namespace jd {

struct CameraConfig {
  int index = 0;
  // MSMF measured faster than DSHOW on the reference machine (28 vs 23 fps) and
  // is the only one of the two that honours CAP_PROP_BUFFERSIZE. Override with
  // --camera-backend when a different machine measures differently.
  int backend = 0;  // 0 = pick the platform default chosen in camera.cpp
  int width = 320;
  int height = 240;
  double fps = 30.0;
  bool mjpg = true;
  bool fix_exposure = true;
  double exposure = -7.0;  // driver units; low to cut motion blur
  // read() blocking longer than this means the device has stopped delivering.
  double stall_threshold_ms = 250.0;
};

// What actually happened when the device was configured, as opposed to what was
// asked for. Every field here is read back from the driver, never assumed.
struct CameraOpenReport {
  bool opened = false;
  std::string backend_name;
  int actual_width = 0;
  int actual_height = 0;
  double reported_fps = 0.0;
  double buffersize = -1.0;  // -1 means the backend does not support the property
  bool mjpg_applied = false;
  // Verified by reading the property back, because drivers routinely return
  // success from set() and then ignore the value.
  bool auto_exposure_disabled = false;
  bool exposure_applied = false;
  bool auto_wb_disabled = false;
  double open_ms = 0.0;
};

struct CameraStats {
  uint64_t frames = 0;
  uint64_t read_failures = 0;
  uint64_t stalls = 0;
  double achieved_fps = 0.0;
  Summary interval_ms;  // measured frame-to-frame interval, not the requested rate
};

// Owns the VideoCapture. Every frame is timestamped the instant read() returns;
// that timestamp is the signal origin for anything derived from the frame.
class Camera {
 public:
  bool open(const CameraConfig& config, CameraOpenReport* report, std::string* error);
  void close();
  bool is_open() const { return cap_.isOpened(); }

  // Blocks until the driver produces a frame. Returns false on read failure.
  // `t_captured` is stamped immediately after read() returns.
  bool read(cv::Mat* frame, TimePoint* t_captured);

  // True when the last read blocked longer than the stall threshold.
  bool last_read_stalled() const { return last_read_stalled_; }
  double last_read_ms() const { return last_read_ms_; }

  CameraStats stats() const;
  const CameraOpenReport& report() const { return report_; }

 private:
  cv::VideoCapture cap_;
  CameraConfig config_;
  CameraOpenReport report_;

  std::vector<double> intervals_ms_;
  TimePoint first_frame_{};
  TimePoint prev_frame_{};
  bool have_prev_ = false;
  uint64_t frames_ = 0;
  uint64_t read_failures_ = 0;
  uint64_t stalls_ = 0;
  bool last_read_stalled_ = false;
  double last_read_ms_ = 0.0;
};

const char* camera_backend_name(int backend);
int camera_backend_from_string(const std::string& name);

}  // namespace jd
