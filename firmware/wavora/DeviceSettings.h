#pragma once

#include "Devices.h"

#include <stddef.h>
#include <stdint.h>

namespace wavora {

constexpr uint8_t kDeviceSettingsVersion = 1;
constexpr size_t kDeviceSettingsRecordBytes = 4;
constexpr uint8_t kAllDevicesEnabledMask = 0x0F;
constexpr uint8_t kAllDevicesDisabledMask = 0x00;

enum class ConfigurationStatus : uint8_t { Ok, Fault };
enum class SettingsRead : uint8_t { Ok, Missing, Malformed, Failed };
enum class SettingsWrite : uint8_t { Saved, Unchanged, Ambiguous };

enum class SettingsStatus : uint8_t {
  Completed, NoOp, InvalidRequest, ConfigurationFault, StorageUnchanged, StorageAmbiguous, RecoveryNotAllowed
};

struct DeviceSettingsRecord {
  uint8_t enabledMask = kAllDevicesEnabledMask;
};

struct SettingsResult {
  SettingsStatus status;
  DeviceId device;
  bool enabled;
  bool estimatesInvalidated;
};

struct DeviceSettingsStore {
  virtual SettingsRead read(uint8_t* bytes, size_t& size) = 0;
  virtual SettingsWrite write(const uint8_t* bytes, size_t size) = 0;
 protected:
  ~DeviceSettingsStore() = default;
};

uint16_t deviceSettingsCrc(const uint8_t* bytes, size_t size);
bool encodeDeviceSettings(uint8_t mask, uint8_t (&record)[kDeviceSettingsRecordBytes]);
bool decodeDeviceSettings(const uint8_t* bytes, size_t size, DeviceSettingsRecord& record);
bool deviceEnabledInMask(uint8_t mask, DeviceId id);
uint8_t withDeviceEnabled(uint8_t mask, DeviceId id, bool enabled);

DeviceSettingsStore& deviceSettingsStore();

}  // namespace wavora
