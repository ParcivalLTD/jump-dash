#include "game/renderer.h"

#include "game/config.h"
#include "game/level.h"
#include "game/sim.h"

namespace jd {
namespace {

constexpr SDL_Color kBackground{18, 18, 24, 255};
constexpr SDL_Color kGroundFill{38, 42, 54, 255};
constexpr SDL_Color kGroundLine{92, 102, 128, 255};
constexpr SDL_Color kBlockFill{62, 122, 214, 255};
constexpr SDL_Color kBlockEdge{130, 178, 245, 255};
constexpr SDL_Color kSpike{226, 78, 88, 255};
constexpr SDL_Color kPlayerFill{247, 200, 62, 255};
constexpr SDL_Color kPlayerEdge{120, 96, 24, 255};

float screen_x(float world_x, float cam_x) {
  return (world_x - cam_x) * kPixelsPerUnit;
}

// Screen y of a world y, remembering that world y grows upward.
float screen_y(float world_y) {
  return static_cast<float>(kWindowHeight - kGroundPixelsFromBottom) -
         world_y * kPixelsPerUnit;
}

void set_color(SDL_Renderer* r, SDL_Color c) {
  SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
}

}  // namespace

bool Renderer::init(bool vsync, const char* preferred_driver, std::string* error) {
  if (preferred_driver && *preferred_driver) {
    SDL_SetHint(SDL_HINT_RENDER_DRIVER, preferred_driver);
  }

  window_ = SDL_CreateWindow("jumpdash", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                             kWindowWidth, kWindowHeight, SDL_WINDOW_SHOWN);
  if (!window_) {
    if (error) *error = std::string("SDL_CreateWindow: ") + SDL_GetError();
    return false;
  }

  Uint32 flags = SDL_RENDERER_ACCELERATED;
  if (vsync) flags |= SDL_RENDERER_PRESENTVSYNC;
  renderer_ = SDL_CreateRenderer(window_, -1, flags);
  if (!renderer_) {
    if (error) *error = std::string("SDL_CreateRenderer: ") + SDL_GetError();
    return false;
  }
  vsync_ = vsync;

  SDL_RendererInfo info{};
  if (SDL_GetRendererInfo(renderer_, &info) == 0 && info.name) driver_ = info.name;

  SDL_DisplayMode mode{};
  int display = SDL_GetWindowDisplayIndex(window_);
  if (display >= 0 && SDL_GetCurrentDisplayMode(display, &mode) == 0) {
    refresh_hz_ = mode.refresh_rate;
  }
  return true;
}

void Renderer::shutdown() {
  if (renderer_) SDL_DestroyRenderer(renderer_);
  if (window_) SDL_DestroyWindow(window_);
  renderer_ = nullptr;
  window_ = nullptr;
}

bool Renderer::set_vsync(bool on) {
  if (!renderer_) return vsync_;
  if (SDL_RenderSetVSync(renderer_, on ? 1 : 0) == 0) vsync_ = on;
  return vsync_;
}

void Renderer::draw(const Sim& sim, const Level& level, bool flash, HudStatus status) {
  const float cam_x = sim.x() - kPlayerScreenUnitsFromLeft;

  set_color(renderer_, kBackground);
  SDL_RenderClear(renderer_);

  // Ground slab.
  SDL_FRect ground{0.0f, screen_y(0.0f), static_cast<float>(kWindowWidth),
                   static_cast<float>(kGroundPixelsFromBottom)};
  set_color(renderer_, kGroundFill);
  SDL_RenderFillRectF(renderer_, &ground);
  set_color(renderer_, kGroundLine);
  SDL_RenderDrawLineF(renderer_, 0.0f, screen_y(0.0f),
                      static_cast<float>(kWindowWidth), screen_y(0.0f));

  draw_obstacles(level, cam_x);

  // Player cube.
  SDL_FRect cube{screen_x(sim.x(), cam_x), screen_y(sim.y() + kPlayerSize),
                 kPixelsPerUnit, kPixelsPerUnit};
  set_color(renderer_, kPlayerFill);
  SDL_RenderFillRectF(renderer_, &cube);
  set_color(renderer_, kPlayerEdge);
  SDL_RenderDrawRectF(renderer_, &cube);

  // Status border, when the game is not accepting input. Drawn before the flash
  // marker so it can never occlude it.
  if (status != HudStatus::None) {
    SDL_Color c{0, 0, 0, 255};
    switch (status) {
      case HudStatus::Calibrating: c = SDL_Color{240, 176, 56, 255}; break;
      case HudStatus::Paused: c = SDL_Color{220, 64, 64, 255}; break;
      case HudStatus::Failed: c = SDL_Color{200, 64, 200, 255}; break;
      case HudStatus::None: break;
    }
    set_color(renderer_, c);
    constexpr int kBorder = 14;
    const SDL_Rect edges[4] = {
        {0, 0, kWindowWidth, kBorder},
        {0, kWindowHeight - kBorder, kWindowWidth, kBorder},
        {0, 0, kBorder, kWindowHeight},
        {kWindowWidth - kBorder, 0, kBorder, kWindowHeight},
    };
    SDL_RenderFillRects(renderer_, edges, 4);
  }

  // Flash marker, drawn last so nothing can occlude it. This is the signal the
  // 240fps phone camera keys on, so it must be solid white and unmistakable.
  if (flash) {
    SDL_Rect marker{0, 0, kFlashSizePx, kFlashSizePx};
    SDL_SetRenderDrawColor(renderer_, 255, 255, 255, 255);
    SDL_RenderFillRect(renderer_, &marker);
  }
}

void Renderer::draw_obstacles(const Level& level, float cam_x) {
  const float view_min = cam_x - 1.0f;
  const float view_max = cam_x + static_cast<float>(kWindowWidth) / kPixelsPerUnit + 1.0f;

  for (const Obstacle& o : level.obstacles) {
    if (o.x + 1.0f < view_min) continue;
    if (o.x > view_max) break;  // obstacles are sorted by x

    if (o.type == ObstacleType::Block) {
      SDL_FRect r{screen_x(o.x, cam_x), screen_y(o.y + 1.0f), kPixelsPerUnit,
                  kPixelsPerUnit};
      set_color(renderer_, kBlockFill);
      SDL_RenderFillRectF(renderer_, &r);
      set_color(renderer_, kBlockEdge);
      SDL_RenderDrawRectF(renderer_, &r);
    } else {
      // Spike drawn as the full tile triangle; its hitbox is deliberately smaller.
      const float left = screen_x(o.x, cam_x);
      const float right = screen_x(o.x + 1.0f, cam_x);
      const float base = screen_y(o.y);
      const float apex = screen_y(o.y + 1.0f);
      const SDL_Vertex verts[3] = {
          {{left, base}, kSpike, {0.0f, 0.0f}},
          {{right, base}, kSpike, {0.0f, 0.0f}},
          {{(left + right) * 0.5f, apex}, kSpike, {0.0f, 0.0f}},
      };
      SDL_RenderGeometry(renderer_, nullptr, verts, 3, nullptr, 0);
    }
  }
}

void Renderer::present() { SDL_RenderPresent(renderer_); }

}  // namespace jd
