#pragma once

#include <stdint.h>

namespace camera {

// Image orientation correction applied after the sensor is initialized. Use this
// to fix an upside-down or mirrored physical mount without changing server code.
enum class Rotation : uint8_t {
  None = 0,
  FlipV = 1,
  FlipH = 2,
  Rotate180 = 3,
};

struct Orientation {
  int verticalFlip;
  int horizontalMirror;
};

inline Orientation orientationFlags(Rotation rotation)
{
  const bool flipVertically = rotation == Rotation::FlipV || rotation == Rotation::Rotate180;
  const bool mirrorHorizontally = rotation == Rotation::FlipH || rotation == Rotation::Rotate180;
  return Orientation{flipVertically ? 1 : 0, mirrorHorizontally ? 1 : 0};
}

} // namespace camera
