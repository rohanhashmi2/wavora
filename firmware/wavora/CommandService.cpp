#include "CommandService.h"

#include <Arduino.h>

namespace wavora {
namespace {

constexpr unsigned long kInterDeviceDelayMs = 50;

CommandResult rejected(const Device& device, Action action, PrepareStatus status) {
  const CommandStatus reason = status == PrepareStatus::CycleUnknown
    ? CommandStatus::CycleUnknown : CommandStatus::UnsupportedCommand;
  return {reason, &device, action, 0, {}};
}

void reportWithoutContext(void* context, const CommandResult& result) {
  (*static_cast<CommandReporter**>(context))(result);
}

}  // namespace

void CommandService::latchFault() {
  configuration_ = ConfigurationStatus::Fault;
}

void CommandService::invalidateDevice(DeviceId id) {
  lighting_.invalidate(id);
  if (id == DeviceId::Light04) resolver_.forgetCycle();
}

void CommandService::applyMask(uint8_t mask) {
  enabledMask_ = mask;
  configuration_ = ConfigurationStatus::Ok;
}

bool CommandService::deviceEnabled(DeviceId id) const {
  return !configurationFault() && deviceEnabledInMask(enabledMask_, id);
}

void CommandService::loadSettings() {
  if (store_ == nullptr) {
    applyMask(kAllDevicesEnabledMask);
    return;
  }
  uint8_t bytes[kDeviceSettingsRecordBytes]{};
  size_t size = sizeof(bytes);
  const auto read = store_->read(bytes, size);
  if (read == SettingsRead::Missing) {
    applyMask(kAllDevicesEnabledMask);
    return;
  }
  DeviceSettingsRecord record;
  if (read != SettingsRead::Ok || !decodeDeviceSettings(bytes, size, record)) {
    latchFault();
    return;
  }
  applyMask(record.enabledMask);
}

bool CommandService::persistMask(uint8_t mask, SettingsStatus& failure) {
  uint8_t record[kDeviceSettingsRecordBytes]{};
  if (!encodeDeviceSettings(mask, record)) {
    failure = SettingsStatus::InvalidRequest;
    return false;
  }
  if (store_ == nullptr) return true;
  const auto written = store_->write(record, sizeof(record));
  if (written == SettingsWrite::Saved) return true;
  if (written == SettingsWrite::Unchanged) {
    failure = SettingsStatus::StorageUnchanged;
    return false;
  }
  latchFault();
  failure = SettingsStatus::StorageAmbiguous;
  return false;
}

SettingsResult CommandService::setDeviceEnabled(DeviceId id, bool enabled) {
  SettingsResult result{SettingsStatus::InvalidRequest, id, enabled, false};
  if (findDeviceById(id) == nullptr) return result;
  if (configurationFault()) {
    result.status = SettingsStatus::ConfigurationFault;
    return result;
  }
  if (deviceEnabledInMask(enabledMask_, id) == enabled) {
    result.status = SettingsStatus::NoOp;
    return result;
  }
  const auto next = withDeviceEnabled(enabledMask_, id, enabled);
  SettingsStatus failure = SettingsStatus::StorageUnchanged;
  if (!persistMask(next, failure)) {
    result.status = failure;
    return result;
  }
  applyMask(next);
  invalidateDevice(id);
  result.status = SettingsStatus::Completed;
  result.estimatesInvalidated = true;
  return result;
}

SettingsResult CommandService::recoverDisabled() {
  SettingsResult result{SettingsStatus::RecoveryNotAllowed, DeviceId::Light01, false, false};
  if (!configurationFault()) return result;
  SettingsStatus failure = SettingsStatus::StorageUnchanged;
  if (!persistMask(kAllDevicesDisabledMask, failure)) {
    result.status = failure == SettingsStatus::StorageAmbiguous
      ? SettingsStatus::StorageAmbiguous : SettingsStatus::StorageUnchanged;
    if (failure == SettingsStatus::StorageAmbiguous) latchFault();
    return result;
  }
  applyMask(kAllDevicesDisabledMask);
  for (const auto& device : kDevices) invalidateDevice(device.id);
  result.status = SettingsStatus::Completed;
  result.estimatesInvalidated = true;
  return result;
}

CommandResult CommandService::execute(DeviceId id, Action action) {
  if (!isValidAction(action)) {
    return {CommandStatus::InvalidAction, nullptr, action, 0, {}};
  }
  const Device* device = findDeviceById(id);
  return device != nullptr
    ? executeDevice(*device, action)
    : CommandResult{CommandStatus::UnknownDevice, nullptr, action, 0, {}};
}

void CommandService::executeAll(Action action, CommandReporter& report) {
  auto* reporter = &report;
  executeAll(action, reportWithoutContext, &reporter);
}

void CommandService::executeAll(Action action, ContextCommandReporter& report, void* context) {
  if (!isValidAction(action)) {
    report(context, {CommandStatus::InvalidAction, nullptr, action, 0, {}});
    return;
  }
  if (configurationFault()) {
    report(context, {CommandStatus::ConfigurationFault, nullptr, action, 0, {}});
    return;
  }
  // Reject an unsupported enabled group before any partial send. Disabled
  // lamps are excluded and do not participate in preflight.
  for (const Device& device : kDevices) {
    if (!deviceEnabled(device.id)) continue;
    const PrepareStatus status = resolver_.prepare(device, action).status;
    if (status != PrepareStatus::Ready) {
      report(context, rejected(device, action, status));
      return;
    }
  }

  for (const Device& device : kDevices) {
    if (!deviceEnabled(device.id)) {
      report(context, {CommandStatus::DeviceDisabled, &device, action, 0, {}});
      continue;
    }
    const CommandResult result = executeDevice(device, action);
    report(context, result);
    if (result.status == CommandStatus::RadioError) {
      return;
    }
    delay(kInterDeviceDelayMs);
  }
}

CommandResult CommandService::executeDevice(const Device& device, Action action) {
  if (configurationFault()) {
    return {CommandStatus::ConfigurationFault, &device, action, 0, {}};
  }
  if (!deviceEnabled(device.id)) {
    return {CommandStatus::DeviceDisabled, &device, action, 0, {}};
  }
  const PreparedCommand command = resolver_.prepare(device, action);
  if (command.status != PrepareStatus::Ready) {
    return rejected(device, action, command.status);
  }

  const RadioResult radio = rf::transmit(device, command.word);
  lighting_.observe(device.id, action, radio.outcome);
  if (radio.outcome == RadioOutcome::Sent) {
    resolver_.commit(command.cycleChange);
    return {CommandStatus::Sent, &device, action, command.word, radio};
  }
  if (radio.outcome == RadioOutcome::Uncertain) {
    resolver_.invalidate(command.cycleChange);
  }
  return {CommandStatus::RadioError, &device, action, command.word, radio};
}

}  // namespace wavora
