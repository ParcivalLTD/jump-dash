#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "game/config.h"
#include "game/level.h"
#include "game/renderer.h"
#include "game/sim.h"
#include "input/input_pipeline.h"
#include "telemetry/telemetry.h"

namespace jd {

struct Options {
  std::string level_path = "levels/test01.json";
  std::string telemetry_path = "latency.csv";
  std::string renderer_driver;  // empty = let SDL choose
  bool vsync = true;
  // Fires jump signals at a fixed rate instead of (as well as) the keyboard, so
  // the pipeline can be measured without a human in the loop.
  double synthetic_hz = 0.0;
  double exit_after_s = 0.0;  // 0 = run until quit
  bool help = false;

  bool use_camera = false;
  CameraConfig camera;
};

// Returns false on a bad argument, with a reason in `error`.
bool parse_args(int argc, char** argv, Options* out, std::string* error);
void print_usage();

class App {
 public:
  bool init(const Options& options, std::string* error);
  int run();
  void shutdown();

 private:
  // A jump signal that has been published but not yet consumed by a sim tick.
  struct PendingJump {
    bool occupied = false;
    EventHandle handle;
  };

  void poll_input();
  void pump_synthetic(TimePoint frame_start);
  void accept_camera_signals();
  void adopt_pending(EventHandle handle);
  void publish_jump(InputSource source, TimePoint t_origin, TimePoint t_decision,
                    int32_t sdl_queue_age_us);
  void step_sim(TimePoint frame_start);
  void present_and_stamp();
  void print_frame_stats() const;
  HudStatus hud_status() const;

  Options options_;
  Level level_;
  Sim sim_;
  Renderer renderer_;
  std::unique_ptr<TelemetryBuffer> telemetry_;
  std::unique_ptr<InputPipeline> pipeline_;

  PendingJump pending_;
  // Events consumed this frame, awaiting their present timestamp. Bounded by the
  // number of sim steps a single frame can run.
  EventHandle awaiting_present_[kMaxStepsPerFrame + 1];
  int awaiting_count_ = 0;

  bool running_ = false;
  double accumulator_ = 0.0;
  int flash_frames_left_ = 0;
  uint64_t frame_index_ = 0;
  uint64_t coalesced_signals_ = 0;
  uint64_t paused_frames_ = 0;
  InputState last_logged_state_ = InputState::Starting;
  TimePoint prev_frame_start_{};
  TimePoint start_time_{};
  TimePoint next_synthetic_{};

  // Frame intervals in milliseconds, recorded without allocating in the loop.
  std::unique_ptr<double[]> frame_ms_;
  size_t frame_ms_count_ = 0;
  size_t frame_ms_capacity_ = 0;
};

}  // namespace jd
