#pragma once

#include "CommandResolver.h"
#include "LightingState.h"
#include "RfTransmitter.h"

namespace wavora {

enum class CommandStatus : uint8_t {
  Sent, UnknownDevice, InvalidAction, UnsupportedCommand, CycleUnknown, RadioError
};

struct CommandResult {
  CommandStatus status;
  const Device* device;
  Action action;
  uint32_t word;
  RadioResult radio;  // Meaningful for Sent and RadioError.
};

using CommandReporter = void(const CommandResult& result);

// One instance and one synchronous, non-reentrant caller. The reporter must
// not dispatch more commands. Sent means emitted, not acknowledged by a lamp.
class CommandService {
 public:
  CommandService() = default;
  CommandService(const CommandService&) = delete;
  CommandService& operator=(const CommandService&) = delete;

  CommandResult execute(DeviceId id, Action action);
  // Report each result before its inter-device delay. Stop on a radio error.
  void executeAll(Action action, CommandReporter& report);
  const EstimatedLightingState* estimatedState(DeviceId id) const { return lighting_.find(id); }

 private:
  CommandResult executeDevice(const Device& device, Action action);

  CommandResolver resolver_;
  LightingState lighting_;
};

}  // namespace wavora
