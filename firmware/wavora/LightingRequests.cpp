#include "LightingRequests.h"

namespace wavora {
namespace {

bool validTarget(LightingDimension dimension, int percent) {
  return (dimension == LightingDimension::Brightness || dimension == LightingDimension::Temperature) &&
    percent >= 0 && percent <= 100;
}

void collectGroupCommand(void* context, const CommandResult& command) {
  auto& group = *static_cast<GroupCommandResult*>(context);
  // CommandService reports at most once per device, or one preflight refusal.
  group.devices[group.count++] = command;
}

CommandResult faultedCommand(const LightingRequest& request) {
  const Device* device = findDeviceById(request.deviceId());
  return {CommandStatus::ConfigurationFault, device, Action::Count, 0, {}};
}

}  // namespace

LightingRequest LightingRequest::individual(DeviceId id, Action action) {
  LightingRequest request;
  request.kind_ = RequestKind::Individual;
  request.device_ = id;
  request.action_ = action;
  return request;
}

LightingRequest LightingRequest::all(Action action) {
  LightingRequest request;
  request.kind_ = RequestKind::All;
  request.action_ = action;
  return request;
}

LightingRequest LightingRequest::calibration(DeviceId id, CalibrationKind kind) {
  LightingRequest request;
  request.kind_ = RequestKind::Calibration;
  request.device_ = id;
  request.calibration_ = kind;
  return request;
}

LightingRequest LightingRequest::target(DeviceId id, LightingDimension dimension, int percent) {
  LightingRequest request;
  request.kind_ = RequestKind::Target;
  request.device_ = id;
  request.dimension_ = dimension;
  request.percent_ = percent;
  return request;
}

LightingRequest LightingRequest::selectedTargets(DeviceSelection selection, LightingDimension dimension, int percent) {
  LightingRequest request;
  request.kind_ = RequestKind::SelectedTargets;
  request.selection_ = selection;
  request.dimension_ = dimension;
  request.percent_ = percent;
  return request;
}

LightingRequest LightingRequest::scene(SceneId id) {
  LightingRequest request;
  request.kind_ = RequestKind::Scene;
  request.scene_ = id;
  return request;
}

LightingRequest LightingRequest::temperature(TemperaturePreference preference, DeviceSelection selection) {
  LightingRequest request;
  request.kind_ = RequestKind::TemperaturePreference;
  request.temperature_ = preference;
  request.selection_ = selection;
  return request;
}

LightingRequest LightingRequest::setEnabled(DeviceId id, bool enabled) {
  LightingRequest request;
  request.kind_ = RequestKind::SetEnabled;
  request.device_ = id;
  request.enabled_ = enabled;
  return request;
}

LightingRequest LightingRequest::recoverSettings() {
  LightingRequest request;
  request.kind_ = RequestKind::RecoverSettings;
  return request;
}

bool LightingRequest::valid() const {
  switch (kind_) {
    case RequestKind::Individual: return findDeviceById(device_) && isValidAction(action_);
    case RequestKind::All: return isValidAction(action_);
    case RequestKind::Calibration:
      return findDeviceById(device_) &&
        (calibration_ == CalibrationKind::Full || calibration_ == CalibrationKind::BrightnessOnly);
    case RequestKind::Target: return findDeviceById(device_) && validTarget(dimension_, percent_);
    case RequestKind::SelectedTargets: return !selection_.empty() && validTarget(dimension_, percent_);
    case RequestKind::Scene: return findScene(scene_) != nullptr;
    case RequestKind::TemperaturePreference:
      return !selection_.empty() && (temperature_ == TemperaturePreference::Warm ||
          temperature_ == TemperaturePreference::Neutral || temperature_ == TemperaturePreference::Cool);
    case RequestKind::SetEnabled: return findDeviceById(device_) != nullptr;
    case RequestKind::RecoverSettings: return true;
    default: return false;
  }
}

bool LightingRequest::sameAs(const LightingRequest& other) const {
  // Factories default unused fields; compare the canonical typed values, never
  // padding or the JSON spelling/order that produced them.
  return kind_ == other.kind_ && device_ == other.device_ && action_ == other.action_ &&
         calibration_ == other.calibration_ && dimension_ == other.dimension_ &&
         selection_ == other.selection_ && scene_ == other.scene_ &&
         temperature_ == other.temperature_ && percent_ == other.percent_ &&
         enabled_ == other.enabled_;
}

const CommandResult* LightingOutcome::individual() const {
  return kind_ == RequestKind::Individual ? &data_.individual : nullptr;
}

const GroupCommandResult* LightingOutcome::group() const {
  return kind_ == RequestKind::All ? &data_.group : nullptr;
}

const ExecutionResult* LightingOutcome::execution() const {
  return kind_ == RequestKind::Calibration || kind_ == RequestKind::Target ? &data_.execution : nullptr;
}

const BatchResult* LightingOutcome::batch() const {
  return kind_ == RequestKind::SelectedTargets || kind_ == RequestKind::TemperaturePreference
    ? &data_.batch : nullptr;
}

const SceneResult* LightingOutcome::scene() const {
  return kind_ == RequestKind::Scene ? &data_.scene : nullptr;
}

const SettingsResult* LightingOutcome::settings() const {
  return kind_ == RequestKind::SetEnabled || kind_ == RequestKind::RecoverSettings ? &data_.settings : nullptr;
}

bool LightingOutcome::succeeded() const {
  if (const auto* result = individual()) return result->status == CommandStatus::Sent;
  if (const auto* result = group()) {
    if (result->count == 0) return false;
    if (result->count == 1 && result->devices[0].status != CommandStatus::Sent &&
        result->devices[0].status != CommandStatus::DeviceDisabled) {
      return false;
    }
    if (result->count != kDeviceCount) return false;
    for (size_t i = 0; i < result->count; ++i) {
      const auto status = result->devices[i].status;
      if (status != CommandStatus::Sent && status != CommandStatus::DeviceDisabled) return false;
    }
    return true;
  }
  if (const auto* result = execution()) {
    return result->status == ExecutionStatus::Completed || result->status == ExecutionStatus::AlreadyAtTarget;
  }
  if (const auto* result = batch()) {
    return result->status == BatchStatus::Completed || result->status == BatchStatus::NoEligibleDevices;
  }
  if (const auto* result = scene()) return result->status == SceneStatus::Completed;
  if (const auto* result = settings()) {
    return result->status == SettingsStatus::Completed || result->status == SettingsStatus::NoOp;
  }
  return false;
}

LightingOutcome executeLightingRequest(CommandService& service, const LightingRequest& request) {
  if (!request.valid()) return {};

  switch (request.kind_) {
    case RequestKind::Individual:
      if (service.configurationFault()) return LightingOutcome(faultedCommand(request));
      return LightingOutcome(service.execute(request.device_, request.action_));
    case RequestKind::All: {
      GroupCommandResult result{};
      service.executeAll(request.action_, collectGroupCommand, &result);
      return LightingOutcome(result);
    }
    case RequestKind::Calibration:
      return LightingOutcome(request.kind_, service.calibrate(request.device_, request.calibration_));
    case RequestKind::Target:
      return LightingOutcome(request.kind_, service.executeTarget(request.device_, request.dimension_, request.percent_));
    case RequestKind::SelectedTargets:
      return LightingOutcome(request.kind_,
                             service.executeSelectedTargets(request.selection_, request.dimension_, request.percent_));
    case RequestKind::Scene:
      return LightingOutcome(service.activateScene(request.scene_));
    case RequestKind::TemperaturePreference:
      return LightingOutcome(request.kind_, service.setTemperaturePreference(request.temperature_, request.selection_));
    case RequestKind::SetEnabled:
      return LightingOutcome(request.kind_, service.setDeviceEnabled(request.device_, request.enabled_));
    case RequestKind::RecoverSettings:
      return LightingOutcome(request.kind_, service.recoverDisabled());
    default: return {};
  }
}

}  // namespace wavora
