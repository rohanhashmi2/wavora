#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>

#include "CommandService.h"
#include "DeviceSettings.h"
#include "LightingRequests.h"
#include "RequestScheduler.h"
#include "nvs_mock.h"

using namespace wavora;

namespace {

constexpr nvs_handle_t kHandle = 7;
constexpr size_t kMaxRecord = 8;

struct MockNvs {
  bool namespacePresent = false;
  bool recordPresent = false;
  bool wrongType = false;
  bool openFail = false;
  bool setFailBeforeWrite = false;
  bool setRemoveFailedAfterWrite = false;
  bool commitFail = false;
  bool readBackFail = false;
  bool readBackMismatch = false;
  uint8_t record[kMaxRecord]{};
  size_t used = 0;
  unsigned opens = 0;
  unsigned closes = 0;
  unsigned openHandles = 0;
  unsigned sets = 0;
  unsigned commits = 0;
  unsigned gets = 0;
};

MockNvs nvs;

void resetNvs() { nvs = MockNvs{}; }

void assertClosed() {
  assert(nvs.openHandles == 0);
  assert(nvs.opens == nvs.closes);
}

void storeRecord(const uint8_t* bytes, size_t size) {
  assert(size <= kMaxRecord);
  std::memcpy(nvs.record, bytes, size);
  nvs.used = size;
  nvs.recordPresent = true;
  nvs.namespacePresent = true;
  nvs.wrongType = false;
}

void storeMask(uint8_t mask) {
  uint8_t record[kDeviceSettingsRecordBytes]{};
  assert(encodeDeviceSettings(mask, record));
  storeRecord(record, sizeof(record));
}

struct Transmission {
  DeviceId device;
  uint32_t word;
};

std::vector<Transmission> sends;

void resetRadio() { sends.clear(); }

void bindLoaded(CommandService& service) {
  service.bindStore(&deviceSettingsStore());
  service.loadSettings();
  assertClosed();
}

RequestId submit(RequestScheduler& scheduler, const LightingRequest& request) {
  const auto admission = scheduler.submit(request);
  assert(admission.status == AdmissionStatus::Accepted && admission.id != kNoRequest);
  return admission.id;
}

FinishedRequest run(RequestScheduler& scheduler, CommandService& service, RequestId id) {
  ScheduledRequest work{};
  assert(scheduler.startNext(work) == StartStatus::Started && work.id == id);
  assert(scheduler.finish(work.id, executeLightingRequest(service, work.request)));
  FinishedRequest result{};
  assert(scheduler.consume(id, result) && result.id == id);
  return result;
}

void missingNamespaceAndRecord() {
  uint8_t bytes[kDeviceSettingsRecordBytes]{};
  size_t size = sizeof(bytes);
  assert(deviceSettingsStore().read(bytes, size) == SettingsRead::Missing);
  assertClosed();

  nvs.namespacePresent = true;
  size = sizeof(bytes);
  assert(deviceSettingsStore().read(bytes, size) == SettingsRead::Missing);
  assertClosed();

  CommandService service;
  bindLoaded(service);
  assert(!service.configurationFault());
  for (const auto& device : kDevices) assert(service.deviceEnabled(device.id));
  assert(nvs.sets == 0 && nvs.commits == 0);
}

void validPersistedRecord() {
  storeMask(static_cast<uint8_t>(kAllDevicesEnabledMask & ~0x01));
  CommandService service;
  bindLoaded(service);
  assert(!service.configurationFault());
  assert(!service.deviceEnabled(DeviceId::Light01) && service.deviceEnabled(DeviceId::Light02));
}

void malformedRecords() {
  nvs.namespacePresent = true;
  nvs.recordPresent = true;
  nvs.wrongType = true;
  CommandService typed;
  bindLoaded(typed);
  assert(typed.configurationFault());
  assert(typed.execute(DeviceId::Light01, Action::On).status == CommandStatus::ConfigurationFault);

  resetNvs();
  nvs.namespacePresent = true;
  nvs.recordPresent = true;
  nvs.used = 3;
  CommandService shortRecord;
  bindLoaded(shortRecord);
  assert(shortRecord.configurationFault());

  resetNvs();
  uint8_t record[kDeviceSettingsRecordBytes]{};
  assert(encodeDeviceSettings(kAllDevicesEnabledMask, record));
  record[0] = 9;
  storeRecord(record, sizeof(record));
  CommandService version;
  bindLoaded(version);
  assert(version.configurationFault());

  resetNvs();
  assert(encodeDeviceSettings(kAllDevicesEnabledMask, record));
  record[1] = 0x10;
  storeRecord(record, sizeof(record));
  CommandService mask;
  bindLoaded(mask);
  assert(mask.configurationFault());

  resetNvs();
  assert(encodeDeviceSettings(kAllDevicesEnabledMask, record));
  record[3] ^= 0xFF;
  storeRecord(record, sizeof(record));
  CommandService crc;
  bindLoaded(crc);
  assert(crc.configurationFault());
  assert(sends.empty());
}

void failedOpen() {
  nvs.openFail = true;
  uint8_t bytes[kDeviceSettingsRecordBytes]{};
  size_t size = sizeof(bytes);
  assert(deviceSettingsStore().read(bytes, size) == SettingsRead::Failed);
  assert(nvs.opens == 0 && nvs.closes == 0 && nvs.openHandles == 0);

  CommandService service;
  bindLoaded(service);
  assert(service.configurationFault());

  uint8_t record[kDeviceSettingsRecordBytes]{};
  assert(encodeDeviceSettings(kAllDevicesDisabledMask, record));
  assert(deviceSettingsStore().write(record, sizeof(record)) == SettingsWrite::Unchanged);
  assert(nvs.sets == 0 && nvs.openHandles == 0);
}

void failedSetBeforeWrite() {
  storeMask(kAllDevicesEnabledMask);
  nvs.setFailBeforeWrite = true;
  CommandService service;
  bindLoaded(service);
  const auto failed = service.setDeviceEnabled(DeviceId::Light01, false);
  assert(failed.status == SettingsStatus::StorageAmbiguous && !failed.estimatesInvalidated);
  assert(service.configurationFault());
  assert(service.enabledMask() == kAllDevicesEnabledMask);
  assert(!service.deviceEnabled(DeviceId::Light01));
  DeviceSettingsRecord decoded;
  assert(decodeDeviceSettings(nvs.record, nvs.used, decoded));
  assert(decoded.enabledMask == kAllDevicesEnabledMask);
  assertClosed();
  assert(service.execute(DeviceId::Light02, Action::On).status == CommandStatus::ConfigurationFault);
  assert(sends.empty());
}

void removeFailedAfterWrite() {
  storeMask(kAllDevicesEnabledMask);
  nvs.setRemoveFailedAfterWrite = true;
  CommandService service;
  bindLoaded(service);
  const auto failed = service.setDeviceEnabled(DeviceId::Light03, false);
  assert(failed.status == SettingsStatus::StorageAmbiguous && service.configurationFault());
  assert(!failed.estimatesInvalidated);
  assert(service.enabledMask() == kAllDevicesEnabledMask);
  DeviceSettingsRecord decoded;
  assert(decodeDeviceSettings(nvs.record, nvs.used, decoded));
  assert(decoded.enabledMask == static_cast<uint8_t>(kAllDevicesEnabledMask & ~0x04));
  assertClosed();
  assert(nvs.commits == 0);
  assert(service.execute(DeviceId::Light01, Action::On).status == CommandStatus::ConfigurationFault);
  assert(service.setDeviceEnabled(DeviceId::Light03, true).status == SettingsStatus::ConfigurationFault);
  assert(sends.empty());
}

void commitFailure() {
  storeMask(kAllDevicesEnabledMask);
  nvs.commitFail = true;
  CommandService service;
  bindLoaded(service);
  const auto failed = service.setDeviceEnabled(DeviceId::Light02, false);
  assert(failed.status == SettingsStatus::StorageAmbiguous && service.configurationFault());
  assertClosed();
  assert(service.execute(DeviceId::Light02, Action::Off).status == CommandStatus::ConfigurationFault);
  assert(sends.empty());
}

void readBackFailures() {
  storeMask(kAllDevicesEnabledMask);
  nvs.readBackFail = true;
  CommandService failedRead;
  bindLoaded(failedRead);
  const auto unread = failedRead.setDeviceEnabled(DeviceId::Light04, false);
  assert(unread.status == SettingsStatus::StorageAmbiguous && failedRead.configurationFault());
  assertClosed();

  resetNvs();
  storeMask(kAllDevicesEnabledMask);
  nvs.readBackMismatch = true;
  CommandService mismatch;
  bindLoaded(mismatch);
  const auto mismatched = mismatch.setDeviceEnabled(DeviceId::Light04, false);
  assert(mismatched.status == SettingsStatus::StorageAmbiguous && mismatch.configurationFault());
  assertClosed();
  assert(mismatch.execute(DeviceId::Light04, Action::On).status == CommandStatus::ConfigurationFault);
  assert(sends.empty());
}

void persistAndReload() {
  CommandService service;
  bindLoaded(service);
  assert(service.setDeviceEnabled(DeviceId::Light02, false).status == SettingsStatus::Completed);
  assertClosed();
  assert(nvs.commits == 1 && nvs.recordPresent);

  CommandService rebooted;
  bindLoaded(rebooted);
  assert(!rebooted.configurationFault());
  assert(!rebooted.deviceEnabled(DeviceId::Light02) && rebooted.deviceEnabled(DeviceId::Light01));
}

void pendingFifoBlockedAfterAmbiguousWrite() {
  storeMask(kAllDevicesEnabledMask);
  nvs.setRemoveFailedAfterWrite = true;
  CommandService service;
  bindLoaded(service);
  RequestScheduler scheduler;
  const auto disable = submit(scheduler, LightingRequest::setEnabled(DeviceId::Light01, false));
  const auto pending = submit(scheduler, LightingRequest::individual(DeviceId::Light01, Action::On));
  const auto failed = run(scheduler, service, disable);
  assert(failed.state == RequestState::Failed);
  assert(failed.outcome.settings()->status == SettingsStatus::StorageAmbiguous);
  assert(service.configurationFault());
  const auto blocked = run(scheduler, service, pending);
  assert(blocked.state == RequestState::Failed);
  assert(blocked.outcome.individual()->status == CommandStatus::ConfigurationFault);
  assert(sends.empty());
  assertClosed();
}

}  // namespace

