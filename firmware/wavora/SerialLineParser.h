#pragma once

#include "DeviceSelection.h"
#include "Scenes.h"

namespace wavora {

enum class SerialLineKind : uint8_t {
  Pending, Menu, Command, State, Calibrate, CalibrateBrightness, SetBrightness, SetTemperature,
  Scene, InvalidLength, InvalidByte, InvalidExtended, TooLong
};

struct SerialLine {
  SerialLine(SerialLineKind kind, char device, char action, uint8_t percent, DeviceSelection selection = {},
             SceneId scene = SceneId::Invalid)
    : kind(kind), device(device), action(action), percent(percent), selection(selection), scene(scene) {}

  SerialLineKind kind;
  char device;
  char action;
  uint8_t percent;  // Only for SetBrightness and SetTemperature.
  DeviceSelection selection;  // Only for set a.
  SceneId scene;  // Only for scene commands.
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
