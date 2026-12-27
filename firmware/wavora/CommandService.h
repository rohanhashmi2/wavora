#pragma once

#include "CommandResolver.h"
#include "DeviceSelection.h"
#include "DeviceSettings.h"
#include "LightingPlanner.h"
#include "RfTransmitter.h"
#include "Scenes.h"

namespace wavora {

enum class CommandStatus : uint8_t {
  Sent, UnknownDevice, InvalidAction, UnsupportedCommand, CycleUnknown, RadioError,
  DeviceDisabled, ConfigurationFault
};

struct CommandResult {
  CommandStatus status;
  const Device* device;
  Action action;
  uint32_t word;
  RadioResult radio;  // Meaningful for Sent and RadioError.
};

using CommandReporter = void(const CommandResult& result);
using ContextCommandReporter = void(void* context, const CommandResult& result);

enum class CalibrationKind : uint8_t { Full, BrightnessOnly };

enum class ExecutionStatus : uint8_t {
  Completed, AlreadyAtTarget, UnknownDevice, Rejected, CommandFailed, StateChanged,
  DeviceDisabled, ConfigurationFault
};

struct ExecutionResult {
  ExecutionStatus status;
  PlanStatus refusal;  // Meaningful only for Rejected.
  uint8_t sentCount;   // Successful sends, not lamp acknowledgments.
  CommandResult lastCommand;  // Meaningful for CommandFailed.
};

enum class BatchStatus : uint8_t {
  InvalidRequest, NoEligibleDevices, PreflightRejected, Completed, Interrupted, ConfigurationFault
};
enum class BatchDeviceStatus : uint8_t {
  NotAttempted, SkippedOff, SkippedUnknownPower, Rejected, AlreadyAtTarget, Completed, Failed, SkippedDisabled
};

struct BatchDeviceResult {
  DeviceId id;
  BatchDeviceStatus status;
  ExecutionResult target;  // Meaningful for Rejected, Completed, and Failed.
};

struct BatchResult {
  BatchStatus status;
  size_t count;
  BatchDeviceResult devices[kDeviceCount];  // Selected devices only, in registry order.
};

enum class SceneStatus : uint8_t { InvalidRequest, Completed, Interrupted, ConfigurationFault };
enum class SceneDeviceStatus : uint8_t { NotAttempted, Skipped, Completed, Failed, Disabled };

struct SceneDeviceResult {
  DeviceId id;
  SceneDeviceStatus status;
  ExecutionResult execution;  // Aggregate across power, calibration and target steps.
};

struct SceneResult {
  SceneStatus status;
  size_t count;  // Included devices only.
  SceneDeviceResult devices[kDeviceCount];  // Included devices in registry order; valid unless InvalidRequest.
};

// One instance and one synchronous, non-reentrant caller. The reporter must
// not dispatch more commands. Sent means emitted, not acknowledged by a lamp.
class CommandService {
 public:
  CommandService() = default;
  CommandService(const CommandService&) = delete;
  CommandService& operator=(const CommandService&) = delete;

  void bindStore(DeviceSettingsStore* store) { store_ = store; }
  void loadSettings();
  bool deviceEnabled(DeviceId id) const;
  ConfigurationStatus configurationStatus() const { return configuration_; }
  bool configurationFault() const { return configuration_ == ConfigurationStatus::Fault; }
  uint8_t enabledMask() const { return enabledMask_; }
  SettingsResult setDeviceEnabled(DeviceId id, bool enabled);
  SettingsResult recoverDisabled();

  CommandResult execute(DeviceId id, Action action);
  // Report each result before its inter-device delay. Stop on a radio error.
  void executeAll(Action action, CommandReporter& report);
  void executeAll(Action action, ContextCommandReporter& report, void* context);
  const EstimatedLightingState* estimatedState(DeviceId id) const { return lighting_.find(id); }
  ExecutionResult calibrate(DeviceId id, CalibrationKind kind);
  ExecutionResult executeTarget(DeviceId id, LightingDimension dimension, int percent);
  BatchResult executeSelectedTargets(DeviceSelection selection, LightingDimension dimension, int percent);
  TemperaturePreference temperaturePreference() const { return temperaturePreference_; }
  BatchResult setTemperaturePreference(TemperaturePreference temperature, DeviceSelection selection);
  SceneResult activateScene(SceneId id) { return activateScene(id, temperaturePreference_); }
  // An explicit override affects this activation only.
  SceneResult activateScene(SceneId id, TemperaturePreference temperature);

 private:
  CommandResult executeDevice(const Device& device, Action action);
  bool calibrateEndpoint(DeviceId id, Action action, uint8_t steps, ExecutionResult& result);
  bool calibrateTemperature(const Device& device, ExecutionResult& result);
  bool runTarget(const Device& device, LightingDimension dimension, int percent, ExecutionResult& result);
  bool persistMask(uint8_t mask, SettingsStatus& failure);
  void applyMask(uint8_t mask);
  void invalidateDevice(DeviceId id);
  void latchFault();

  CommandResolver resolver_;
  LightingState lighting_;
  TemperaturePreference temperaturePreference_ = TemperaturePreference::Warm;
  DeviceSettingsStore* store_ = nullptr;
  uint8_t enabledMask_ = kAllDevicesEnabledMask;
  ConfigurationStatus configuration_ = ConfigurationStatus::Ok;
};

}  // namespace wavora
