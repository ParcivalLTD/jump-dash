#include "game/app.h"

#include <SDL.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "game/config.h"

namespace jd {
namespace {

bool starts_with(const char* s, const char* prefix, const char** rest) {
  size_t n = std::strlen(prefix);
  if (std::strncmp(s, prefix, n) != 0) return false;
  *rest = s + n;
  return true;
}

double percentile(const std::vector<double>& sorted, double p) {
  if (sorted.empty()) return 0.0;
  size_t idx = static_cast<size_t>(p * static_cast<double>(sorted.size() - 1) + 0.5);
  return sorted[std::min(idx, sorted.size() - 1)];
}

}  // namespace

void print_usage() {
  std::printf(
      "jumpdash — phase 1 (keyboard input + latency instrumentation)\n"
      "\n"
      "  --level=PATH          level JSON to load (default levels/test01.json)\n"
      "  --telemetry=PATH      CSV written on exit (default latency.csv)\n"
      "  --novsync             create the renderer without vsync\n"
      "  --renderer=NAME       force an SDL render driver (e.g. direct3d11, opengl)\n"
      "  --synthetic-hz=F      fire jumps automatically at F Hz (no human needed)\n"
      "  --exit-after=SECONDS  quit automatically after this long\n"
      "  --help                this text\n"
      "\n"
      "camera (phase 2; no detectors ship yet, so no jumps are produced):\n"
      "  --camera              run the camera capture + calibration pipeline\n"
      "  --camera-index=N      device index (default 0)\n"
      "  --camera-backend=B    msmf, dshow, v4l2, avfoundation, any\n"
      "  --camera-size=WxH     capture resolution (default 320x240)\n"
      "  --camera-fps=F        requested fps; the achieved rate is what gets logged\n"
      "  --no-fix-exposure     leave auto-exposure and auto-white-balance alone\n"
      "\n"
      "keys: space = jump, R = restart, F2 = toggle vsync live, Esc = quit\n");
}

bool parse_args(int argc, char** argv, Options* out, std::string* error) {
  for (int i = 1; i < argc; ++i) {
    const char* arg = argv[i];
    const char* rest = nullptr;
    if (std::strcmp(arg, "--help") == 0 || std::strcmp(arg, "-h") == 0) {
      out->help = true;
    } else if (std::strcmp(arg, "--novsync") == 0) {
      out->vsync = false;
    } else if (starts_with(arg, "--level=", &rest)) {
      out->level_path = rest;
    } else if (starts_with(arg, "--telemetry=", &rest)) {
      out->telemetry_path = rest;
    } else if (starts_with(arg, "--renderer=", &rest)) {
      out->renderer_driver = rest;
    } else if (starts_with(arg, "--synthetic-hz=", &rest)) {
      out->synthetic_hz = std::atof(rest);
      if (out->synthetic_hz <= 0.0) {
        *error = "--synthetic-hz must be > 0";
        return false;
      }
    } else if (starts_with(arg, "--exit-after=", &rest)) {
      out->exit_after_s = std::atof(rest);
      if (out->exit_after_s <= 0.0) {
        *error = "--exit-after must be > 0";
        return false;
      }
    } else if (std::strcmp(arg, "--camera") == 0) {
      out->use_camera = true;
    } else if (std::strcmp(arg, "--no-fix-exposure") == 0) {
      out->camera.fix_exposure = false;
    } else if (starts_with(arg, "--camera-index=", &rest)) {
      out->use_camera = true;
      out->camera.index = std::atoi(rest);
    } else if (starts_with(arg, "--camera-backend=", &rest)) {
      out->use_camera = true;
      const int backend = camera_backend_from_string(rest);
      if (backend < 0) {
        *error = std::string("unknown camera backend: ") + rest;
        return false;
      }
      out->camera.backend = backend;
    } else if (starts_with(arg, "--camera-size=", &rest)) {
      out->use_camera = true;
      const char* sep = std::strchr(rest, 'x');
      const int w = std::atoi(rest);
      const int h = sep ? std::atoi(sep + 1) : 0;
      if (!sep || w <= 0 || h <= 0) {
        *error = std::string("--camera-size wants WxH, got: ") + rest;
        return false;
      }
      out->camera.width = w;
      out->camera.height = h;
    } else if (starts_with(arg, "--camera-fps=", &rest)) {
      out->use_camera = true;
      out->camera.fps = std::atof(rest);
      if (out->camera.fps <= 0.0) {
        *error = "--camera-fps must be > 0";
        return false;
      }
    } else {
      *error = std::string("unknown argument: ") + arg;
      return false;
    }
  }
  return true;
}

bool App::init(const Options& options, std::string* error) {
  options_ = options;

  if (!Level::load(options_.level_path, &level_, error)) return false;

  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0) {
    if (error) *error = std::string("SDL_Init: ") + SDL_GetError();
    return false;
  }
  if (!renderer_.init(options_.vsync, options_.renderer_driver.c_str(), error)) {
    return false;
  }

