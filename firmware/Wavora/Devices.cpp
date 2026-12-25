#include "Devices.h"

namespace wavora {

// Preserve the legacy all-device transmission order.
const Device kDevices[kDeviceCount] = {
  {
    DeviceId::CornerRight, 'r', "Corner Right", 433925000, 0x98CA,
    RfProtocol::FloorOok, 8420,
    {0x41, 0x1A, 0x2F, 0x3C, 0x82, 0x77, 0x5E, 0x65},
  },
  {
    DeviceId::CornerLeft, 'l', "Corner Left", 433925000, 0x9E0C,
    RfProtocol::FloorOok, 8400,
    {0x41, 0x1A, 0x2F, 0x3C, 0x82, 0x77, 0x5E, 0x65},
  },
  {
    DeviceId::Spiral, 's', "Spiral Lamp", 433925000, 0x08C5,
    RfProtocol::FloorOok, 8080,
    {0x41, 0x1A, 0x2F, 0x3C, 0x82, 0x77, 0x5E, 0x65},
  },
  {
    DeviceId::LedStrip, 't', "LED Strip", 434025000, 0xBE5C,
    RfProtocol::StripOok, 12200,
    // The resolver supplies the three Cycle commands.
    {0x01, 0x02, 0x0D, 0x0F, 0x04, 0x05, 0x00, 0x12},
  },
};

const Device* findDeviceBySerialKey(char key) {
  for (const Device& device : kDevices) {
    if (device.serialKey == key) {
      return &device;
    }
  }
  return nullptr;
}

}  // namespace wavora
