#include "input/input_pipeline.h"

#include <cstdio>

namespace jd {
namespace {

// After calibration the background model must keep up with slow lighting drift
// without absorbing a player who is standing still between jumps. At 30 fps this
// is a half-life of roughly 20 s; a player who stands still longer than that will
// fade into the background and trip SubjectLost, which is the honest failure and
// is logged. Phase 3 revisits this once the detectors define their own needs.
constexpr double kSlowLearningRate = 0.001;

constexpr int kStallFramesToPause = 3;
constexpr double kReopenCooldownSeconds = 5.0;
constexpr double kStatsLogPeriodSeconds = 10.0;

double seconds_between(TimePoint a, TimePoint b) {
  return std::chrono::duration<double>(b - a).count();
}

}  // namespace

const char* to_string(InputState state) {
  switch (state) {
    case InputState::Starting: return "starting";
    case InputState::LearningBackground: return "learning-background";
    case InputState::WaitingForSubject: return "waiting-for-subject";
    case InputState::Calibrating: return "calibrating";
    case InputState::Ready: return "ready";
    case InputState::Paused: return "paused";
    case InputState::Failed: return "failed";
  }
  return "?";
}

InputPipeline::~InputPipeline() { stop(); }

bool InputPipeline::start(const CameraConfig& config, TelemetryBuffer* telemetry,
                          JumpDetector* detector, std::string* error) {
  config_ = config;
  telemetry_ = telemetry;
  detector_ = detector;

  // Open on the caller's thread so a missing or busy camera is a startup error,
  // not a mystery that only shows up in the log ten seconds later.
  if (!camera_.open(config_, &open_report_, error)) return false;

  std::printf("[camera] %s index %d: %dx%d, device reports %.1f fps, buffersize %.0f\n",
              open_report_.backend_name.c_str(), config_.index, open_report_.actual_width,
              open_report_.actual_height, open_report_.reported_fps,
              open_report_.buffersize);
  std::printf("[camera] mjpg %s | auto-exposure %s | fixed exposure %s | auto-wb %s\n",
              open_report_.mjpg_applied ? "applied" : "NOT applied",
              open_report_.auto_exposure_disabled ? "disabled" : "NOT disabled (driver ignored it)",
              open_report_.exposure_applied ? "applied" : "NOT applied (driver ignored it)",
              open_report_.auto_wb_disabled ? "disabled" : "NOT disabled (unsupported)");
  if (!open_report_.auto_exposure_disabled || !open_report_.exposure_applied) {
    std::printf(
        "[camera] WARNING: this device ignores manual exposure. Expect more motion\n"
        "         blur and a less stable frame interval than the spec assumes.\n");
  }
  std::printf("[camera] detector: %s\n", detector_ ? detector_->name() : "none (phase 2)");

  stop_.store(false, std::memory_order_relaxed);
  state_.store(InputState::LearningBackground, std::memory_order_release);
  thread_ = std::thread(&InputPipeline::run, this);
  return true;
}

void InputPipeline::stop() {
  stop_.store(true, std::memory_order_relaxed);
  if (thread_.joinable()) thread_.join();
  camera_.close();
}

bool InputPipeline::try_reopen() {
  camera_.close();
  std::string error;
  CameraOpenReport report;
  if (!camera_.open(config_, &report, &error)) {
    std::printf("[camera] reopen failed: %s\n", error.c_str());
    std::fflush(stdout);
    return false;
  }
  open_report_ = report;
  std::printf("[camera] reopened successfully\n");
  std::fflush(stdout);
  return true;
}

void InputPipeline::publish(const JumpEvent& event) {
  JumpSignal signal;
  signal.t_frame_captured_ns = to_ns(event.t_frame_captured);
  signal.t_decision_ns = to_ns(event.t_decision);
  signal.confidence = event.confidence;

  if (telemetry_) {
    // The camera thread claims the slot and fills the origin/decision stages; the
    // game thread stamps consumed/present. Disjoint fields, one writer each.
    const EventHandle handle = telemetry_->begin_event(
        InputSource::Camera, signal.t_frame_captured_ns, signal.t_decision_ns,
        vsync_.load(std::memory_order_relaxed));
    signal.telemetry_seq = handle.seq;
  }
  mailbox_.publish(signal);
}

void InputPipeline::run() {
  calibrator_.begin();
  cv::Mat frame;
  TimePoint t_captured{};
  int consecutive_stalls = 0;
  TimePoint last_reopen = now();
  TimePoint last_stats_log = now();
  bool calibrated = false;

  std::printf("[camera] calibration: %s\n", calibrator_.note().c_str());
  std::fflush(stdout);

  while (!stop_.load(std::memory_order_relaxed)) {
    if (!camera_.read(&frame, &t_captured)) {
      ++consecutive_stalls;
      if (consecutive_stalls >= kStallFramesToPause &&
          state_.load(std::memory_order_relaxed) != InputState::Paused) {
        state_.store(InputState::Paused, std::memory_order_release);
        last_reset_.store(ResetReason::CameraStall, std::memory_order_relaxed);
        resets_.fetch_add(1, std::memory_order_relaxed);
        if (detector_) detector_->reset();
        std::printf("[camera] RESET reason=%s (%d consecutive failed reads)\n",
                    to_string(ResetReason::CameraStall), consecutive_stalls);
        std::fflush(stdout);
      }
      if (seconds_between(last_reopen, now()) > kReopenCooldownSeconds) {
        last_reopen = now();
        try_reopen();
      }
      continue;
    }

    if (consecutive_stalls > 0 &&
        last_reset_.load(std::memory_order_relaxed) == ResetReason::CameraStall) {
      std::printf("[camera] frames flowing again after %d failed reads\n",
                  consecutive_stalls);
      std::fflush(stdout);
      // Re-derive the scene from scratch: the model is stale after a gap.
      extractor_.reset();
      calibrator_.begin();
      calibrated = false;
      monitor_.reset();
    }
    consecutive_stalls = 0;

    const double learning_rate =
        (calibrator_.stage() == CalibrationStage::LearningBackground) ? -1.0
                                                                     : kSlowLearningRate;
    const Silhouette sil = extractor_.process(frame, learning_rate);

    if (!calibrated) {
      const CalibrationStage before = calibrator_.stage();
      const CalibrationStage stage =
          calibrator_.update(sil, extractor_.grey(), t_captured);
      if (stage != before) {
        std::printf("[camera] calibration -> %s: %s\n", to_string(stage),
                    calibrator_.note().c_str());
        std::fflush(stdout);
      }
      switch (stage) {
        case CalibrationStage::LearningBackground:
          state_.store(InputState::LearningBackground, std::memory_order_release);
          break;
        case CalibrationStage::WaitingForSubject:
          state_.store(InputState::WaitingForSubject, std::memory_order_release);
          break;
        case CalibrationStage::Measuring:
          state_.store(InputState::Calibrating, std::memory_order_release);
          break;
        case CalibrationStage::Failed:
          state_.store(InputState::Failed, std::memory_order_release);
          break;
        case CalibrationStage::Done: {
          profile_ = calibrator_.profile();
          monitor_.configure(profile_);
          if (detector_) detector_->reset();
          calibrated = true;
          state_.store(InputState::Ready, std::memory_order_release);
          std::printf(
              "[camera] calibrated: body height %.1f px, floor row %.1f, resting "
              "centroid %.1f, resting area %.0f px, sensor noise %.2f grey levels, "
              "centroid jitter %.1f px over %d frames\n",
              profile_.body_height_px, profile_.floor_y_px,
              profile_.resting_centroid_y_px, profile_.resting_area_px,
              profile_.noise_sigma, profile_.centroid_jitter_px, profile_.frames_used);
          std::printf(
              "[camera] thresholds scale with body height: 1%% = %.2f px, 10%% = %.1f px\n",
              profile_.fraction_of_body(0.01f), profile_.fraction_of_body(0.10f));
          std::fflush(stdout);
          break;
        }
      }
      continue;
    }

    // --- calibrated: watch for the conditions that make output meaningless ---
    const ResetReason reason = monitor_.update(sil);
    if (reason != ResetReason::None) {
      if (detector_) detector_->reset();
      resets_.fetch_add(1, std::memory_order_relaxed);
      last_reset_.store(reason, std::memory_order_relaxed);
      state_.store(InputState::Paused, std::memory_order_release);
      std::printf("[camera] RESET reason=%s (area %.0f px vs resting %.0f, grey %.1f)\n",
                  to_string(reason), sil.area_px, profile_.resting_area_px,
                  sil.mean_grey);
      std::fflush(stdout);
    } else if (monitor_.tripped() && monitor_.looks_recovered()) {
      monitor_.recover();
      if (detector_) detector_->reset();
      state_.store(InputState::Ready, std::memory_order_release);
      std::printf("[camera] scene recovered, resuming\n");
      std::fflush(stdout);
    }

    if (detector_ && state_.load(std::memory_order_relaxed) == InputState::Ready) {
      if (auto event = detector_->update(frame, t_captured)) {
        publish(*event);
      }
    }

    if (seconds_between(last_stats_log, now()) > kStatsLogPeriodSeconds) {
      last_stats_log = now();
      const CameraStats s = camera_.stats();
      std::printf(
          "[camera] achieved %.1f fps | interval p50 %.1f p95 %.1f p99 %.1f max %.1f "
          "sd %.2f ms | %llu frames, %llu read failures, %llu stalls\n",
          s.achieved_fps, s.interval_ms.p50, s.interval_ms.p95, s.interval_ms.p99,
          s.interval_ms.max, s.interval_ms.stddev,
          static_cast<unsigned long long>(s.frames),
          static_cast<unsigned long long>(s.read_failures),
          static_cast<unsigned long long>(s.stalls));
      std::fflush(stdout);
    }
  }
}

void InputPipeline::print_summary() const {
  const CameraStats s = camera_.stats();
  std::printf("\n=== camera ===\n");
  std::printf("%s %dx%d, device reported %.1f fps\n", open_report_.backend_name.c_str(),
              open_report_.actual_width, open_report_.actual_height,
              open_report_.reported_fps);
  std::printf("achieved %.2f fps over %llu frames (%llu read failures, %llu stalls)\n",
              s.achieved_fps, static_cast<unsigned long long>(s.frames),
              static_cast<unsigned long long>(s.read_failures),
              static_cast<unsigned long long>(s.stalls));
  std::printf("frame interval ms: mean %.2f p50 %.2f p95 %.2f p99 %.2f max %.2f sd %.2f\n",
              s.interval_ms.mean, s.interval_ms.p50, s.interval_ms.p95, s.interval_ms.p99,
              s.interval_ms.max, s.interval_ms.stddev);
  if (profile_.valid) {
    std::printf("calibration: body %.1f px, floor row %.1f, noise %.2f grey levels\n",
                profile_.body_height_px, profile_.floor_y_px, profile_.noise_sigma);
  } else {
    std::printf("calibration: never completed\n");
  }
  std::printf("detector resets: %llu (last reason: %s)\n",
              static_cast<unsigned long long>(resets_.load(std::memory_order_relaxed)),
              to_string(last_reset_.load(std::memory_order_relaxed)));
}

}  // namespace jd
