#include "game/sim.h"

#include "game/config.h"

namespace jd {

void Sim::reset(const Level* level) {
  level_ = level;
  deaths_ = 0;
  completions_ = 0;
  tick_ = 0;
  restart();
}

void Sim::restart() {
  x_ = 0.0f;
  y_ = 0.0f;
  vel_y_ = 0.0f;
  grounded_ = true;
  cursor_ = 0;
}

StepResult Sim::step(bool jump_requested) {
  StepResult result;
  ++tick_;

  // The impulse is applied before integration so the jump takes effect on the
  // very tick it was consumed, not the next one.
  if (jump_requested && grounded_) {
    vel_y_ = kJumpImpulse;
    grounded_ = false;
    result.jump_applied = true;
  }

  const float prev_y = y_;
  vel_y_ -= kGravity * kSimDt;
  y_ += vel_y_ * kSimDt;
  x_ += kScrollSpeed * kSimDt;

  grounded_ = false;

  // Ground plane, solid for the whole level.
  if (y_ <= 0.0f) {
    y_ = 0.0f;
    vel_y_ = 0.0f;
    grounded_ = true;
  } else if (vel_y_ <= 0.0f && y_ <= kSupportTolerance) {
    y_ = 0.0f;
    vel_y_ = 0.0f;
    grounded_ = true;
  }

  resolve_contacts(prev_y, &result);

  if (!result.died && level_ && x_ >= level_->length) {
    ++completions_;
    result.completed = true;
    restart();
  }
  return result;
}

void Sim::resolve_contacts(float prev_y, StepResult* out) {
  if (!level_) return;
  const std::vector<Obstacle>& obs = level_->obstacles;

  // Drop obstacles the cube has fully passed.
  while (cursor_ < obs.size() && obs[cursor_].x + 1.0f <= x_) ++cursor_;

  const float px0 = x_;
  const float px1 = x_ + kPlayerSize;

  for (size_t k = cursor_; k < obs.size(); ++k) {
    const Obstacle& o = obs[k];
    if (o.x >= px1) break;  // sorted by x: nothing further can overlap

    if (o.type == ObstacleType::Spike) {
      const float sx0 = o.x + kSpikeInsetX;
      const float sx1 = o.x + 1.0f - kSpikeInsetX;
      const float sy0 = o.y;
      const float sy1 = o.y + kSpikeHeight;
      const bool hit_x = px1 > sx0 && px0 < sx1;
      const bool hit_y = (y_ + kPlayerSize) > sy0 && y_ < sy1;
      if (hit_x && hit_y) {
        ++deaths_;
        out->died = true;
        restart();
        return;
      }
      continue;
    }

    // Block.
    const float bx0 = o.x;
    const float bx1 = o.x + 1.0f;
    const float by1 = o.y + 1.0f;
    const bool overlap_x = px1 > bx0 + kContactEpsilon && px0 < bx1 - kContactEpsilon;
    if (!overlap_x) continue;

    const bool penetrating =
        y_ < by1 - kContactEpsilon && (y_ + kPlayerSize) > o.y + kContactEpsilon;
    if (penetrating) {
      if (prev_y >= by1 - kContactEpsilon && vel_y_ <= 0.0f) {
        y_ = by1;
        vel_y_ = 0.0f;
        grounded_ = true;
      } else {
        // Side or underside contact: a wall hit.
        ++deaths_;
        out->died = true;
        restart();
        return;
      }
    } else if (vel_y_ <= 0.0f && y_ >= by1 - kContactEpsilon &&
               y_ <= by1 + kSupportTolerance) {
      // Resting on top: snap so `grounded` never flickers between ticks.
      y_ = by1;
      vel_y_ = 0.0f;
      grounded_ = true;
    }
  }
}

}  // namespace jd
