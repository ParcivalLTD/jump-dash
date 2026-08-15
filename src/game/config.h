#pragma once

#include <cstdint>

namespace jd {

// ---------------------------------------------------------------------------
// Simulation
// ---------------------------------------------------------------------------
// The sim runs at a fixed 240 Hz regardless of display rate, so a jump costs at
// most 4.167 ms of quantisation before it is acted on. Render is decoupled.
inline constexpr double kSimHz = 240.0;
inline constexpr float kSimDt = static_cast<float>(1.0 / kSimHz);

// Guard against the spiral of death after a stall (breakpoint, window drag).
inline constexpr int kMaxStepsPerFrame = 60;

// ---------------------------------------------------------------------------
// Physics, in world units. One unit is one tile and also the cube's size.
// ---------------------------------------------------------------------------
// These four numbers are chosen together: with v0 = 16 and g = 64 the cube is
// airborne for 2*v0/g = 0.5 s and peaks at v0^2/(2g) = 2.0 units. At 10 units/s
// of scroll that is 5.0 units of ground covered per jump, which is exactly the
// spacing implied by the 2 Hz sustainable human jump cadence in phase 4.
inline constexpr float kScrollSpeed = 10.0f;   // units/s, constant
inline constexpr float kJumpImpulse = 16.0f;   // units/s, applied once on takeoff
inline constexpr float kGravity = 64.0f;       // units/s^2, downward
inline constexpr float kPlayerSize = 1.0f;

// Spikes get a forgiving hitbox (Geometry Dash does the same) so that grazing a
// corner is not a death. Expressed as insets from the spike's tile.
inline constexpr float kSpikeInsetX = 0.25f;
inline constexpr float kSpikeHeight = 0.65f;

// Landing tolerance: a resting cube dips by g*dt^2 ~= 0.0011 units each tick
// before the contact resolve snaps it back, which must not read as a wall hit.
inline constexpr float kContactEpsilon = 0.01f;

// How close above a surface still counts as standing on it. This must exceed the
// per-tick resting dip, otherwise `grounded` flickers off for a few ticks after
// every landing and silently swallows jumps pressed during that window — which
// would show up as phantom input latency.
inline constexpr float kSupportTolerance = 0.02f;

// ---------------------------------------------------------------------------
// Presentation
// ---------------------------------------------------------------------------
inline constexpr int kWindowWidth = 1280;
inline constexpr int kWindowHeight = 720;
inline constexpr float kPixelsPerUnit = 64.0f;
inline constexpr int kGroundPixelsFromBottom = 140;
inline constexpr float kPlayerScreenUnitsFromLeft = 5.0f;

// Flash marker: the phone camera's view of the exact frame the game acted on a
// jump. Solid white, top-left, unmistakable, and nothing else on screen is white.
inline constexpr int kFlashSizePx = 100;
inline constexpr int kFlashFrames = 3;

}  // namespace jd
