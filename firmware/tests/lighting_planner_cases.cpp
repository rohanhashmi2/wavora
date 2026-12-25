#include <cassert>
#include <climits>
#include <cstdio>
#include <initializer_list>

#include "LightingPlanner.h"

using namespace wavora;

namespace {

bool sameState(const EstimatedLightingState& before, const EstimatedLightingState& after) {
  return before.power == after.power && before.mode == after.mode &&
    before.brightness == after.brightness && before.temperature == after.temperature;
}

void assertNoAction(const LightingPlan& plan, PlanStatus status, uint8_t target = kUnknownNativeLevel) {
  assert(plan.status == status && plan.targetLevel == target);
  assert(plan.action == Action::Count && plan.commandCount == 0);
}

void checkMapping(int count) {
  const int span = count - 1;
  uint8_t previous = 0;
  for (int p = 0; p <= 100; ++p) {
    uint8_t level = kUnknownNativeLevel;
    assert(percentToNativeLevel(p, count, level));
    assert(level >= previous && level <= span);
    const int error = level * 100 - p * span;
    assert(error > -50 && error <= 50);  // Half ties choose the higher index.
    if (p == 0) assert(level == 0);
    if (p == 100) assert(level == span);
    previous = level;
  }
  previous = 0;
  for (int level = 0; level < count; ++level) {
    uint8_t percent = kUnknownNativeLevel;
    assert(nativeLevelToPercent(level, count, percent));
    const int error = percent * span - level * 100;
    assert(2 * error > -span && 2 * error <= span);
    assert(percent >= previous && percent <= 100);
    if (level == 0) assert(percent == 0);
    if (level == span) assert(percent == 100);
    uint8_t roundTrip = kUnknownNativeLevel;
    assert(percentToNativeLevel(percent, count, roundTrip) && roundTrip == level);
    previous = percent;
  }
}

void checkInvalidMapping() {
  uint8_t value = 42;
  for (const int count : {INT_MIN, -1, 0, 1, 256, INT_MAX}) {
    assert(!percentToNativeLevel(50, count, value) && value == 42);
    assert(!nativeLevelToPercent(0, count, value) && value == 42);
  }
  for (const int percent : {INT_MIN, -1, 101, INT_MAX}) {
    assert(!percentToNativeLevel(percent, 7, value) && value == 42);
  }
  for (const int level : {INT_MIN, -1, 7, 255, INT_MAX}) {
    assert(!nativeLevelToPercent(level, 7, value) && value == 42);
  }
  assert(percentToNativeLevel(25, 7, value) && value == 2);
  assert(percentToNativeLevel(25, 11, value) && value == 3);
  assert(nativeLevelToPercent(1, 9, value) && value == 13);  // 12.5 rounds up.
  assert(percentToNativeLevel(100, 255, value) && value == 254);
  assert(nativeLevelToPercent(254, 255, value) && value == 100);
  assert(!nativeLevelToPercent(255, 255, value) && value == 100);
}

void checkPlans(const DeviceCapabilities& caps, LightingDimension dimension) {
  const bool brightness = dimension == LightingDimension::Brightness;
  const int count = brightness ? caps.brightnessLevels : caps.temperatureLevels;
  EstimatedLightingState estimate;
  estimate.power = EstimatedPower::On;
  estimate.mode = EstimatedMode::Normal;
  for (int current = 0; current < count; ++current) {
    // Leave the other dimension unknown to prove it is not required.
    (brightness ? estimate.brightness : estimate.temperature) = static_cast<uint8_t>(current);
    const auto before = estimate;
    for (int p = 0; p <= 100; ++p) {
      uint8_t target = kUnknownNativeLevel;
      assert(percentToNativeLevel(p, count, target));
      const auto plan = planLightingTarget(caps, estimate, dimension, p);
      assert(sameState(before, estimate));
      const int delta = target - current;
      if (delta == 0) {
        assertNoAction(plan, PlanStatus::AlreadyAtTarget, target);
      } else {
        assert(plan.status == PlanStatus::Ready && plan.targetLevel == target);
        assert(plan.commandCount > 0 && plan.commandCount <= count - 1);
        assert(plan.commandCount == (delta > 0 ? delta : -delta));
        if (brightness) {
          assert(plan.action == (delta > 0 ? Action::Brighter : Action::Dimmer));
        } else {
          assert(plan.action == (delta > 0 ? Action::Cooler : Action::Warmer));
        }
      }
    }
  }
}

void checkBlockedPlans(DeviceCapabilities caps) {
  using Dimension = LightingDimension;
  EstimatedLightingState estimate;
  assertNoAction(planLightingTarget(caps, estimate, Dimension::Brightness, 0),
                 PlanStatus::DeviceNotEstimatedOn, 0);
  estimate.power = EstimatedPower::Off;
  estimate.brightness = 0;
  estimate.mode = EstimatedMode::Normal;
  assertNoAction(planLightingTarget(caps, estimate, Dimension::Brightness, 0),
                 PlanStatus::DeviceNotEstimatedOn, 0);  // Equality does not bypass the power gate.
  estimate.power = EstimatedPower::On;
  for (const auto mode : {EstimatedMode::Unknown, EstimatedMode::Night}) {
    estimate.mode = mode;
    assertNoAction(planLightingTarget(caps, estimate, Dimension::Brightness, 0),
                   PlanStatus::NormalModeNotEstablished, 0);
  }
  estimate.mode = EstimatedMode::Normal;
  assertNoAction(planLightingTarget(caps, estimate, Dimension::Temperature, 50),
                 PlanStatus::UnknownCurrentLevel, (caps.temperatureLevels - 1) / 2);
  estimate.brightness = caps.brightnessLevels;
  assertNoAction(planLightingTarget(caps, estimate, Dimension::Brightness, 0),
                 PlanStatus::UnknownCurrentLevel, 0);
  assertNoAction(planLightingTarget(caps, estimate, static_cast<Dimension>(255), 50),
                 PlanStatus::InvalidRequest);
  for (const int percent : {-1, 101}) {
    assertNoAction(planLightingTarget(caps, estimate, Dimension::Brightness, percent),
                   PlanStatus::InvalidRequest);
  }

  estimate.brightness = estimate.temperature = 0;
  caps.relativeBrightness = false;
  assertNoAction(planLightingTarget(caps, estimate, Dimension::Brightness, 0),
                 PlanStatus::UnsupportedCapability);
  assert(planLightingTarget(caps, estimate, Dimension::Temperature, 100).status == PlanStatus::Ready);
  caps.relativeBrightness = true;
  caps.relativeTemperature = false;
  assertNoAction(planLightingTarget(caps, estimate, Dimension::Temperature, 0),
                 PlanStatus::UnsupportedCapability);
  assert(planLightingTarget(caps, estimate, Dimension::Brightness, 100).status == PlanStatus::Ready);

  caps.relativeTemperature = true;
  caps.temperatureLevels = 1;
  assertNoAction(planLightingTarget(caps, estimate, Dimension::Temperature, 50),
                 PlanStatus::InvalidRequest);
  caps.brightnessLevels = 0;
  assertNoAction(planLightingTarget(caps, estimate, Dimension::Brightness, 50),
                 PlanStatus::InvalidRequest);
}

}  // namespace

int main() {
  for (const Device& device : kDevices) {
    const auto& caps = device.capabilities;
    checkMapping(caps.brightnessLevels);
    checkMapping(caps.temperatureLevels);
    checkPlans(caps, LightingDimension::Brightness);
    checkPlans(caps, LightingDimension::Temperature);
    checkBlockedPlans(caps);
  }
  checkInvalidMapping();
  // Unequal counts catch accidental reuse of the other dimension's range.
  DeviceCapabilities mixed = kDevices[0].capabilities;
  mixed.temperatureLevels = kDevices[3].capabilities.temperatureLevels;
  checkPlans(mixed, LightingDimension::Brightness);
  checkPlans(mixed, LightingDimension::Temperature);
  std::puts("Lighting planner checks passed: all 101 percentages, 7/11-level round trips, directions, bounds and refusals");
}
