#include <cassert>
#include <cstdio>
#include <vector>

#include "CommandService.h"
#include "Scenes.h"

using namespace wavora;

namespace {

struct Transmission {
  DeviceId device;
  uint32_t word;
};

std::vector<Transmission> sends;
std::vector<unsigned long> delays;
size_t failAt = 0;
RadioOutcome failure = RadioOutcome::Sent;

void resetRadio() {
  sends.clear();
  delays.clear();
  failAt = 0;
  failure = RadioOutcome::Sent;
}

void appendFloorOn(std::vector<uint32_t>& words, uint32_t base, unsigned int brightnessIndex) {
  words.push_back(base | 0x41);
  words.push_back(base | 0x5E);
  words.insert(words.end(), 6, base | 0x82);
  words.insert(words.end(), 6, base | 0x3C);
  words.insert(words.end(), brightnessIndex, base | 0x2F);
}

void appendStripOn(std::vector<uint32_t>& words, unsigned int brightnessIndex) {
  words.push_back(0xBE5C01);
  words.push_back(0xBE5C04);
  words.insert(words.end(), 10, 0xBE5C04);
  words.insert(words.end(), 10, 0xBE5C0F);
  words.insert(words.end(), brightnessIndex, 0xBE5C0D);
}

void assertWords(const std::vector<uint32_t>& expected) {
  assert(sends.size() == expected.size());
  for (size_t i = 0; i < expected.size(); ++i) assert(sends[i].word == expected[i]);
}

void assertOmittedUnchanged(const CommandService& service, DeviceId id, EstimatedLightingState before) {
  const auto& after = *service.estimatedState(id);
  assert(after.power == before.power && after.mode == before.mode);
  assert(after.brightness == before.brightness && after.temperature == before.temperature);
}

void assertNoSendsFor(DeviceId id, size_t first) {
  for (size_t i = first; i < sends.size(); ++i) assert(sends[i].device != id);
}

void membershipAndLowering() {
  const auto* cozy = findScene(SceneId::Cozy);
  assert(cozy != nullptr);
  assert(cozy->targets[0].included && cozy->targets[0].on && cozy->targets[0].brightnessPercent == 75);
  assert(!cozy->targets[1].included && !cozy->targets[2].included && !cozy->targets[3].included);

  const auto* movie = findScene(SceneId::Movie);
  assert(movie != nullptr);
  assert(!movie->targets[0].included && movie->targets[1].included && movie->targets[1].on &&
         movie->targets[1].brightnessPercent == 0);
  assert(!movie->targets[2].included && movie->targets[3].included && !movie->targets[3].on);

  const auto* gaming = findScene(SceneId::Gaming);
  assert(gaming != nullptr);
  assert(gaming->targets[0].included && gaming->targets[0].on && gaming->targets[0].brightnessPercent == 50);
  assert(!gaming->targets[1].included);
  assert(gaming->targets[2].included && !gaming->targets[2].on);
  assert(gaming->targets[3].included && gaming->targets[3].on && gaming->targets[3].brightnessPercent == 75);

  const auto* hangout = findScene(SceneId::Hangout);
  assert(hangout != nullptr);
  for (size_t i = 0; i < 4; ++i) assert(hangout->targets[i].included && hangout->targets[i].on);

  const auto* late = findScene(SceneId::LateNight);
  assert(late != nullptr && late->targets[0].included && late->targets[0].brightnessPercent == 30);
  assert(!late->targets[1].included && !late->targets[2].included && !late->targets[3].included);

  const auto* ambient = findScene(SceneId::Ambient);
  assert(ambient != nullptr && !ambient->targets[0].included && !ambient->targets[1].included);
  assert(ambient->targets[2].included && !ambient->targets[2].on && !ambient->targets[3].included);
}

void oneDeviceScene() {
  CommandService service;
  std::vector<uint32_t> expected;
  appendFloorOn(expected, 0x98CA00, 5);
  const auto result = service.activateScene(SceneId::Cozy);
  assert(result.status == SceneStatus::Completed && result.count == 1);
  assert(result.devices[0].id == DeviceId::Light01 && result.devices[0].status == SceneDeviceStatus::Completed);
  assert(result.devices[0].execution.sentCount == expected.size());
  assertWords(expected);
  assert(delays.size() == expected.size() - 1);
  assert(service.estimatedState(DeviceId::Light01)->brightness == 5);
  assert(service.estimatedState(DeviceId::Light02)->power == EstimatedPower::Unknown);
  assert(service.estimatedState(DeviceId::Light03)->power == EstimatedPower::Unknown);
  assert(service.estimatedState(DeviceId::Light04)->power == EstimatedPower::Unknown);

  const auto first = sends.size();
  const auto gaps = delays.size();
  const auto repeat = service.activateScene(SceneId::Cozy);
  assert(repeat.status == SceneStatus::Completed && repeat.count == 1);
  assert(repeat.devices[0].status == SceneDeviceStatus::Skipped && repeat.devices[0].execution.sentCount == 0);
  assert(sends.size() == first && delays.size() == gaps);
}

void twoDeviceOnZeroVersusOff() {
  CommandService service;
  std::vector<uint32_t> expected;
  appendFloorOn(expected, 0x9E0C00, 0);  // On(0) is minimum brightness, not Off.
  expected.push_back(0xBE5C02);
  const auto result = service.activateScene(SceneId::Movie);
  assert(result.status == SceneStatus::Completed && result.count == 2);
  assert(result.devices[0].id == DeviceId::Light02 && result.devices[1].id == DeviceId::Light04);
  assertWords(expected);
  assert(service.estimatedState(DeviceId::Light02)->power == EstimatedPower::On);
  assert(service.estimatedState(DeviceId::Light02)->brightness == 0);
  assert(service.estimatedState(DeviceId::Light04)->power == EstimatedPower::Off);
  assert(service.estimatedState(DeviceId::Light01)->power == EstimatedPower::Unknown);
  assert(service.estimatedState(DeviceId::Light03)->power == EstimatedPower::Unknown);
}

void threeDeviceReorderedDispatch() {
  CommandService service;
  std::vector<uint32_t> expected;
  appendFloorOn(expected, 0x98CA00, 3);
  expected.push_back(0x08C51A);
  appendStripOn(expected, 8);
  const auto result = service.activateScene(SceneId::Gaming);
  assert(result.status == SceneStatus::Completed && result.count == 3);
  assert(result.devices[0].id == DeviceId::Light01);
  assert(result.devices[1].id == DeviceId::Light03);
  assert(result.devices[2].id == DeviceId::Light04);
  assertWords(expected);
  assert(sends.front().device == DeviceId::Light01);
  assert(service.estimatedState(DeviceId::Light02)->power == EstimatedPower::Unknown);
}

void fourDeviceScene() {
  CommandService service;
  std::vector<uint32_t> expected;
  appendFloorOn(expected, 0x98CA00, 6);
  appendFloorOn(expected, 0x9E0C00, 6);
  appendFloorOn(expected, 0x08C500, 3);
  appendStripOn(expected, 5);
  const auto result = service.activateScene(SceneId::Hangout);
  assert(result.status == SceneStatus::Completed && result.count == 4);
  assertWords(expected);
}

void omittedEstimatesStayPut() {
  CommandService service;
  assert(service.execute(DeviceId::Light03, Action::On).status == CommandStatus::Sent);
  assert(service.execute(DeviceId::Light04, Action::Off).status == CommandStatus::Sent);
  const auto left = *service.estimatedState(DeviceId::Light02);
  const auto spiral = *service.estimatedState(DeviceId::Light03);
  const auto strip = *service.estimatedState(DeviceId::Light04);
  assert(left.power == EstimatedPower::Unknown);
  assert(spiral.power == EstimatedPower::On);
  assert(strip.power == EstimatedPower::Off);

  const auto first = sends.size();
  std::vector<uint32_t> expected;
  appendFloorOn(expected, 0x98CA00, 2);
  const auto result = service.activateScene(SceneId::LateNight);
  assert(result.status == SceneStatus::Completed && result.count == 1);
  assert(result.devices[0].id == DeviceId::Light01);
  assert(sends.size() == first + expected.size());
  for (size_t i = 0; i < expected.size(); ++i) assert(sends[first + i].word == expected[i]);
  assertNoSendsFor(DeviceId::Light02, first);
  assertNoSendsFor(DeviceId::Light03, first);
  assertNoSendsFor(DeviceId::Light04, first);
  assertOmittedUnchanged(service, DeviceId::Light02, left);
  assertOmittedUnchanged(service, DeviceId::Light03, spiral);
  assertOmittedUnchanged(service, DeviceId::Light04, strip);
}

void omittedOffDoesNotSend() {
  CommandService service;
  assert(service.execute(DeviceId::Light01, Action::On).status == CommandStatus::Sent);
  const auto right = *service.estimatedState(DeviceId::Light01);
  const auto first = sends.size();
  const auto result = service.activateScene(SceneId::Ambient);
  assert(result.status == SceneStatus::Completed && result.count == 1);
  assert(result.devices[0].id == DeviceId::Light03);
  assert(sends.size() == first + 1 && sends.back().word == 0x08C51A);
  assertOmittedUnchanged(service, DeviceId::Light01, right);
  assert(service.estimatedState(DeviceId::Light01)->power == EstimatedPower::On);
}

void failureLeavesLaterIncludedUnattempted() {
  CommandService service;
  failAt = 0;
  failure = RadioOutcome::FailedBeforeEmission;
  const auto result = service.activateScene(SceneId::Gaming);
  assert(result.status == SceneStatus::Interrupted && result.count == 3);
  assert(result.devices[0].id == DeviceId::Light01 && result.devices[0].status == SceneDeviceStatus::Failed);
  assert(result.devices[1].id == DeviceId::Light03 && result.devices[1].status == SceneDeviceStatus::NotAttempted);
  assert(result.devices[2].id == DeviceId::Light04 && result.devices[2].status == SceneDeviceStatus::NotAttempted);
  assert(sends.size() == 1 && sends[0].device == DeviceId::Light01);
  assert(service.estimatedState(DeviceId::Light02)->power == EstimatedPower::Unknown);
  assert(service.estimatedState(DeviceId::Light03)->power == EstimatedPower::Unknown);
  assert(service.estimatedState(DeviceId::Light04)->power == EstimatedPower::Unknown);
}

}  // namespace

void delay(unsigned long ms) { delays.push_back(ms); }

namespace wavora {
namespace rf {

RadioResult transmit(const Device& device, uint32_t word) {
  const auto index = sends.size();
  sends.push_back({device.id, word});
  if (index == failAt && failure != RadioOutcome::Sent) return {failure, -64, 0, true};
  return {RadioOutcome::Sent, 0, 0, true};
}

}  // namespace rf
}  // namespace wavora

int main() {
  for (auto test : {membershipAndLowering, oneDeviceScene, twoDeviceOnZeroVersusOff,
                    threeDeviceReorderedDispatch, fourDeviceScene, omittedEstimatesStayPut,
                    omittedOffDoesNotSend, failureLeavesLaterIncludedUnattempted}) {
    resetRadio();
    test();
  }
  std::puts("Sparse scene checks passed: membership, 1-4 devices, omitted estimates, On(0) vs Off, repeat, interruption");
}
