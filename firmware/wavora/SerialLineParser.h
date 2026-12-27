#pragma once

#include "DeviceSelection.h"
#include "Scenes.h"

namespace wavora {

enum class SerialLineKind : uint8_t {
  Pending, Menu, Command, State, Calibrate, CalibrateBrightness, SetBrightness, SetTemperature,
  Scene, QueryTemperaturePreference, SetTemperaturePreference, Jobs, Net, Admin,
  Enable, Disable, Devices, RecoverSettings,
  InvalidLength, InvalidByte, InvalidExtended, TooLong
};

struct SerialLine {
  SerialLine(SerialLineKind kind, char device, char action, uint8_t percent, DeviceSelection selection = {},
             SceneId scene = SceneId::Invalid, TemperaturePreference temperature = TemperaturePreference::Warm)
    : kind(kind), device(device), action(action), percent(percent), selection(selection), scene(scene),
      temperature(temperature) {}

  SerialLineKind kind;
  char device;
  char action;
  uint8_t percent;  // Only for SetBrightness and SetTemperature.
  DeviceSelection selection;  // For set a and temp with a preference.
  SceneId scene;  // Only for scene commands.
  TemperaturePreference temperature;  // Only for SetTemperaturePreference.
};

class SerialLineParser {
 public:
  // Counts all bytes before LF, including whitespace and an optional CR.
  static constexpr size_t kMaxLineBytes = 32;

  SerialLine push(uint8_t byte);

 private:
  uint8_t buffer_[kMaxLineBytes];
  size_t used_ = 0;
  bool overflow_ = false;
};

}  // namespace wavora