  telemetry_ = std::make_unique<TelemetryBuffer>(1u << 16);

  frame_ms_capacity_ = 1u << 20;
  frame_ms_ = std::make_unique<double[]>(frame_ms_capacity_);

  sim_.reset(&level_);

  std::printf("level      : %s (%zu obstacles, length %.1f units)\n", level_.name.c_str(),
              level_.obstacles.size(), level_.length);
  std::printf("renderer   : %s, display %d Hz, vsync %s\n", renderer_.driver().c_str(),
              renderer_.refresh_rate_hz(), renderer_.vsync() ? "ON" : "OFF");
  std::printf("sim        : %.0f Hz fixed timestep (%.3f ms per tick)\n", kSimHz,
              kSimDt * 1000.0f);
  if (options_.use_camera) {
    std::printf("input      : camera + keyboard (space)\n");
  } else if (options_.synthetic_hz > 0.0) {
    std::printf("input      : synthetic at %.2f Hz + keyboard\n", options_.synthetic_hz);
  } else {
    std::printf("input      : keyboard (space)\n");
  }
  std::printf("telemetry  : %s\n\n", options_.telemetry_path.c_str());

  if (options_.use_camera) {
    pipeline_ = std::make_unique<InputPipeline>();
    // Phase 2 ships no detectors, so the pipeline runs capture, calibration, and
    // robustness with a null detector. Phase 3 passes a real one here.
    if (!pipeline_->start(options_.camera, telemetry_.get(), nullptr, error)) {
      return false;
    }
    pipeline_->set_vsync(renderer_.vsync());
    std::printf("\n");
  }
  return true;
}

HudStatus App::hud_status() const {
  if (!pipeline_) return HudStatus::None;
  switch (pipeline_->state()) {
    case InputState::Ready: return HudStatus::None;
    case InputState::Failed: return HudStatus::Failed;
    case InputState::Paused: return HudStatus::Paused;
    default: return HudStatus::Calibrating;
  }
}

void App::adopt_pending(EventHandle handle) {
  if (pending_.occupied) {
    ++coalesced_signals_;
    return;
  }
  pending_.occupied = true;
  pending_.handle = handle;
}

void App::accept_camera_signals() {
  if (!pipeline_) return;
  JumpSignal signal;
  // The mailbox is latest-wins and holds a single slot, so one call drains it.
  if (pipeline_->poll(&signal)) {
    adopt_pending(EventHandle{signal.telemetry_seq});
  }
}

void App::publish_jump(InputSource source, TimePoint t_origin, TimePoint t_decision,
                       int32_t sdl_queue_age_us) {
  // Single-slot mailbox: an unconsumed signal is at most one sim tick old, so the
  // earlier one wins. The loser stays in the CSV with no sim/present stamps, which
  // is how the analysis tool sees a dropped signal.
  adopt_pending(telemetry_->begin_event(source, to_ns(t_origin), to_ns(t_decision),
                                        renderer_.vsync(), sdl_queue_age_us));
}