extern "C" {

esp_err_t nvs_open(const char* name, nvs_open_mode_t open_mode, nvs_handle_t* out_handle) {
  assert(name != nullptr && std::strcmp(name, "wavora-devices") == 0);
  if (nvs.openFail) return ESP_FAIL;
  if (open_mode == NVS_READONLY && !nvs.namespacePresent) return ESP_ERR_NVS_NOT_FOUND;
  nvs.namespacePresent = true;
  ++nvs.opens;
  ++nvs.openHandles;
  *out_handle = kHandle;
  return ESP_OK;
}

esp_err_t nvs_get_blob(nvs_handle_t handle, const char* key, void* out_value, size_t* length) {
  assert(handle == kHandle && nvs.openHandles == 1);
  assert(key != nullptr && std::strcmp(key, "flags") == 0);
  ++nvs.gets;
  if (nvs.readBackFail && nvs.sets > 0) return ESP_FAIL;
  if (!nvs.recordPresent) return ESP_ERR_NVS_NOT_FOUND;
  if (nvs.wrongType) return ESP_ERR_NVS_TYPE_MISMATCH;
  if (*length < nvs.used) {
    *length = nvs.used;
    return ESP_ERR_NVS_INVALID_LENGTH;
  }
  std::memcpy(out_value, nvs.record, nvs.used);
  if (nvs.readBackMismatch && nvs.sets > 0 && nvs.used > 1) {
    static_cast<uint8_t*>(out_value)[1] ^= 0x01;
  }
  *length = nvs.used;
  return ESP_OK;
}

esp_err_t nvs_set_blob(nvs_handle_t handle, const char* key, const void* value, size_t length) {
  assert(handle == kHandle && nvs.openHandles == 1);
  assert(key != nullptr && std::strcmp(key, "flags") == 0);
  ++nvs.sets;
  if (nvs.setFailBeforeWrite) return ESP_FAIL;
  assert(length <= kMaxRecord);
  std::memcpy(nvs.record, value, length);
  nvs.used = length;
  nvs.recordPresent = true;
  nvs.namespacePresent = true;
  if (nvs.setRemoveFailedAfterWrite) return ESP_ERR_NVS_REMOVE_FAILED;
  return ESP_OK;
}

esp_err_t nvs_commit(nvs_handle_t handle) {
  assert(handle == kHandle && nvs.openHandles == 1);
  ++nvs.commits;
  return nvs.commitFail ? ESP_FAIL : ESP_OK;
}

void nvs_close(nvs_handle_t handle) {
  assert(handle == kHandle && nvs.openHandles == 1);
  ++nvs.closes;
  --nvs.openHandles;
}

}  // extern "C"

void delay(unsigned long) {}

namespace wavora {
namespace rf {
RadioResult transmit(const Device& device, uint32_t word) {
  sends.push_back({device.id, word});
  return {RadioOutcome::Sent, 0, 0, true};
}
}  // namespace rf
}  // namespace wavora

int main() {
  for (auto test : {missingNamespaceAndRecord, validPersistedRecord, malformedRecords, failedOpen,
                    failedSetBeforeWrite, removeFailedAfterWrite, commitFailure, readBackFailures,
                    persistAndReload, pendingFifoBlockedAfterAmbiguousWrite}) {
    resetNvs();
    resetRadio();
    test();
    assertClosed();
  }
  std::puts("NVS adapter checks passed: 10 scenarios");
}
