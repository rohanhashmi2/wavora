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
  if (full && estimate.mode != EstimatedMode::Normal) {
    const Action enter = caps.temperatureCycle == TemperatureCycle::Native ? Action::Cycle : Action::Warmer;
    if (!sendStep(*this, id, enter, result)) return result;
  }
  if (full && !calibrateEndpoint(id, Action::Warmer, caps.temperatureLevels - 1, result)) return result;
  calibrateEndpoint(id, Action::Dimmer, caps.brightnessLevels - 1, result);
  return result;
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
  const auto& caps = device->capabilities;
  const LightingPlan initial = planExecutableTarget(caps, *estimatedState(id), dimension, percent);
  if (initial.status == PlanStatus::AlreadyAtTarget) {
    return {ExecutionStatus::AlreadyAtTarget, initial.status, 0, {}};
  }
  if (initial.status != PlanStatus::Ready) return rejected(initial.status);
  ExecutionResult result{ExecutionStatus::Completed, PlanStatus::Ready, 0, {}};
  LightingPlan current = initial;
  for (uint8_t remaining = initial.commandCount; remaining > 0; --remaining) {
    if (current.status != PlanStatus::Ready || current.action != initial.action ||
        current.commandCount != remaining) {
      result.status = ExecutionStatus::StateChanged;
      return result;
    }
    if (!sendStep(*this, id, current.action, result)) return result;
    current = planLightingTarget(caps, *estimatedState(id), dimension, percent);
  }
  if (current.status != PlanStatus::AlreadyAtTarget) result.status = ExecutionStatus::StateChanged;
  return result;
}

BatchResult CommandService::executeSelectedTargets(DeviceSelection selection, LightingDimension dimension, int percent) {
  BatchResult batch{};
  batch.status = BatchStatus::InvalidRequest;
  if (selection.empty() || (dimension != LightingDimension::Brightness && dimension != LightingDimension::Temperature) ||
      percent < 0 || percent > 100) return batch;

  bool eligible = false;
  bool rejectedPlan = false;
  for (const Device& device : kDevices) {
    if (!selection.contains(device.id)) continue;
    auto& result = batch.devices[batch.count++];
    result.id = device.id;
    result.status = BatchDeviceStatus::NotAttempted;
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

}  // namespace wavora
