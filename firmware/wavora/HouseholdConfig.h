#pragma once

#include "Devices.h"

namespace wavora {
namespace household {

struct DeviceLabels {
  template <size_t NameSize, size_t RoomSize>
  constexpr DeviceLabels(DeviceId device, const char (&name)[NameSize], const char (&room)[RoomSize])
      : id(device), displayName(name), roomName(room), displayBytes(NameSize - 1), roomBytes(RoomSize - 1) {}

  DeviceId id;
  const char* displayName;
  const char* roomName;
  size_t displayBytes;
  size_t roomBytes;
};

// Edit labels/rooms here. Keep one row per ID; row order does not affect execution.
// Each string must be 1–48 UTF-8 bytes with no control characters.
constexpr DeviceLabels kLabels[] = {
  {DeviceId::Light01, "Corner Right", "Living Room"},
  {DeviceId::Light02, "Corner Left", "Living Room"},
  {DeviceId::Light03, "Spiral Lamp", "Living Room"},
  {DeviceId::Light04, "LED Strip", "Living Room"},
};

}  // namespace household
}  // namespace wavora
