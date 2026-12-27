#pragma once

#include "Actions.h"
#include "RfProtocol.h"

namespace wavora {

// Stable identities, independent of display names and registry order.
enum class DeviceId : uint8_t {
  Light01 = 0, Light02 = 1, Light03 = 2, Light04 = 3
};

enum class TemperatureCycle : uint8_t { Native, SoftwarePresets };

struct TemperaturePreset {
  uint16_t nominalKelvin;
  uint8_t command;
};

struct DeviceCapabilities {
  uint8_t brightnessLevels;
  uint8_t temperatureLevels;
  bool relativeBrightness;
  bool relativeTemperature;
  TemperatureCycle temperatureCycle;
  bool nightMode;
  const TemperaturePreset* temperaturePresets;
  size_t temperaturePresetCount;
};

struct Device {
  DeviceId id;
  char serialKey;
  uint32_t frequencyHz;
  uint16_t address;
  RfProtocol protocol;
  unsigned int frameGapUs;
  uint8_t commands[kActionCount];
  DeviceCapabilities capabilities;
};

constexpr size_t kDeviceCount = 4;
constexpr size_t kStripPresetCount = 3;
extern const Device kDevices[kDeviceCount];

const Device* findDeviceById(DeviceId id);
const Device* findDeviceBySerialKey(char key);
const char* deviceKey(DeviceId id);
const char* deviceDisplayName(DeviceId id);

}  // namespace wavora
