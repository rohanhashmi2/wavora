#include "CommandResolver.h"

namespace wavora {
namespace {

constexpr uint8_t kStripPresets[] = {0x07, 0x09, 0x0C};  // 2700, 4000, 6500 K
constexpr size_t kStripPresetCount = sizeof(kStripPresets) / sizeof(kStripPresets[0]);

}  // namespace

uint32_t CommandResolver::resolve(const Device& device, Action action) {
  const size_t index = static_cast<size_t>(action);
  if (index >= kActionCount) {
    return 0;
  }

  uint8_t command = device.commands[index];
  if (device.id == DeviceId::LedStrip) {
    if (action == Action::Cycle) {
      command = kStripPresets[nextStripPreset_];
      nextStripPreset_ = (nextStripPreset_ + 1) % kStripPresetCount;
    } else if (action == Action::Warmer || action == Action::Cooler || action == Action::Night) {
      nextStripPreset_ = 0;
    }
  }

  return command == 0 ? 0 : encodeCommandWord(device.address, command);
}

}  // namespace wavora
