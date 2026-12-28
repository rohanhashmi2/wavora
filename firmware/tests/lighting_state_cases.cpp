#include <cassert>
#include <cstdio>
#include <cstring>

#include "LightingState.h"

using namespace wavora;

namespace {

bool same(EstimatedLightingState a, EstimatedLightingState b) {
  return a.power == b.power && a.mode == b.mode &&
    a.brightness == b.brightness && a.temperature == b.temperature;
}

void registryAndState() {
  LightingState state;
  const DeviceId order[] = {DeviceId::Light01, DeviceId::Light02, DeviceId::Light03, DeviceId::Light04};
  const char* keys[] = {"light-01", "light-02", "light-03", "light-04"};
  const uint16_t addresses[] = {0x98CA, 0x9E0C, 0x08C5, 0xBE5C};
  const unsigned int gaps[] = {8420, 8400, 8080, 12200};
  static_assert(kDeviceCount == sizeof(order) / sizeof(order[0]), "Initial household has four RF bindings");
  for (size_t i = 0; i < kDeviceCount; ++i) {
    const auto& device = kDevices[i];
    assert(device.id == order[i] && static_cast<size_t>(device.id) == i && device.serialKey == "1234"[i]);
    assert(std::strcmp(deviceKey(device.id), keys[i]) == 0);
    assert(device.address == addresses[i] && device.frameGapUs == gaps[i]);
    assert(device.frequencyHz == (i == 3 ? 434025000u : 433925000u));
    assert(device.protocol == (i == 3 ? RfProtocol::StripOok : RfProtocol::FloorOok));
    assert(findDeviceById(device.id) == &device);
    assert(findDeviceBySerialKey(device.serialKey) == &device);
    assert(state.find(device.id) && same(*state.find(device.id), {}));
    const auto& caps = device.capabilities;
    const bool strip = device.id == DeviceId::Light04;
    assert(caps.brightnessLevels == (strip ? 11 : 7));
    assert(caps.temperatureLevels == (strip ? 11 : 7));
    assert(caps.relativeBrightness && caps.relativeTemperature && caps.nightMode);
    assert(caps.temperatureCycle == (strip ? TemperatureCycle::SoftwarePresets : TemperatureCycle::Native));
    assert(caps.temperaturePresetCount == (strip ? 3u : 0u));
    assert((caps.temperaturePresets != nullptr) == strip);
  }
  const auto* presets = findDeviceById(DeviceId::Light04)->capabilities.temperaturePresets;
  assert(presets[0].nominalKelvin == 2700 && presets[0].command == 0x07);
  assert(presets[1].nominalKelvin == 4000 && presets[1].command == 0x09);
  assert(presets[2].nominalKelvin == 6500 && presets[2].command == 0x0C);

  state.observe(DeviceId::Light01, Action::On, RadioOutcome::Sent);
  state.observe(DeviceId::Light02, Action::Off, RadioOutcome::Sent);
  state.observe(DeviceId::Light04, Action::Warmer, RadioOutcome::Sent);
  const auto invalid = static_cast<DeviceId>(255);
  assert(findDeviceById(invalid) == nullptr && state.find(invalid) == nullptr);
  state.observe(invalid, Action::Night, RadioOutcome::Uncertain);
  state.observe(DeviceId::Light01, Action::Count, RadioOutcome::Uncertain);
  state.observe(DeviceId::Light01, static_cast<Action>(255), RadioOutcome::Sent);
  assert(state.find(DeviceId::Light01)->power == EstimatedPower::On);
  assert(state.find(DeviceId::Light02)->power == EstimatedPower::Off);
  assert(same(*state.find(DeviceId::Light03), {}));
  assert(same(*state.find(DeviceId::Light04), {}));
}

void relativeLevels(const Device& device) {
  const auto sent = RadioOutcome::Sent;
  EstimatedLightingState fixture;
  fixture.power = EstimatedPower::On;
  fixture.mode = EstimatedMode::Normal;
  auto next = nextLightingState(fixture, device, Action::Brighter, sent);
  assert(same(next, fixture));
  next = nextLightingState(fixture, device, Action::Cooler, sent);
  assert(same(next, fixture));

  const uint8_t lastBrightness = device.capabilities.brightnessLevels - 1;
  const uint8_t lastTemperature = device.capabilities.temperatureLevels - 1;
  for (uint8_t level = 0; level <= lastBrightness; ++level) {
    fixture.brightness = level;
    fixture.temperature = 2;
    next = nextLightingState(fixture, device, Action::Brighter, sent);
    assert(next.brightness == (level == lastBrightness ? level : level + 1));
    assert(next.temperature == 2 && next.power == EstimatedPower::On);
    next = nextLightingState(fixture, device, Action::Dimmer, sent);
    assert(next.brightness == (level == 0 ? 0 : level - 1));
    assert(next.temperature == 2 && next.power == EstimatedPower::On);
  }
  fixture.brightness = 2;
  for (uint8_t level = 0; level <= lastTemperature; ++level) {
    fixture.temperature = level;
    next = nextLightingState(fixture, device, Action::Cooler, sent);
    assert(next.temperature == (level == lastTemperature ? level : level + 1));
    assert(next.brightness == 2 && next.mode == EstimatedMode::Normal);
    next = nextLightingState(fixture, device, Action::Warmer, sent);
    assert(next.temperature == (level == 0 ? 0 : level - 1));
    assert(next.brightness == 2 && next.power == EstimatedPower::On);
  }
  fixture.brightness = kUnknownNativeLevel;
  fixture.temperature = 2;
  next = nextLightingState(fixture, device, Action::Cooler, sent);
  assert(next.brightness == kUnknownNativeLevel && next.temperature == 3);
  next = nextLightingState(fixture, device, Action::Warmer, sent);
  assert(next.brightness == kUnknownNativeLevel && next.temperature == 1);
  fixture.brightness = 2;
  fixture.temperature = kUnknownNativeLevel;
  next = nextLightingState(fixture, device, Action::Cooler, sent);
  assert(next.brightness == kUnknownNativeLevel && next.temperature == kUnknownNativeLevel);
  fixture.brightness = lastBrightness + 1;
  fixture.temperature = lastTemperature + 1;
  assert(nextLightingState(fixture, device, Action::Brighter, sent).brightness == kUnknownNativeLevel);
  next = nextLightingState(fixture, device, Action::Cooler, sent);
  assert(next.temperature == kUnknownNativeLevel && next.brightness == kUnknownNativeLevel);
  fixture.brightness = 2;
  fixture.temperature = 2;
  fixture.mode = EstimatedMode::Unknown;
  next = nextLightingState(fixture, device, Action::Warmer, sent);
  assert(next.brightness == kUnknownNativeLevel && next.temperature == kUnknownNativeLevel);
  fixture.mode = EstimatedMode::Normal;
  fixture.power = EstimatedPower::Off;
  fixture.brightness = 2;
  fixture.temperature = 2;
  assert(nextLightingState(fixture, device, Action::Dimmer, sent).brightness == kUnknownNativeLevel);
  next = nextLightingState(fixture, device, Action::Warmer, sent);
  assert(next.power == EstimatedPower::Off && next.temperature == kUnknownNativeLevel);
  assert(next.brightness == kUnknownNativeLevel);
}

void modesAndOutcomes(const Device& device) {
  EstimatedLightingState fixture;
  fixture.power = EstimatedPower::On;
  fixture.mode = EstimatedMode::Normal;
  fixture.brightness = 3;
  fixture.temperature = 4;
  auto next = nextLightingState(fixture, device, Action::Cycle, RadioOutcome::Sent);
  const auto afterCycle = device.capabilities.temperatureCycle == TemperatureCycle::Native
    ? EstimatedMode::Normal : EstimatedMode::Unknown;
  assert(next.power == EstimatedPower::On && next.mode == afterCycle);
  assert(next.brightness == kUnknownNativeLevel && next.temperature == kUnknownNativeLevel);
  auto night = fixture;
  night.mode = EstimatedMode::Night;
  assert(nextLightingState(night, device, Action::Cycle, RadioOutcome::Sent).mode == afterCycle);
  next = nextLightingState(fixture, device, Action::Night, RadioOutcome::Sent);
  assert(next.power == EstimatedPower::On && next.mode == EstimatedMode::Night);
  assert(next.brightness == kUnknownNativeLevel && next.temperature == kUnknownNativeLevel);
  assert(same(nextLightingState(next, device, Action::Brighter, RadioOutcome::Sent), next));
  next = nextLightingState(next, device, Action::Cooler, RadioOutcome::Sent);
  assert(next.mode == (device.id == DeviceId::Light04 ? EstimatedMode::Normal : EstimatedMode::Unknown));
  assert(next.brightness == kUnknownNativeLevel && next.temperature == kUnknownNativeLevel);

  next = nextLightingState(fixture, device, Action::Off, RadioOutcome::Sent);
  assert(next.power == EstimatedPower::Off && next.mode == EstimatedMode::Unknown);
  assert(next.brightness == kUnknownNativeLevel && next.temperature == kUnknownNativeLevel);
  assert(same(nextLightingState(next, device, Action::Night, RadioOutcome::Sent), next));
  next = nextLightingState(fixture, device, Action::On, RadioOutcome::Sent);
  assert(next.power == EstimatedPower::On && next.mode == EstimatedMode::Unknown);
  assert(next.brightness == kUnknownNativeLevel && next.temperature == kUnknownNativeLevel);

  assert(same(nextLightingState(fixture, device, Action::Off, RadioOutcome::FailedBeforeEmission), fixture));
  assert(same(nextLightingState(fixture, device, Action::Night, RadioOutcome::Unavailable), fixture));
  assert(same(nextLightingState(fixture, device, Action::Brighter, RadioOutcome::Uncertain), {}));
}

}  // namespace

int main() {
  registryAndState();
  for (const Device& device : kDevices) {
    relativeLevels(device);
    modesAndOutcomes(device);
  }
  std::puts("Lighting state checks passed: registry, four independent estimates, 7/11-level bounds, preserved normal-mode brightness, modes, outcomes");
}
