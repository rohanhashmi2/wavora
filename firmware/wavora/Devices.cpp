#include "Devices.h"
#include "HouseholdConfig.h"

namespace wavora {
namespace {

using household::kLabels;
constexpr size_t kLabelCount = sizeof(kLabels) / sizeof(kLabels[0]);
constexpr size_t kMaxLabelBytes = 48;

constexpr bool inRange(unsigned char value, unsigned char low, unsigned char high) {
  return value >= low && value <= high;
}

constexpr bool continuation(unsigned char value) { return inRange(value, 0x80, 0xbf); }

// Return the width of one valid, non-control UTF-8 scalar, or zero.
constexpr size_t labelWidth(const char* text, size_t remaining, unsigned char first) {
  return inRange(first, 0x20, 0x7e) ? 1 :
      inRange(first, 0xc2, 0xdf) && remaining >= 2 &&
          continuation(text[1]) && (first != 0xc2 || static_cast<unsigned char>(text[1]) >= 0xa0) ? 2 :
      inRange(first, 0xe0, 0xef) && remaining >= 3 &&
          continuation(text[1]) && continuation(text[2]) &&
          (first != 0xe0 || static_cast<unsigned char>(text[1]) >= 0xa0) &&
          (first != 0xed || static_cast<unsigned char>(text[1]) <= 0x9f) ? 3 :
      inRange(first, 0xf0, 0xf4) && remaining >= 4 &&
          continuation(text[1]) && continuation(text[2]) && continuation(text[3]) &&
          (first != 0xf0 || static_cast<unsigned char>(text[1]) >= 0x90) &&
          (first != 0xf4 || static_cast<unsigned char>(text[1]) <= 0x8f) ? 4 : 0;
}

constexpr bool validText(const char* text, size_t remaining);
constexpr bool validTail(const char* text, size_t remaining, size_t width) {
  return width != 0 && validText(text + width, remaining - width);
}
constexpr bool validText(const char* text, size_t remaining) {
  return remaining == 0 ? *text == '\0' : validTail(text, remaining, labelWidth(text, remaining, *text));
}
constexpr bool validLabel(const char* text, size_t size) {
  return size != 0 && size <= kMaxLabelBytes && text[0] != ' ' && text[size - 1] != ' ' && validText(text, size);
}
constexpr bool validRows(size_t i) {
  return i == kLabelCount ||
      (validLabel(kLabels[i].displayName, kLabels[i].displayBytes) &&
       validLabel(kLabels[i].roomName, kLabels[i].roomBytes) && validRows(i + 1));
}
constexpr size_t occurrences(DeviceId id, size_t i = 0) {
  return i == kLabelCount ? 0 : (kLabels[i].id == id ? 1 : 0) + occurrences(id, i + 1);
}
constexpr const char* configuredName(DeviceId id, size_t i = 0) {
  return i == kLabelCount ? nullptr : kLabels[i].id == id ? kLabels[i].displayName : configuredName(id, i + 1);
}

static_assert(kLabelCount == kDeviceCount && occurrences(DeviceId::Light01) == 1 &&
              occurrences(DeviceId::Light02) == 1 && occurrences(DeviceId::Light03) == 1 &&
              occurrences(DeviceId::Light04) == 1, "HouseholdConfig requires one row per known device ID");
static_assert(validRows(0), "HouseholdConfig labels and rooms require 1-48 valid UTF-8 bytes with no controls or edge spaces");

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
    DeviceId::Light01, '1', 433925000, 0x98CA,
    RfProtocol::FloorOok, 8420,
    {0x41, 0x1A, 0x2F, 0x3C, 0x82, 0x77, 0x5E, 0x65},
    kFloorCapabilities,
  },
  {
    DeviceId::Light02, '2', 433925000, 0x9E0C,
    RfProtocol::FloorOok, 8400,
    {0x41, 0x1A, 0x2F, 0x3C, 0x82, 0x77, 0x5E, 0x65},
    kFloorCapabilities,
  },
  {
    DeviceId::Light03, '3', 433925000, 0x08C5,
    RfProtocol::FloorOok, 8080,
    {0x41, 0x1A, 0x2F, 0x3C, 0x82, 0x77, 0x5E, 0x65},
    kFloorCapabilities,
  },
  {
    DeviceId::Light04, '4', 434025000, 0xBE5C,
    RfProtocol::StripOok, 12200,
    // The resolver supplies the three Cycle commands.
    {0x01, 0x02, 0x0D, 0x0F, 0x04, 0x05, 0x00, 0x12},
    kStripCapabilities,
  },
};

const char* deviceKey(DeviceId id) {
  switch (id) {
    case DeviceId::Light01: return "light-01";
    case DeviceId::Light02: return "light-02";
    case DeviceId::Light03: return "light-03";
    case DeviceId::Light04: return "light-04";
  }
  return "unknown";
}

const char* deviceDisplayName(DeviceId id) {
  switch (id) {
    case DeviceId::Light01: return configuredName(DeviceId::Light01);
    case DeviceId::Light02: return configuredName(DeviceId::Light02);
    case DeviceId::Light03: return configuredName(DeviceId::Light03);
    case DeviceId::Light04: return configuredName(DeviceId::Light04);
  }
  return "Unknown device";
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
