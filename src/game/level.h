#pragma once

#include <string>
#include <vector>

namespace jd {

enum class ObstacleType {
  Spike,  // lethal on contact
  Block,  // solid: landable from above, lethal from the side or below
};

struct Obstacle {
  ObstacleType type = ObstacleType::Spike;
  float x = 0.0f;  // tile coordinates; the obstacle occupies [x, x+1)
  float y = 0.0f;  // 0 is resting on the ground, y grows upward
};

struct Level {
  std::string name;
  float length = 0.0f;              // x at which the level is complete
  std::vector<Obstacle> obstacles;  // sorted ascending by x after load

  // Loads and validates a level. Returns false with a message in `error`.
  static bool load(const std::string& path, Level* out, std::string* error);
};

}  // namespace jd
