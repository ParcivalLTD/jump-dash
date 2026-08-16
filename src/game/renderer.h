#pragma once

#include <SDL.h>

#include <string>

namespace jd {

struct Level;
class Sim;

// Coloured border shown when the game is not accepting input. Deliberately never
// white: the flash marker is the only white thing that may appear on screen.
enum class HudStatus {
  None,
  Calibrating,
  Paused,
  Failed,
};

// Thin wrapper over SDL_Renderer. Draws the world, the flash marker, and nothing
// else — no text, so the build needs no font dependency and nothing but the flash
// marker is ever pure white on screen.
class Renderer {
 public:
  bool init(bool vsync, const char* preferred_driver, std::string* error);
  void shutdown();

  // SDL_RenderSetVSync; safe to call at runtime. Returns the resulting state.
  bool set_vsync(bool on);
  bool vsync() const { return vsync_; }

  const std::string& driver() const { return driver_; }
  int refresh_rate_hz() const { return refresh_hz_; }

  void draw(const Sim& sim, const Level& level, bool flash,
            HudStatus status = HudStatus::None);

  // Returns after SDL_RenderPresent; the caller timestamps immediately after.
  void present();

  SDL_Window* window() const { return window_; }

 private:
  void draw_obstacles(const Level& level, float cam_x);

  SDL_Window* window_ = nullptr;
  SDL_Renderer* renderer_ = nullptr;
  std::string driver_;
  int refresh_hz_ = 0;
  bool vsync_ = true;
};

}  // namespace jd
