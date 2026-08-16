#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>

#include "input/calibration.h"
#include "input/camera.h"
#include "input/jump_detector.h"
#include "input/mailbox.h"
#include "input/scene_monitor.h"
#include "input/silhouette.h"
#include "telemetry/telemetry.h"

namespace jd {

// What the game thread is allowed to know about the camera side, in one word.
enum class InputState : uint8_t {
  Starting = 0,
  LearningBackground,
  WaitingForSubject,
  Calibrating,
  Ready,
  Paused,  // a reset tripped; see last_reset_reason()
  Failed,
};

const char* to_string(InputState state);

// The mailbox payload. Trivially copyable by construction: it carries only
// timestamps in nanoseconds and the telemetry slot the camera thread claimed, so
// the game thread can stamp the later stages of the same event.
struct JumpSignal {
  int64_t t_frame_captured_ns = 0;
  int64_t t_decision_ns = 0;
  float confidence = 0.0f;
  uint64_t telemetry_seq = 0;
};

// Owns the camera thread: capture, calibration, robustness, and the detector.
// The game thread only ever touches poll(), state(), and the atomic counters —
// it never takes a lock and never waits on this thread.
class InputPipeline {
 public:
  ~InputPipeline();

  // Opens the camera synchronously so failures surface before the game starts,
  // then spawns the thread. `detector` may be null (phase 2 ships no detectors);
  // the pipeline still calibrates and monitors.
  bool start(const CameraConfig& config, TelemetryBuffer* telemetry,
             JumpDetector* detector, std::string* error);
  void stop();

  // --- game thread ---
  bool poll(JumpSignal* out) { return mailbox_.consume(out); }
  InputState state() const { return state_.load(std::memory_order_acquire); }
  bool playable() const { return state() == InputState::Ready; }
  ResetReason last_reset_reason() const {
    return last_reset_.load(std::memory_order_relaxed);
  }
  uint64_t resets() const { return resets_.load(std::memory_order_relaxed); }
  uint64_t signals_published() const { return mailbox_.published(); }
  void set_vsync(bool on) { vsync_.store(on, std::memory_order_relaxed); }

  // --- valid only after stop() has joined the thread ---
  const CameraOpenReport& open_report() const { return open_report_; }
  const CalibrationProfile& profile() const { return profile_; }
  CameraStats camera_stats() const { return camera_.stats(); }
  void print_summary() const;

 private:
  void run();
  void publish(const JumpEvent& event);
  bool try_reopen();

  Camera camera_;
  CameraConfig config_;
  CameraOpenReport open_report_;
  CalibrationProfile profile_;

  SilhouetteExtractor extractor_;
  Calibrator calibrator_;
  SceneMonitor monitor_;
  JumpDetector* detector_ = nullptr;
  TelemetryBuffer* telemetry_ = nullptr;

  Mailbox<JumpSignal> mailbox_;
  std::thread thread_;
  std::atomic<bool> stop_{false};
  std::atomic<InputState> state_{InputState::Starting};
  std::atomic<ResetReason> last_reset_{ResetReason::None};
  std::atomic<uint64_t> resets_{0};
  std::atomic<bool> vsync_{true};
};

}  // namespace jd
