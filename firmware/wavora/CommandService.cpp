#include "CommandService.h"

#include <Arduino.h>

#include "RfTransmitter.h"

namespace wavora {
namespace {

constexpr unsigned long kInterDeviceDelayMs = 50;

}  // namespace

CommandResult CommandService::execute(DeviceId id, Action action) {
  for (const Device& device : kDevices) {
    if (device.id == id) {
      return executeDevice(device, action);
    }
  }
  return {CommandStatus::UnknownDevice, nullptr, action, 0, 0};
}

void CommandService::executeAll(Action action, CommandReporter& report) {
  for (const Device& device : kDevices) {
    const CommandResult result = executeDevice(device, action);
    report(result);
    if (result.status == CommandStatus::RadioError) {
      return;
    }
    delay(kInterDeviceDelayMs);
  }
}

CommandResult CommandService::executeDevice(const Device& device, Action action) {
  const uint32_t word = resolver_.resolve(device, action);
  if (word == 0) {
    return {CommandStatus::UnsupportedCommand, &device, action, 0, 0};
  }

  const RadioResult radio = rf::transmit(device, word);
  return {radio.ok() ? CommandStatus::Sent : CommandStatus::RadioError,
          &device, action, word, radio.code};
}

}  // namespace wavora
