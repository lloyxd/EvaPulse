/*
  EvaPulse TotoroBuddy — mounting orientation presets and axis remaps.
  Screen coordinates: +X right, +Y down, +Z out of the panel.
  applyAxisTransform swaps XY then YZ, then applies signed scales.
*/
#pragma once

#include <stdint.h>

namespace totoro {

enum MountPreset : uint8_t {
  MOUNT_FLAT = 0,
  MOUNT_ROT90,
  MOUNT_ROT180,
  MOUNT_ROT270,
  MOUNT_VERTICAL_FRONT,
  MOUNT_VERTICAL_BACK,
  MOUNT_COUNT
};

struct AxisTransform {
  int8_t sx;
  int8_t sy;
  int8_t sz;
  bool swapXY;
  bool swapYZ;
};

inline MountPreset clampMount(MountPreset m) {
  if (m >= MOUNT_COUNT) {
    return MOUNT_FLAT;
  }
  return m;
}

inline AxisTransform transformForMount(MountPreset m) {
  switch (clampMount(m)) {
    case MOUNT_ROT90:
      // 90 deg CW about Z: X' = Y, Y' = -X, Z' = Z
      return AxisTransform{1, -1, 1, true, false};
    case MOUNT_ROT180:
      return AxisTransform{-1, -1, 1, false, false};
    case MOUNT_ROT270:
      // 270 deg CW about Z: X' = -Y, Y' = X, Z' = Z
      return AxisTransform{-1, 1, 1, true, false};
    case MOUNT_VERTICAL_FRONT:
      // Board upright, screen facing the user. Flat +Z gravity becomes +Y (down).
      return AxisTransform{1, 1, 1, false, true};
    case MOUNT_VERTICAL_BACK:
      // Board upright, screen facing away: invert X and Z after the YZ swap.
      return AxisTransform{-1, 1, -1, false, true};
    case MOUNT_FLAT:
    default:
      return AxisTransform{1, 1, 1, false, false};
  }
}

inline const char *mountName(MountPreset m) {
  switch (m) {
    case MOUNT_FLAT:
      return "FLAT";
    case MOUNT_ROT90:
      return "ROT90";
    case MOUNT_ROT180:
      return "ROT180";
    case MOUNT_ROT270:
      return "ROT270";
    case MOUNT_VERTICAL_FRONT:
      return "VERTICAL_FRONT";
    case MOUNT_VERTICAL_BACK:
      return "VERTICAL_BACK";
    default:
      return "UNKNOWN";
  }
}

inline void applyAxisTransform(const AxisTransform &t, float &x, float &y, float &z) {
  if (t.swapXY) {
    const float tmp = x;
    x = y;
    y = tmp;
  }
  if (t.swapYZ) {
    const float tmp = y;
    y = z;
    z = tmp;
  }
  x *= static_cast<float>(t.sx);
  y *= static_cast<float>(t.sy);
  z *= static_cast<float>(t.sz);
}

}  // namespace totoro
