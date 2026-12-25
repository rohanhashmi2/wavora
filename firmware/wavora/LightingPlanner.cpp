#include "LightingPlanner.h"

namespace wavora {
namespace {

bool validLevelCount(int count) {
  // One level cannot represent both normalization endpoints. 255 is reserved
  // as an unknown index, so the largest possible valid index is 254.
  return count >= 2 && count <= kUnknownNativeLevel;
}

LightingPlan noAction(PlanStatus status, uint8_t target = kUnknownNativeLevel) {
  return {status, target, Action::Count, 0};
}

}  // namespace

bool percentToNativeLevel(int percent, int levelCount, uint8_t& level) {
  if (percent < 0 || percent > 100 || !validLevelCount(levelCount)) return false;
  level = static_cast<uint8_t>((percent * (levelCount - 1) + 50) / 100);
  return true;
}

bool nativeLevelToPercent(int level, int levelCount, uint8_t& percent) {
  if (!validLevelCount(levelCount) || level < 0 || level >= levelCount) return false;
  const int span = levelCount - 1;
  percent = static_cast<uint8_t>((100 * level + span / 2) / span);
  return true;
}

LightingPlan planLightingTarget(const DeviceCapabilities& capabilities,
                               const EstimatedLightingState& estimate,
                               LightingDimension dimension, int targetPercent) {
  if (dimension != LightingDimension::Brightness && dimension != LightingDimension::Temperature) {
    return noAction(PlanStatus::InvalidRequest);
  }
  const bool brightness = dimension == LightingDimension::Brightness;
  const int count = brightness ? capabilities.brightnessLevels : capabilities.temperatureLevels;
  uint8_t target;
  if (!percentToNativeLevel(targetPercent, count, target)) return noAction(PlanStatus::InvalidRequest);
  const bool supported = brightness ? capabilities.relativeBrightness : capabilities.relativeTemperature;
  if (!supported) return noAction(PlanStatus::UnsupportedCapability);
  if (estimate.power != EstimatedPower::On) return noAction(PlanStatus::DeviceNotEstimatedOn, target);
  if (estimate.mode != EstimatedMode::Normal) return noAction(PlanStatus::NormalModeNotEstablished, target);

  const int current = brightness ? estimate.brightness : estimate.temperature;
  if (current >= count) return noAction(PlanStatus::UnknownCurrentLevel, target);
  const int delta = target - current;
  if (delta == 0) return noAction(PlanStatus::AlreadyAtTarget, target);
  const Action action = brightness
    ? (delta > 0 ? Action::Brighter : Action::Dimmer)
    : (delta > 0 ? Action::Cooler : Action::Warmer);
  return {PlanStatus::Ready, target, action, static_cast<uint8_t>(delta > 0 ? delta : -delta)};
}

}  // namespace wavora
