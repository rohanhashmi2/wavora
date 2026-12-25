#include "CommandResolver.h"

namespace wavora {
namespace {

constexpr uint8_t kStripPresets[] = {0x07, 0x09, 0x0C};  // 2700, 4000, 6500 K
constexpr size_t kStripPresetCount = sizeof(kStripPresets) / sizeof(kStripPresets[0]);

}  // namespace

PreparedCommand CommandResolver::prepare(const Device& device, Action action) const {
  if (!isValidAction(action)) {
    return {PrepareStatus::Unsupported, 0, CycleChange::None};
  }

  uint8_t command = device.commands[static_cast<size_t>(action)];
  CycleChange change = CycleChange::None;
  if (device.id == DeviceId::LedStrip) {
    if (action == Action::Cycle) {
      if (nextStripPreset_ >= kStripPresetCount) {
        return {PrepareStatus::CycleUnknown, 0, CycleChange::None};
      }
      command = kStripPresets[nextStripPreset_];
      change = CycleChange::Advance;
    } else if (action == Action::Warmer || action == Action::Cooler || action == Action::Night) {
      change = CycleChange::Reset;
    }
  }

  if (command == 0) {
    return {PrepareStatus::Unsupported, 0, CycleChange::None};
  }
  return {PrepareStatus::Ready, encodeCommandWord(device.address, command), change};
}

void CommandResolver::commit(CycleChange change) {
  if (change == CycleChange::Reset) {
    nextStripPreset_ = 0;
  } else if (change == CycleChange::Advance && nextStripPreset_ < kStripPresetCount) {
    nextStripPreset_ = (nextStripPreset_ + 1) % kStripPresetCount;
  }
}

void CommandResolver::invalidate(CycleChange change) {
  if (change != CycleChange::None) {
    nextStripPreset_ = kStripPresetCount;
  }
}

}  // namespace wavora
