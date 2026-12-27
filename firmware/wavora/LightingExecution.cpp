#include "CommandService.h"

#include <Arduino.h>

namespace wavora {
namespace {

// Restrict execution to the measured device families, even if a future
// registry entry can be represented by the more general percentage planner.
constexpr uint8_t kMaxAdjustmentSteps = 10;
constexpr unsigned long kLightingInterCommandDelayMs = 150;

bool validStepCount(uint8_t levels) {
  return levels >= 2 && levels - 1 <= kMaxAdjustmentSteps;
}

bool validTemperaturePreference(TemperaturePreference temperature) {
  return temperature == TemperaturePreference::Warm || temperature == TemperaturePreference::Neutral ||
    temperature == TemperaturePreference::Cool;
}

bool sendStep(CommandService& service, DeviceId id, Action action, ExecutionResult& result) {
  if (result.sentCount != 0) delay(kLightingInterCommandDelayMs);
  result.lastCommand = service.execute(id, action);
  if (result.lastCommand.status != CommandStatus::Sent) {
    result.status = ExecutionStatus::CommandFailed;
    return false;
  }
  ++result.sentCount;
  return true;
}

ExecutionResult rejected(PlanStatus reason) {
  return {ExecutionStatus::Rejected, reason, 0, {}};
}

LightingPlan planExecutableTarget(const DeviceCapabilities& caps, const EstimatedLightingState& estimate,
                                  LightingDimension dimension, int percent) {
  const LightingPlan plan = planLightingTarget(caps, estimate, dimension, percent);
  if (plan.status == PlanStatus::Ready) {
    const uint8_t levels = dimension == LightingDimension::Brightness
      ? caps.brightnessLevels : caps.temperatureLevels;
    if (!validStepCount(levels) || plan.commandCount > kMaxAdjustmentSteps) {
      return {PlanStatus::InvalidRequest, kUnknownNativeLevel, Action::Count, 0};
    }
  }
  return plan;
}

}  // namespace

ExecutionResult CommandService::calibrate(DeviceId id, CalibrationKind kind) {
  const Device* device = findDeviceById(id);
  if (device == nullptr) return {ExecutionStatus::UnknownDevice, PlanStatus::InvalidRequest, 0, {}};
  if (configurationFault()) return {ExecutionStatus::ConfigurationFault, PlanStatus::InvalidRequest, 0, {}};
  if (!deviceEnabled(id)) return {ExecutionStatus::DeviceDisabled, PlanStatus::InvalidRequest, 0, {}};
  if (kind != CalibrationKind::Full && kind != CalibrationKind::BrightnessOnly) {
    return rejected(PlanStatus::InvalidRequest);
  }
  const bool full = kind == CalibrationKind::Full;
  const auto& caps = device->capabilities;
  if (!caps.relativeBrightness || (full && !caps.relativeTemperature)) {
    return rejected(PlanStatus::UnsupportedCapability);
  }
  if (!validStepCount(caps.brightnessLevels) || (full && !validStepCount(caps.temperatureLevels))) {
    return rejected(PlanStatus::InvalidRequest);
  }
  const auto& estimate = *estimatedState(id);
  if (estimate.power != EstimatedPower::On) return rejected(PlanStatus::DeviceNotEstimatedOn);
  if (!full && estimate.mode != EstimatedMode::Normal) {
    return rejected(PlanStatus::NormalModeNotEstablished);
  }

  ExecutionResult result{ExecutionStatus::Completed, PlanStatus::Ready, 0, {}};
  if (full && !calibrateTemperature(*device, result)) return result;
  calibrateEndpoint(id, Action::Dimmer, caps.brightnessLevels - 1, result);
  return result;
}

bool CommandService::calibrateTemperature(const Device& device, ExecutionResult& result) {
  const auto id = device.id;
  const auto& caps = device.capabilities;
  if (estimatedState(id)->mode != EstimatedMode::Normal) {
    const Action enter = caps.temperatureCycle == TemperatureCycle::Native ? Action::Cycle : Action::Warmer;
    if (!sendStep(*this, id, enter, result)) return false;
  }
  return calibrateEndpoint(id, Action::Warmer, caps.temperatureLevels - 1, result);
}

bool CommandService::calibrateEndpoint(DeviceId id, Action action, uint8_t steps, ExecutionResult& result) {
  for (uint8_t step = 0; step < steps; ++step) {
    const auto& estimate = *estimatedState(id);
    if (estimate.power != EstimatedPower::On || estimate.mode != EstimatedMode::Normal) {
      result.status = ExecutionStatus::StateChanged;
      return false;
    }
    if (!sendStep(*this, id, action, result)) return false;
    // A successful first send starts a new baseline. Until all required
    // sends have completed, an earlier estimate cannot certify this endpoint.
    lighting_.updateCalibrationLevel(id, action, step + 1 == steps);
  }
  return true;
}

ExecutionResult CommandService::executeTarget(DeviceId id, LightingDimension dimension, int percent) {
  const Device* device = findDeviceById(id);
  if (device == nullptr) return {ExecutionStatus::UnknownDevice, PlanStatus::InvalidRequest, 0, {}};
  if (configurationFault()) return {ExecutionStatus::ConfigurationFault, PlanStatus::InvalidRequest, 0, {}};
  if (!deviceEnabled(id)) return {ExecutionStatus::DeviceDisabled, PlanStatus::InvalidRequest, 0, {}};
  ExecutionResult result{ExecutionStatus::Completed, PlanStatus::Ready, 0, {}};
  if (runTarget(*device, dimension, percent, result) && result.sentCount == 0) {
    result.status = ExecutionStatus::AlreadyAtTarget;
    result.refusal = PlanStatus::AlreadyAtTarget;
  }
  return result;
}

bool CommandService::runTarget(const Device& device, LightingDimension dimension, int percent,
                               ExecutionResult& result) {
  const auto id = device.id;
  const auto& caps = device.capabilities;
  const LightingPlan initial = planExecutableTarget(caps, *estimatedState(id), dimension, percent);
  if (initial.status == PlanStatus::AlreadyAtTarget) return true;
  if (initial.status != PlanStatus::Ready) {
    result.status = ExecutionStatus::Rejected;
    result.refusal = initial.status;
    return false;
  }
  LightingPlan current = initial;
  for (uint8_t remaining = initial.commandCount; remaining > 0; --remaining) {
    if (current.status != PlanStatus::Ready || current.action != initial.action ||
        current.commandCount != remaining) {
      result.status = ExecutionStatus::StateChanged;
      return false;
    }
    if (!sendStep(*this, id, current.action, result)) return false;
    current = planLightingTarget(caps, *estimatedState(id), dimension, percent);
  }
  if (current.status != PlanStatus::AlreadyAtTarget) result.status = ExecutionStatus::StateChanged;
  return current.status == PlanStatus::AlreadyAtTarget;
}

BatchResult CommandService::executeSelectedTargets(DeviceSelection selection, LightingDimension dimension, int percent) {
  BatchResult batch{};
  batch.status = BatchStatus::InvalidRequest;
  if (selection.empty() || (dimension != LightingDimension::Brightness && dimension != LightingDimension::Temperature) ||
      percent < 0 || percent > 100) return batch;
  if (configurationFault()) {
    batch.status = BatchStatus::ConfigurationFault;
    return batch;
  }

  bool eligible = false;
  bool rejectedPlan = false;
  for (const Device& device : kDevices) {
    if (!selection.contains(device.id)) continue;
    auto& result = batch.devices[batch.count++];
    result.id = device.id;
    result.status = BatchDeviceStatus::NotAttempted;
    if (!deviceEnabled(device.id)) {
      result.status = BatchDeviceStatus::SkippedDisabled;
      continue;
    }
    const auto& estimate = *estimatedState(device.id);
    if (estimate.power == EstimatedPower::Off) {
      result.status = BatchDeviceStatus::SkippedOff;
      continue;
    }
    if (estimate.power != EstimatedPower::On) {
      result.status = BatchDeviceStatus::SkippedUnknownPower;
      continue;
    }

    eligible = true;
    const auto plan = planExecutableTarget(device.capabilities, estimate, dimension, percent);
    if (plan.status == PlanStatus::AlreadyAtTarget) {
      result.status = BatchDeviceStatus::AlreadyAtTarget;
    } else if (plan.status != PlanStatus::Ready) {
      result.status = BatchDeviceStatus::Rejected;
      result.target = rejected(plan.status);
      rejectedPlan = true;
    }
  }

  if (!eligible || rejectedPlan) {
    batch.status = rejectedPlan ? BatchStatus::PreflightRejected : BatchStatus::NoEligibleDevices;
    return batch;
  }

  bool priorSent = false;
  for (size_t i = 0; i < batch.count; ++i) {
    auto& result = batch.devices[i];
    if (result.status != BatchDeviceStatus::NotAttempted) continue;
    if (priorSent) delay(kLightingInterCommandDelayMs);
    result.target = executeTarget(result.id, dimension, percent);
    if (result.target.status == ExecutionStatus::Completed) {
      result.status = BatchDeviceStatus::Completed;
      priorSent = true;
    } else if (result.target.status == ExecutionStatus::AlreadyAtTarget) {
      result.status = BatchDeviceStatus::AlreadyAtTarget;
    } else {
      result.status = BatchDeviceStatus::Failed;
      batch.status = BatchStatus::Interrupted;
      return batch;
    }
  }
  batch.status = BatchStatus::Completed;
  return batch;
}

BatchResult CommandService::setTemperaturePreference(TemperaturePreference temperature, DeviceSelection selection) {
  BatchResult batch{};
  batch.status = BatchStatus::InvalidRequest;
  if (!validTemperaturePreference(temperature) || selection.empty()) return batch;
  if (configurationFault()) {
    batch.status = BatchStatus::ConfigurationFault;
    return batch;
  }

  const auto percent = static_cast<uint8_t>(temperature);
  struct BrightnessSnapshot {
    uint8_t native;
    uint8_t percent;
  };
  BrightnessSnapshot brightness[kDeviceCount]{};
  bool eligible = false;
  bool refused = false;
  for (const auto& device : kDevices) {
    if (!selection.contains(device.id)) continue;
    const size_t i = batch.count++;
    auto& item = batch.devices[i];
    item.id = device.id;
    item.status = BatchDeviceStatus::NotAttempted;
    if (!deviceEnabled(device.id)) {
      item.status = BatchDeviceStatus::SkippedDisabled;
      continue;
    }
    const auto& estimate = *estimatedState(device.id);
    if (estimate.power != EstimatedPower::On) {
      item.status = estimate.power == EstimatedPower::Off
        ? BatchDeviceStatus::SkippedOff : BatchDeviceStatus::SkippedUnknownPower;
      continue;
    }

    eligible = true;
    const auto& caps = device.capabilities;
    const auto plan = planExecutableTarget(caps, estimate, LightingDimension::Temperature, percent);
    if (plan.status == PlanStatus::AlreadyAtTarget) {
      item.status = BatchDeviceStatus::AlreadyAtTarget;
      continue;
    }

    PlanStatus status = plan.status;
    if (status == PlanStatus::Ready) {
      // Capture the native level before any transmission. Verify that the
      // existing normalized executor can target that exact native index.
      auto& snapshot = brightness[i];
      snapshot.native = estimate.brightness;
      uint8_t roundTrip;
      if (!caps.relativeBrightness) {
        status = PlanStatus::UnsupportedCapability;
      } else if (!validStepCount(caps.brightnessLevels)) {
        status = PlanStatus::InvalidRequest;
      } else if (!nativeLevelToPercent(snapshot.native, caps.brightnessLevels, snapshot.percent)) {
        status = PlanStatus::UnknownCurrentLevel;
      } else if (!percentToNativeLevel(snapshot.percent, caps.brightnessLevels, roundTrip) ||
                 roundTrip != snapshot.native) {
        status = PlanStatus::InvalidRequest;
      } else if (resolver_.prepare(device, plan.action).status != PrepareStatus::Ready ||
                 resolver_.prepare(device, Action::Dimmer).status != PrepareStatus::Ready ||
                 (snapshot.native != 0 && resolver_.prepare(device, Action::Brighter).status != PrepareStatus::Ready)) {
        status = PlanStatus::UnsupportedCapability;
      }
    }
    if (status != PlanStatus::Ready) {
      item.status = BatchDeviceStatus::Rejected;
      item.target = rejected(status);
      refused = true;
    }
  }
  if (refused) {
    batch.status = BatchStatus::PreflightRejected;
    return batch;
  }

  bool priorSent = false;
  for (size_t i = 0; i < batch.count; ++i) {
    auto& item = batch.devices[i];
    if (item.status != BatchDeviceStatus::NotAttempted) continue;
    const auto& device = *findDeviceById(item.id);
    auto& execution = item.target;
    execution = {ExecutionStatus::Completed, PlanStatus::Ready, 0, {}};
    if (priorSent) delay(kLightingInterCommandDelayMs);
    // Both phases use one counter so pacing and failure reporting carry across phases.
    if (!runTarget(device, LightingDimension::Temperature, percent, execution) ||
        (estimatedState(item.id)->brightness >= device.capabilities.brightnessLevels &&
         !calibrateEndpoint(item.id, Action::Dimmer, device.capabilities.brightnessLevels - 1, execution)) ||
        !runTarget(device, LightingDimension::Brightness, brightness[i].percent, execution)) {
      item.status = BatchDeviceStatus::Failed;
      batch.status = BatchStatus::Interrupted;
      return batch;
    }
    item.status = BatchDeviceStatus::Completed;
    priorSent = priorSent || execution.sentCount != 0;
  }
  temperaturePreference_ = temperature;
  batch.status = eligible ? BatchStatus::Completed : BatchStatus::NoEligibleDevices;
  return batch;
}

SceneResult CommandService::activateScene(SceneId id, TemperaturePreference temperature) {
  SceneResult result{};
  result.status = SceneStatus::InvalidRequest;
  const Scene* scene = findScene(id);
  if (scene == nullptr || !validTemperaturePreference(temperature)) return result;
  if (configurationFault()) {
    result.status = SceneStatus::ConfigurationFault;
    return result;
  }
  const auto percent = static_cast<uint8_t>(temperature);
  uint8_t brightnessIndices[kDeviceCount]{};
  uint8_t temperatureIndices[kDeviceCount]{};

  // Validate included targets and any command the sequence could need before sending.
  // Omitted devices are not inspected and receive no result entries.
  result.count = 0;
  for (size_t i = 0; i < kDeviceCount; ++i) {
    const Device& device = kDevices[i];
    const auto& target = scene->targets[static_cast<size_t>(device.id)];
    if (!target.included) continue;
    result.devices[result.count++] = {device.id, SceneDeviceStatus::NotAttempted,
                                      {ExecutionStatus::Completed, PlanStatus::Ready, 0, {}}};
    if (!deviceEnabled(device.id)) {
      result.devices[result.count - 1].status = SceneDeviceStatus::Disabled;
      continue;
    }
    const auto ready = [&](Action action) { return resolver_.prepare(device, action).status == PrepareStatus::Ready; };
    if (!target.on) {
      if (!ready(Action::Off)) return result;
      continue;
    }
    const auto& caps = device.capabilities;
    if (!caps.relativeBrightness || !caps.relativeTemperature ||
        !validStepCount(caps.brightnessLevels) || !validStepCount(caps.temperatureLevels) ||
        !percentToNativeLevel(target.brightnessPercent, caps.brightnessLevels, brightnessIndices[i]) ||
        !percentToNativeLevel(percent, caps.temperatureLevels, temperatureIndices[i]) ||
        !ready(Action::On) || !ready(Action::Warmer) || !ready(Action::Cooler) ||
        !ready(Action::Dimmer) || !ready(Action::Brighter) ||
        (caps.temperatureCycle == TemperatureCycle::Native && !ready(Action::Cycle))) return result;
  }

  bool priorSent = false;
  size_t slot = 0;
  for (size_t i = 0; i < kDeviceCount; ++i) {
    const Device& device = kDevices[i];
    const auto& target = scene->targets[static_cast<size_t>(device.id)];
    if (!target.included) continue;
    auto& item = result.devices[slot++];
    if (item.status == SceneDeviceStatus::Disabled) continue;
    // The state store is fixed-size; this view reflects each successful send.
    const auto& estimate = *estimatedState(device.id);
    if (target.on ? estimate.power == EstimatedPower::On && estimate.mode == EstimatedMode::Normal &&
                    estimate.brightness == brightnessIndices[i] && estimate.temperature == temperatureIndices[i]
                  : estimate.power == EstimatedPower::Off) {
      item.status = SceneDeviceStatus::Skipped;
      continue;
    }
    if (priorSent) delay(kLightingInterCommandDelayMs);
    auto& execution = item.execution;
    const bool completed = [&]() {
      if (!target.on) return sendStep(*this, device.id, Action::Off, execution);
      if (estimate.power != EstimatedPower::On && !sendStep(*this, device.id, Action::On, execution)) return false;
      if ((estimate.mode != EstimatedMode::Normal || estimate.temperature >= device.capabilities.temperatureLevels) &&
          !calibrateTemperature(device, execution)) return false;
      if (!runTarget(device, LightingDimension::Temperature, percent, execution)) return false;
      if (estimate.brightness >= device.capabilities.brightnessLevels &&
          !calibrateEndpoint(device.id, Action::Dimmer, device.capabilities.brightnessLevels - 1, execution)) return false;
      return runTarget(device, LightingDimension::Brightness, target.brightnessPercent, execution);
    }();
    item.status = completed ? SceneDeviceStatus::Completed : SceneDeviceStatus::Failed;
    if (!completed) {
      result.status = SceneStatus::Interrupted;
      return result;
    }
    priorSent = priorSent || execution.sentCount != 0;
  }
  result.status = SceneStatus::Completed;
  return result;
}

}  // namespace wavora