void App::poll_input() {
  SDL_Event event;
  while (SDL_PollEvent(&event)) {
    // Timestamp as soon as the event is in our hands. Everything before this
    // instant (USB, driver, OS queue) is invisible to software and is exactly
    // what the phase 4 high-speed-camera protocol exists to measure.
    const TimePoint t_poll = now();

    switch (event.type) {
      case SDL_QUIT:
        running_ = false;
        break;
      case SDL_KEYDOWN: {
        if (event.key.repeat != 0) break;  // auto-repeat is not a new intent
        switch (event.key.keysym.sym) {
          case SDLK_SPACE: {
            const Uint32 age_ms = SDL_GetTicks() - event.key.timestamp;
            const int32_t age_us =
                age_ms > 1000u ? -1 : static_cast<int32_t>(age_ms) * 1000;
            publish_jump(InputSource::Keyboard, t_poll, now(), age_us);
            break;
          }
          case SDLK_ESCAPE:
            running_ = false;
            break;
          case SDLK_r:
            sim_.restart();
            break;
          case SDLK_F2: {
            bool on = renderer_.set_vsync(!renderer_.vsync());
            if (pipeline_) pipeline_->set_vsync(on);
            std::printf("[frame %llu] vsync -> %s\n",
                        static_cast<unsigned long long>(frame_index_), on ? "ON" : "OFF");
            std::fflush(stdout);
            break;
          }
          default:
            break;
        }
        break;
      }
      default:
        break;
    }
  }
}

void App::pump_synthetic(TimePoint frame_start) {
  if (options_.synthetic_hz <= 0.0) return;
  if (frame_start < next_synthetic_) return;

  // t_signal_origin is the scheduled fire time, not the moment we noticed it.
  // That mirrors the camera case (frame capture, then detection) and makes the
  // loop's own polling granularity visible in the signal -> decision stage.
  publish_jump(InputSource::Synthetic, next_synthetic_, now(), -1);

  const auto period = std::chrono::duration_cast<Clock::duration>(
      std::chrono::duration<double>(1.0 / options_.synthetic_hz));
  next_synthetic_ += period;
  // After a stall, resync rather than firing a burst of backlogged jumps.
  if (next_synthetic_ < frame_start) next_synthetic_ = frame_start + period;
}

void App::step_sim(TimePoint frame_start) {
  const double frame_dt =
      std::chrono::duration<double>(frame_start - prev_frame_start_).count();

  // With the camera active the game only advances while the input side is
  // healthy. Pausing is the required response to a detector reset: a paused game
  // is honest, whereas one driven by garbage events is not. The accumulator is
  // dropped rather than banked so resuming does not fire a burst of catch-up
  // ticks that teleport the cube through obstacles.
  if (pipeline_ && !pipeline_->playable()) {
    accumulator_ = 0.0;
    ++paused_frames_;
    // Drop anything already queued rather than banking it. A jump pressed while
    // the game was paused is not a jump the player meant to make on resume, and
    // firing it later would be both wrong and a fake latency measurement. The
    // event stays in the CSV with no sim stamp, which is how a dropped signal is
    // meant to look.
    pending_.occupied = false;
    return;
  }

  accumulator_ += frame_dt;

  int steps = 0;
  while (accumulator_ >= kSimDt && steps < kMaxStepsPerFrame) {
    const bool jump = pending_.occupied;
    const EventHandle handle = pending_.handle;

    const StepResult result = sim_.step(jump);

    if (jump) {
      telemetry_->stamp_consumed(handle, now_ns(), sim_.tick(), result.jump_applied);
      if (awaiting_count_ < static_cast<int>(kMaxStepsPerFrame + 1)) {
        awaiting_present_[awaiting_count_++] = handle;
      }
      pending_.occupied = false;
    }
    if (result.jump_applied) flash_frames_left_ = kFlashFrames;

    accumulator_ -= kSimDt;
    ++steps;
  }

  // A long stall must not turn into a burst of catch-up ticks that teleport the
  // cube through obstacles.
  if (accumulator_ > kSimDt * kMaxStepsPerFrame) accumulator_ = 0.0;
}

