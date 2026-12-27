#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>

#include "CommandService.h"
#include "DeviceSettings.h"
#include "LightingRequests.h"
#include "RequestScheduler.h"

using namespace wavora;

namespace {

struct Transmission {
  DeviceId device;
  uint32_t word;
};

std::vector<Transmission> sends;

class FakeStore final : public DeviceSettingsStore {
 public:
  SettingsRead read(uint8_t* bytes, size_t& size) override {
    ++reads;
    if (readResult != SettingsRead::Ok) return readResult;
    if (!present) return SettingsRead::Missing;
    if (size < used) return SettingsRead::Malformed;
    std::memcpy(bytes, record, used);
    size = used;
    return SettingsRead::Ok;
  }

  SettingsWrite write(const uint8_t* bytes, size_t size) override {
    ++writes;
    if (writeResult != SettingsWrite::Saved) return writeResult;
    assert(size <= sizeof(record));
    std::memcpy(record, bytes, size);
    used = size;
    present = true;
    return SettingsWrite::Saved;
  }

  void storeMask(uint8_t mask) {
    assert(encodeDeviceSettings(mask, record));
    used = kDeviceSettingsRecordBytes;
    present = true;
    readResult = SettingsRead::Ok;
  }

  uint8_t record[kDeviceSettingsRecordBytes]{};
  size_t used = 0;
  bool present = false;
  SettingsRead readResult = SettingsRead::Ok;
  SettingsWrite writeResult = SettingsWrite::Saved;
  unsigned reads = 0;
  unsigned writes = 0;
};

void resetRadio() { sends.clear(); }

struct GroupWatch {
  unsigned reports;
  bool sawDisabled;
  bool sawSent;
};

void watchOn(void* context, const CommandResult& result) {
  auto& state = *static_cast<GroupWatch*>(context);
  ++state.reports;
  if (result.device && result.device->id == DeviceId::Light01) {
    assert(result.status == CommandStatus::DeviceDisabled);
    state.sawDisabled = true;
  } else if (result.status == CommandStatus::Sent) {
    state.sawSent = true;
  }
}

void watchDisabledOff(void* context, const CommandResult& result) {
  ++*static_cast<unsigned*>(context);
  assert(result.status == CommandStatus::DeviceDisabled);
}

void bind(CommandService& service, FakeStore& store) {
  service.bindStore(&store);
  service.loadSettings();
}

void codecAndDefaults() {
  uint8_t record[kDeviceSettingsRecordBytes]{};
  assert(encodeDeviceSettings(kAllDevicesEnabledMask, record));
  DeviceSettingsRecord decoded;
  assert(decodeDeviceSettings(record, sizeof(record), decoded));
  assert(decoded.enabledMask == kAllDevicesEnabledMask);
  record[1] = 0x10;
  assert(!decodeDeviceSettings(record, sizeof(record), decoded));
  assert(encodeDeviceSettings(kAllDevicesDisabledMask, record));
  record[3] ^= 0xFF;
  assert(!decodeDeviceSettings(record, sizeof(record), decoded));
  assert(!encodeDeviceSettings(0x1F, record));

  FakeStore store;
  CommandService service;
  bind(service, store);
  assert(!service.configurationFault());
  for (const auto& device : kDevices) assert(service.deviceEnabled(device.id));
  assert(store.writes == 0);
}

void persistAndReload() {
  FakeStore store;
  CommandService service;
  bind(service, store);
  const auto disabled = service.setDeviceEnabled(DeviceId::Light02, false);
  assert(disabled.status == SettingsStatus::Completed && store.writes == 1);
  assert(!service.deviceEnabled(DeviceId::Light02) && service.deviceEnabled(DeviceId::Light01));
  CommandService rebooted;
  rebooted.bindStore(&store);
  rebooted.loadSettings();
  assert(!rebooted.deviceEnabled(DeviceId::Light02) && rebooted.deviceEnabled(DeviceId::Light01));
  const auto again = rebooted.setDeviceEnabled(DeviceId::Light02, false);
  assert(again.status == SettingsStatus::NoOp && store.writes == 1);
}

void commandPaths() {
  FakeStore store;
  CommandService service;
  bind(service, store);
  assert(service.execute(DeviceId::Light01, Action::On).status == CommandStatus::Sent);
  assert(service.setDeviceEnabled(DeviceId::Light01, false).status == SettingsStatus::Completed);
  assert(sends.size() == 1);
  assert(service.estimatedState(DeviceId::Light01)->power == EstimatedPower::Unknown);
  assert(service.execute(DeviceId::Light01, Action::Off).status == CommandStatus::DeviceDisabled);
  assert(service.executeTarget(DeviceId::Light01, LightingDimension::Brightness, 50).status ==
         ExecutionStatus::DeviceDisabled);
  assert(service.calibrate(DeviceId::Light01, CalibrationKind::Full).status == ExecutionStatus::DeviceDisabled);
  assert(sends.size() == 1);

  unsigned reports = 0;
  bool sawDisabled = false;
  bool sawSent = false;
  GroupWatch onState{0, false, false};
  service.executeAll(Action::On, watchOn, &onState);
  reports = onState.reports;
  sawDisabled = onState.sawDisabled;
  sawSent = onState.sawSent;
  assert(reports == kDeviceCount && sawDisabled && sawSent);
  assert(sends.size() == 4);

  DeviceSelection selected;
  assert(selected.add(DeviceId::Light01) && selected.add(DeviceId::Light03));
  const auto batch = service.executeSelectedTargets(selected, LightingDimension::Brightness, 40);
  assert(batch.devices[0].status == BatchDeviceStatus::SkippedDisabled);

  const auto preference = service.setTemperaturePreference(TemperaturePreference::Cool, DeviceSelection::all());
  assert(preference.count == kDeviceCount);
  assert(preference.devices[0].id == DeviceId::Light01);
  assert(preference.devices[0].status == BatchDeviceStatus::SkippedDisabled);

  const auto scene = service.activateScene(SceneId::Movie);
  assert(scene.status == SceneStatus::Completed);
  bool movieDisabled = false;
  for (size_t i = 0; i < scene.count; ++i) {
    if (scene.devices[i].id == DeviceId::Light01) {
      assert(scene.devices[i].status == SceneDeviceStatus::Disabled);
      movieDisabled = true;
    }
  }
  assert(movieDisabled);

  for (const auto& device : kDevices) {
    assert(service.setDeviceEnabled(device.id, false).status == SettingsStatus::Completed ||
           !service.deviceEnabled(device.id));
  }
  const auto before = sends.size();
  reports = 0;
  service.executeAll(Action::Off, watchDisabledOff, &reports);
  assert(reports == kDeviceCount && sends.size() == before);
  const auto emptyScene = service.activateScene(SceneId::Cozy);
  assert(emptyScene.status == SceneStatus::Completed && emptyScene.count == kDeviceCount);
  for (size_t i = 0; i < emptyScene.count; ++i) assert(emptyScene.devices[i].status == SceneDeviceStatus::Disabled);
  const auto emptyPreference = service.setTemperaturePreference(TemperaturePreference::Neutral, DeviceSelection::all());
  assert(emptyPreference.status == BatchStatus::NoEligibleDevices && emptyPreference.count == kDeviceCount);
  for (size_t i = 0; i < emptyPreference.count; ++i) {
    assert(emptyPreference.devices[i].status == BatchDeviceStatus::SkippedDisabled);
  }
  assert(sends.size() == before);

  assert(service.setDeviceEnabled(DeviceId::Light04, true).status == SettingsStatus::Completed);
  assert(service.execute(DeviceId::Light04, Action::Cycle).status == CommandStatus::CycleUnknown);
  assert(service.execute(DeviceId::Light04, Action::Warmer).status == CommandStatus::Sent);
}

void storageFaults() {
  FakeStore missing;
  CommandService fresh;
  bind(fresh, missing);
  assert(!fresh.configurationFault() && missing.writes == 0);

  FakeStore corrupt;
  corrupt.storeMask(kAllDevicesEnabledMask);
  corrupt.record[0] = 9;
  CommandService bad;
  bind(bad, corrupt);
  assert(bad.configurationFault());
  assert(bad.execute(DeviceId::Light01, Action::On).status == CommandStatus::ConfigurationFault);
  assert(sends.empty());
  assert(bad.setDeviceEnabled(DeviceId::Light01, true).status == SettingsStatus::ConfigurationFault);
  assert(corrupt.writes == 0);

  FakeStore unchanged;
  CommandService live;
  bind(live, unchanged);
  unchanged.writeResult = SettingsWrite::Unchanged;
  const auto failed = live.setDeviceEnabled(DeviceId::Light03, false);
  assert(failed.status == SettingsStatus::StorageUnchanged);
  assert(live.deviceEnabled(DeviceId::Light03) && !live.configurationFault());

  FakeStore ambiguous;
  CommandService risky;
  bind(risky, ambiguous);
  ambiguous.writeResult = SettingsWrite::Ambiguous;
  const auto uncertain = risky.setDeviceEnabled(DeviceId::Light03, false);
  assert(uncertain.status == SettingsStatus::StorageAmbiguous && risky.configurationFault());
  assert(risky.execute(DeviceId::Light01, Action::On).status == CommandStatus::ConfigurationFault);
  assert(risky.setDeviceEnabled(DeviceId::Light03, true).status == SettingsStatus::ConfigurationFault);
  assert(sends.empty());

  ambiguous.writeResult = SettingsWrite::Saved;
  const auto recovered = risky.recoverDisabled();
  assert(recovered.status == SettingsStatus::Completed && !risky.configurationFault());
  for (const auto& device : kDevices) {
    assert(!risky.deviceEnabled(device.id));
    assert(risky.estimatedState(device.id)->power == EstimatedPower::Unknown);
  }
  DeviceSettingsRecord decoded;
  assert(decodeDeviceSettings(ambiguous.record, ambiguous.used, decoded));
  assert(decoded.enabledMask == kAllDevicesDisabledMask);
  assert(sends.empty());
  assert(risky.recoverDisabled().status == SettingsStatus::RecoveryNotAllowed);
}

void lightingFaultVersusAllDisabled() {
  FakeStore store;
  CommandService service;
  bind(service, store);
  store.readResult = SettingsRead::Failed;
  service.loadSettings();
  assert(service.configurationFault());
  const auto faulted = executeLightingRequest(service, LightingRequest::all(Action::On));
  assert(!faulted.succeeded() && faulted.group()->devices[0].status == CommandStatus::ConfigurationFault);
  const auto scene = executeLightingRequest(service, LightingRequest::scene(SceneId::Hangout));
  assert(!scene.succeeded() && scene.scene()->status == SceneStatus::ConfigurationFault);
  const auto preference = executeLightingRequest(
    service, LightingRequest::temperature(TemperaturePreference::Cool, DeviceSelection::all()));
  assert(!preference.succeeded() && preference.batch()->status == BatchStatus::ConfigurationFault);
  assert(sends.empty());

  FakeStore healthy;
  CommandService disabled;
  bind(disabled, healthy);
  for (const auto& device : kDevices) {
    assert(disabled.setDeviceEnabled(device.id, false).status == SettingsStatus::Completed);
  }
  const auto group = executeLightingRequest(disabled, LightingRequest::all(Action::Off));
  assert(group.succeeded() && group.group()->count == kDeviceCount);
  const auto cozy = executeLightingRequest(disabled, LightingRequest::scene(SceneId::Cozy));
  assert(cozy.succeeded());
  const auto disabledPreference = executeLightingRequest(
    disabled, LightingRequest::temperature(TemperaturePreference::Warm, DeviceSelection::all()));
  assert(disabledPreference.succeeded() && disabledPreference.batch()->status == BatchStatus::NoEligibleDevices);
  assert(sends.empty());
}

void boundaryChecks() {
  FakeStore store;
  CommandService service;
  bind(service, store);
  assert(service.recoverDisabled().status == SettingsStatus::RecoveryNotAllowed);
  assert(!service.configurationFault());

  assert(service.execute(DeviceId::Light01, Action::On).status == CommandStatus::Sent);
  assert(service.setDeviceEnabled(DeviceId::Light01, false).status == SettingsStatus::Completed);
  const auto before = sends.size();
  assert(service.executeTarget(DeviceId::Light01, LightingDimension::Brightness, 50).status ==
         ExecutionStatus::DeviceDisabled);
  assert(service.calibrate(DeviceId::Light01, CalibrationKind::Full).status == ExecutionStatus::DeviceDisabled);
  assert(sends.size() == before);

  store.writeResult = SettingsWrite::Unchanged;
  const auto failed = service.setDeviceEnabled(DeviceId::Light02, false);
  assert(failed.status == SettingsStatus::StorageUnchanged);
  assert(service.deviceEnabled(DeviceId::Light02) && !service.configurationFault());
  const auto failedJob = executeLightingRequest(service, LightingRequest::setEnabled(DeviceId::Light02, false));
  assert(!failedJob.succeeded() && failedJob.settings()->status == SettingsStatus::StorageUnchanged);
  assert(service.deviceEnabled(DeviceId::Light02));

  store.writeResult = SettingsWrite::Ambiguous;
  RequestScheduler scheduler;
  const auto disable = scheduler.submit(LightingRequest::setEnabled(DeviceId::Light03, false));
  const auto pending = scheduler.submit(LightingRequest::individual(DeviceId::Light03, Action::On));
  assert(disable.status == AdmissionStatus::Accepted && pending.status == AdmissionStatus::Accepted);
  ScheduledRequest work{};
  assert(scheduler.startNext(work) == StartStatus::Started && work.id == disable.id);
  const auto ambiguous = executeLightingRequest(service, work.request);
  assert(scheduler.finish(work.id, ambiguous));
  assert(!ambiguous.succeeded() && service.configurationFault());
  assert(scheduler.startNext(work) == StartStatus::Started && work.id == pending.id);
  const auto blocked = executeLightingRequest(service, work.request);
  assert(scheduler.finish(work.id, blocked));
  assert(blocked.individual()->status == CommandStatus::ConfigurationFault);
  assert(sends.size() == before);

  FakeStore healthy;
  CommandService disabled;
  bind(disabled, healthy);
  for (const auto& device : kDevices) {
    assert(disabled.setDeviceEnabled(device.id, false).status == SettingsStatus::Completed);
  }
  assert(!disabled.configurationFault());
  assert(disabled.configurationStatus() == ConfigurationStatus::Ok);
  assert(disabled.recoverDisabled().status == SettingsStatus::RecoveryNotAllowed);
  const auto group = executeLightingRequest(disabled, LightingRequest::all(Action::On));
  assert(group.succeeded());
  assert(sends.size() == before);
}

}  // namespace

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
  for (auto test : {codecAndDefaults, persistAndReload, commandPaths, storageFaults,
                    lightingFaultVersusAllDisabled, boundaryChecks}) {
    resetRadio();
    test();
  }
  std::puts("Device settings checks passed: 6 scenarios");
}
