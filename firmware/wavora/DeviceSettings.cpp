#include "DeviceSettings.h"

namespace wavora {

uint16_t deviceSettingsCrc(const uint8_t* bytes, size_t size) {
  uint16_t crc = 0xFFFF;
  for (size_t i = 0; i < size; ++i) {
    crc = static_cast<uint16_t>(crc ^ (static_cast<uint16_t>(bytes[i]) << 8));
    for (uint8_t bit = 0; bit < 8; ++bit) {
      crc = (crc & 0x8000) != 0 ? static_cast<uint16_t>((crc << 1) ^ 0x1021) : static_cast<uint16_t>(crc << 1);
    }
  }
  return crc;
}

bool encodeDeviceSettings(uint8_t mask, uint8_t (&record)[kDeviceSettingsRecordBytes]) {
  if ((mask & static_cast<uint8_t>(~kAllDevicesEnabledMask)) != 0) return false;
  record[0] = kDeviceSettingsVersion;
  record[1] = mask;
  const auto crc = deviceSettingsCrc(record, 2);
  record[2] = static_cast<uint8_t>(crc & 0xFF);
  record[3] = static_cast<uint8_t>(crc >> 8);
  return true;
}

bool decodeDeviceSettings(const uint8_t* bytes, size_t size, DeviceSettingsRecord& record) {
  if (bytes == nullptr || size != kDeviceSettingsRecordBytes) return false;
  if (bytes[0] != kDeviceSettingsVersion) return false;
  if ((bytes[1] & static_cast<uint8_t>(~kAllDevicesEnabledMask)) != 0) return false;
  const auto crc = deviceSettingsCrc(bytes, 2);
  if (bytes[2] != static_cast<uint8_t>(crc & 0xFF) || bytes[3] != static_cast<uint8_t>(crc >> 8)) return false;
  record.enabledMask = bytes[1];
  return true;
}

bool deviceEnabledInMask(uint8_t mask, DeviceId id) {
  const auto index = static_cast<uint8_t>(id);
  return index < kDeviceCount && (mask & static_cast<uint8_t>(1u << index)) != 0;
}

uint8_t withDeviceEnabled(uint8_t mask, DeviceId id, bool enabled) {
  const auto index = static_cast<uint8_t>(id);
  if (index >= kDeviceCount) return mask;
  const auto bit = static_cast<uint8_t>(1u << index);
  return enabled ? static_cast<uint8_t>(mask | bit) : static_cast<uint8_t>(mask & static_cast<uint8_t>(~bit));
}

}  // namespace wavora
