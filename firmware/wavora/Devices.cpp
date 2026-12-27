#include "Devices.h"

namespace wavora {
namespace {

constexpr DeviceCapabilities kFloorCapabilities{
  7, 7, true, true, TemperatureCycle::Native, true, nullptr, 0
};
constexpr TemperaturePreset kStripPresets[] = {{2700, 0x07}, {4000, 0x09}, {6500, 0x0C}};
static_assert(sizeof(kStripPresets) / sizeof(kStripPresets[0]) == kStripPresetCount,
              "Strip cursor and preset table must agree");
constexpr DeviceCapabilities kStripCapabilities{
  11, 11, true, true, TemperatureCycle::SoftwarePresets, true, kStripPresets, kStripPresetCount
};

}  // namespace

// Preserve the legacy all-device transmission order.
const Device kDevices[kDeviceCount] = {
  {
    DeviceId::CornerRight, 'r', "Corner Right", 433925000, 0x98CA,
    RfProtocol::FloorOok, 8420,
    {0x41, 0x1A, 0x2F, 0x3C, 0x82, 0x77, 0x5E, 0x65},
    kFloorCapabilities,
  },
  {
    DeviceId::CornerLeft, 'l', "Corner Left", 433925000, 0x9E0C,
    RfProtocol::FloorOok, 8400,
    {0x41, 0x1A, 0x2F, 0x3C, 0x82, 0x77, 0x5E, 0x65},
    kFloorCapabilities,
  },
  {
    DeviceId::Spiral, 's', "Spiral Lamp", 433925000, 0x08C5,
    RfProtocol::FloorOok, 8080,
    {0x41, 0x1A, 0x2F, 0x3C, 0x82, 0x77, 0x5E, 0x65},
    kFloorCapabilities,
  },
  {
    DeviceId::LedStrip, 't', "LED Strip", 434025000, 0xBE5C,
    RfProtocol::StripOok, 12200,
    // The resolver supplies the three Cycle commands.
    {0x01, 0x02, 0x0D, 0x0F, 0x04, 0x05, 0x00, 0x12},
    kStripCapabilities,
  },
};

const char* deviceKey(DeviceId id) {
  switch (id) {
    case DeviceId::CornerRight: return "corner-right";
    case DeviceId::CornerLeft: return "corner-left";
    case DeviceId::Spiral: return "spiral";
    case DeviceId::LedStrip: return "led-strip";
  }
  return "unknown";
}

const Device* findDeviceById(DeviceId id) {
  for (const Device& device : kDevices) {
    if (device.id == id) return &device;
  }
  return nullptr;
}

const Device* findDeviceBySerialKey(char key) {
  for (const Device& device : kDevices) {
    if (device.serialKey == key) {
      return &device;
    }
  }
  return nullptr;
}

}  // namespace wavora