void App::present_and_stamp() {
  renderer_.present();
  const int64_t t_present = now_ns();

  for (int i = 0; i < awaiting_count_; ++i) {
    telemetry_->stamp_presented(awaiting_present_[i], t_present, frame_index_);
  }
  awaiting_count_ = 0;
}

int App::run() {
  running_ = true;
  start_time_ = now();
  prev_frame_start_ = start_time_;
  next_synthetic_ = start_time_;

  while (running_) {
    const TimePoint frame_start = now();

    poll_input();
    accept_camera_signals();
    pump_synthetic(frame_start);
    step_sim(frame_start);

    if (pipeline_) {
      const InputState state = pipeline_->state();
      if (state != last_logged_state_) {
        std::printf("[input] %s -> %s\n", to_string(last_logged_state_),
                    to_string(state));
        std::fflush(stdout);
        last_logged_state_ = state;
      }
    }

    renderer_.draw(sim_, level_, flash_frames_left_ > 0, hud_status());
    present_and_stamp();

    if (flash_frames_left_ > 0) --flash_frames_left_;

    if (frame_index_ > 0 && frame_ms_count_ < frame_ms_capacity_) {
      frame_ms_[frame_ms_count_++] =
          std::chrono::duration<double, std::milli>(frame_start - prev_frame_start_)
              .count();
    }
    prev_frame_start_ = frame_start;
    ++frame_index_;

    if (options_.exit_after_s > 0.0 &&
        std::chrono::duration<double>(frame_start - start_time_).count() >=
            options_.exit_after_s) {
      running_ = false;
    }
  }

  const double elapsed = std::chrono::duration<double>(now() - start_time_).count();
  std::printf("\nran %.2f s, %llu frames (%.1f fps avg), %u deaths, %u completions\n",
              elapsed, static_cast<unsigned long long>(frame_index_),
              elapsed > 0.0 ? static_cast<double>(frame_index_) / elapsed : 0.0,
              sim_.deaths(), sim_.completions());
  if (coalesced_signals_ > 0) {
    std::printf("%llu signal(s) dropped by the single-slot mailbox\n",
                static_cast<unsigned long long>(coalesced_signals_));
  }
  if (pipeline_) {
    std::printf("%llu frame(s) paused waiting on the input side (%.1f%%)\n",
                static_cast<unsigned long long>(paused_frames_),
                frame_index_ ? 100.0 * static_cast<double>(paused_frames_) /
                                   static_cast<double>(frame_index_)
                             : 0.0);
  }

  print_frame_stats();

  if (pipeline_) {
    // Join first: the camera stats are only safe to read once the thread is gone.
    pipeline_->stop();
    pipeline_->print_summary();
  }

  telemetry_->print_summary();

  if (telemetry_->write_csv(options_.telemetry_path.c_str())) {
    std::printf("\nwrote %s\n", options_.telemetry_path.c_str());
  } else {
    std::fprintf(stderr, "\nfailed to write %s\n", options_.telemetry_path.c_str());
    return 1;
  }
  return 0;
}

void App::print_frame_stats() const {
  if (frame_ms_count_ == 0) return;
  std::vector<double> v(frame_ms_.get(), frame_ms_.get() + frame_ms_count_);
  std::sort(v.begin(), v.end());
  double sum = 0.0;
  for (double x : v) sum += x;
  std::printf("frame interval (ms): mean %.3f  p50 %.3f  p95 %.3f  max %.3f  [vsync %s]\n",
              sum / static_cast<double>(v.size()), percentile(v, 0.50),
              percentile(v, 0.95), v.back(), renderer_.vsync() ? "ON" : "OFF");
}

void App::shutdown() {
  if (pipeline_) pipeline_->stop();  // idempotent; run() already stops it normally
  renderer_.shutdown();
  SDL_Quit();
}

}  // namespace jd
