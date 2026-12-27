#include "DeviceSettings.h"

#include <cstring>

#if defined(ARDUINO_ARCH_ESP32)
#include <nvs.h>
#endif

namespace wavora {
namespace {

#if defined(ARDUINO_ARCH_ESP32)
constexpr char kNamespace[] = "wavora-devices";
constexpr char kKey[] = "flags";

class NvsDeviceSettingsStore final : public DeviceSettingsStore {
 public:
  SettingsRead read(uint8_t* bytes, size_t& size) override {
    nvs_handle_t handle;
    auto status = nvs_open(kNamespace, NVS_READONLY, &handle);
    if (status == ESP_ERR_NVS_NOT_FOUND) return SettingsRead::Missing;
    if (status != ESP_OK) return SettingsRead::Failed;
    status = nvs_get_blob(handle, kKey, bytes, &size);
    nvs_close(handle);
    if (status == ESP_OK) return SettingsRead::Ok;
    if (status == ESP_ERR_NVS_NOT_FOUND) return SettingsRead::Missing;
    if (status == ESP_ERR_NVS_TYPE_MISMATCH || status == ESP_ERR_NVS_INVALID_LENGTH) return SettingsRead::Malformed;
    return SettingsRead::Failed;
  }

  SettingsWrite write(const uint8_t* bytes, size_t size) override {
    nvs_handle_t handle;
    if (nvs_open(kNamespace, NVS_READWRITE, &handle) != ESP_OK) return SettingsWrite::Unchanged;
    // Espressif documents that some nvs_set_blob failures, including
    // ESP_ERR_NVS_REMOVE_FAILED, can leave the new value written. Unchanged
    // storage cannot be established from the error code alone.
    if (nvs_set_blob(handle, kKey, bytes, size) != ESP_OK) {
      nvs_close(handle);
      return SettingsWrite::Ambiguous;
    }
    if (nvs_commit(handle) != ESP_OK) {
      nvs_close(handle);
      return SettingsWrite::Ambiguous;
    }
    uint8_t checked[kDeviceSettingsRecordBytes]{};
    size_t checkedSize = sizeof(checked);
    const auto readStatus = nvs_get_blob(handle, kKey, checked, &checkedSize);
    nvs_close(handle);
    if (readStatus != ESP_OK || checkedSize != size || std::memcmp(checked, bytes, size) != 0) {
      return SettingsWrite::Ambiguous;
    }
    return SettingsWrite::Saved;
  }
};

NvsDeviceSettingsStore store;
#else
class HostDeviceSettingsStore final : public DeviceSettingsStore {
 public:
  SettingsRead read(uint8_t* bytes, size_t& size) override {
    if (!present_) return SettingsRead::Missing;
    if (size < used_) return SettingsRead::Malformed;
    std::memcpy(bytes, record_, used_);
    size = used_;
    return SettingsRead::Ok;
  }

  SettingsWrite write(const uint8_t* bytes, size_t size) override {
    if (size > sizeof(record_)) return SettingsWrite::Unchanged;
    std::memcpy(record_, bytes, size);
    used_ = size;
    present_ = true;
    return SettingsWrite::Saved;
  }

 private:
  uint8_t record_[kDeviceSettingsRecordBytes]{};
  size_t used_ = 0;
  bool present_ = false;
};

HostDeviceSettingsStore store;
#endif

}  // namespace

DeviceSettingsStore& deviceSettingsStore() { return store; }

}  // namespace wavora
