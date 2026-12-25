#pragma once

#include "Actions.h"
#include "RfProtocol.h"

namespace wavora {

// Stable identities, independent of display names and registry order.
enum class DeviceId : uint8_t {
  CornerRight = 0, CornerLeft = 1, Spiral = 2, LedStrip = 3
};

struct Device {
  DeviceId id;
  char serialKey;
  const char* name;
  uint32_t frequencyHz;
  uint16_t address;
  RfProtocol protocol;
  unsigned int frameGapUs;
  uint8_t commands[kActionCount];
};

constexpr size_t kDeviceCount = 4;
extern const Device kDevices[kDeviceCount];

const Device* findDeviceBySerialKey(char key);

}  // namespace wavora
