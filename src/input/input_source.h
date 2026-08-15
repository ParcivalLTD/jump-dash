#pragma once

#include <cstdint>

namespace jd {

// Where a jump signal came from. Phase 1 ships Keyboard and Synthetic; Camera is
// listed here so the telemetry schema does not change when detectors land.
enum class InputSource : uint8_t {
  Keyboard = 0,
  Synthetic = 1,
  Camera = 2,
};

inline const char* to_string(InputSource s) {
  switch (s) {
    case InputSource::Keyboard: return "keyboard";
    case InputSource::Synthetic: return "synthetic";
    case InputSource::Camera: return "camera";
  }
  return "unknown";
}

}  // namespace jd
