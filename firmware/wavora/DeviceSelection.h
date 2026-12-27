#pragma once

#include "Devices.h"

namespace wavora {

// An ephemeral set of stable DeviceIds, never a saved group or dispatch order.
class DeviceSelection {
 public:
  static DeviceSelection all() {
    DeviceSelection selection;
    for (const Device& device : kDevices) selection.add(device.id);
    return selection;
  }

  bool add(DeviceId id) {
    const uint8_t bit = bitFor(id);
    if (bit == 0 || (bits_ & bit) != 0) return false;
    bits_ |= bit;
    return true;
  }

  bool contains(DeviceId id) const { return (bits_ & bitFor(id)) != 0; }
  bool empty() const { return bits_ == 0; }
  bool operator==(const DeviceSelection& other) const { return bits_ == other.bits_; }

 private:
  static_assert(kDeviceCount <= 8, "Device selection must fit in one byte");

  static uint8_t bitFor(DeviceId id) {
    const auto index = static_cast<uint8_t>(id);
    return index < kDeviceCount ? static_cast<uint8_t>(1u << index) : 0;
  }

  uint8_t bits_ = 0;
};

}  // namespace wavora
