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
  // Reject an unsupported group (including an unknown strip cycle) before any
  // partial send. A radio failure during execution can still interrupt it.
  for (const Device& device : kDevices) {
    const PrepareStatus status = resolver_.prepare(device, action).status;
    if (status != PrepareStatus::Ready) {
      report(context, rejected(device, action, status));
      return;
    }
  }

  for (const Device& device : kDevices) {
    const CommandResult result = executeDevice(device, action);
    report(context, result);
    if (result.status == CommandStatus::RadioError) {
      return;
    }
    delay(kInterDeviceDelayMs);
  }
}

CommandResult CommandService::executeDevice(const Device& device, Action action) {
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
