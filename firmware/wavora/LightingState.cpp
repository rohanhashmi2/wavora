#include "LightingState.h"

namespace wavora {
namespace {

uint8_t step(uint8_t level, uint8_t count, bool increase) {
  if (level >= count) return kUnknownNativeLevel;
  if (increase) return level + 1 < count ? level + 1 : level;
  return level > 0 ? level - 1 : level;
}

}  // namespace

EstimatedLightingState nextLightingState(EstimatedLightingState prior, const Device& device,
                                        Action action, RadioOutcome outcome) {
  if (!isValidAction(action)) return prior;
  if (outcome == RadioOutcome::Uncertain) return {};
  if (outcome != RadioOutcome::Sent) return prior;

  const bool on = prior.power == EstimatedPower::On;
  const bool normal = on && prior.mode == EstimatedMode::Normal;
  const DeviceCapabilities& caps = device.capabilities;
  switch (action) {
    case Action::On:
    case Action::Off: {
      // Power is explicit; retention of brightness, temperature and mode is not verified.
      EstimatedLightingState state;
      state.power = action == Action::On ? EstimatedPower::On : EstimatedPower::Off;
      return state;
    }
    case Action::Brighter:
    case Action::Dimmer:
      if (caps.relativeBrightness) {
        prior.brightness = normal ? step(prior.brightness, caps.brightnessLevels,
                                         action == Action::Brighter) : kUnknownNativeLevel;
      }
      break;
    case Action::Warmer:
    case Action::Cooler:
      if (caps.relativeTemperature) {
        const bool knownBrightness = prior.brightness < caps.brightnessLevels;
        const bool knownTemperature = prior.temperature < caps.temperatureLevels;
        prior.temperature = normal ? step(prior.temperature, caps.temperatureLevels,
                                          action == Action::Cooler) : kUnknownNativeLevel;
        // Owner-tested normal-mode relative steps kept the counted dimmer
        // position. Preserve only a known brightness with a known temperature;
        // never promote an unknown brightness to a known estimate.
        if (!(normal && knownBrightness && knownTemperature)) {
          prior.brightness = kUnknownNativeLevel;
        }
        // A temperature adjustment exits strip night mode on a lit strip.
        prior.mode = on && (normal || device.id == DeviceId::Light04)
          ? EstimatedMode::Normal : EstimatedMode::Unknown;
      }
      break;
    case Action::Cycle:
      // Neither a native mode nor a nominal strip preset gives a native index.
      prior.brightness = kUnknownNativeLevel;
      prior.temperature = kUnknownNativeLevel;
      // Owner-observed native floor-lamp cycling exits night mode.
      prior.mode = on && caps.temperatureCycle == TemperatureCycle::Native
        ? EstimatedMode::Normal : EstimatedMode::Unknown;
      break;
    case Action::Night:
      if (caps.nightMode) {
        prior.brightness = kUnknownNativeLevel;
        prior.temperature = kUnknownNativeLevel;
        prior.mode = on ? EstimatedMode::Night : EstimatedMode::Unknown;
      }
      break;
    case Action::Count:
      break;
  }
  return prior;
}

const EstimatedLightingState* LightingState::find(DeviceId id) const {
  const auto index = static_cast<size_t>(id);
  return index < kDeviceCount && findDeviceById(id) ? &estimates_[index] : nullptr;
}

void LightingState::observe(DeviceId id, Action action, RadioOutcome outcome) {
  const auto index = static_cast<size_t>(id);
  if (index >= kDeviceCount) return;
  const Device* device = findDeviceById(id);
  if (device != nullptr) {
    estimates_[index] = nextLightingState(estimates_[index], *device, action, outcome);
  }
}

void LightingState::invalidate(DeviceId id) {
  const auto index = static_cast<size_t>(id);
  if (index >= kDeviceCount || findDeviceById(id) == nullptr) return;
  estimates_[index] = {};
}

void LightingState::updateCalibrationLevel(DeviceId id, Action towardEndpoint, bool complete) {
  // Private to CommandService, which has already validated this registry ID and phase.
  auto& state = estimates_[static_cast<size_t>(id)];
  const uint8_t level = complete ? 0 : kUnknownNativeLevel;
  if (towardEndpoint == Action::Warmer) {
    state.temperature = level;
  } else if (towardEndpoint == Action::Dimmer) {
    state.brightness = level;
  }
}

}  // namespace wavora
