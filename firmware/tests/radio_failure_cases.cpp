#include <cassert>
#include <initializer_list>
#include <vector>
#include <freertos/FreeRTOS.h>

#include "RadioLib.h"
#include "SPI.h"
#include "CommandService.h"
#include "LightingWorker.h"
#include "SerialLineParser.h"

#ifdef WAVORA_TEST_WIFI
#include <ESPmDNS.h>
FakeWiFi WiFi;
FakeMDNS MDNS;
#endif

MockSerial Serial;
MockSPI SPI;
MockESP ESP;
uint32_t mockMillis = 0;
void setup();
void loop();

namespace {

using namespace wavora;
using Call = RadioCall;

struct Step {
  Call call;
  int code;
};

std::vector<Step> expected;
size_t consumed = 0;
int gpioMode = INPUT;
int gpioLevel = LOW;
unsigned int inputModeCalls = 0;
unsigned int highs = 0;
unsigned int lightingDelays = 0;
unsigned int frameBitsSeen = 24;
uint32_t frameWord = 0;
void (*duringSend)() = nullptr;
std::vector<uint32_t> words;
std::vector<CommandResult> reports;

void boot() {
  setup();
  mock_rtos::task().pump();
}

void stepSerial() {
  loop();
  mock_rtos::task().pump();
  // Drain as a separate Serial pass without advancing any buffered input.
  std::string pending;
  pending.swap(Serial.input);
  loop();
  pending.swap(Serial.input);
}

#define loop stepSerial

void expect(const std::vector<Step>& steps) {
  assert(consumed == expected.size());
  expected = steps;
  consumed = 0;
}

void expectSend() {
  expect({{Call::Standby, 0}, {Call::Frequency, 0}, {Call::DirectTx, 0}, {Call::Standby, 0}});
}

void expectUncertain(int cleanupCode) {
  expect({{Call::Standby, 0}, {Call::Frequency, 0}, {Call::DirectTx, 0},
          {Call::Standby, -30}, {Call::Standby, cleanupCode}});
}

void expectSequence(unsigned int successful, RadioOutcome failure = RadioOutcome::Sent) {
  std::vector<Step> steps;
  for (unsigned int i = 0; i < successful; ++i) {
    steps.insert(steps.end(), {{Call::Standby, 0}, {Call::Frequency, 0}, {Call::DirectTx, 0}, {Call::Standby, 0}});
  }
  if (failure == RadioOutcome::FailedBeforeEmission) {
    steps.insert(steps.end(), {{Call::Standby, 0}, {Call::Frequency, 0}, {Call::DirectTx, -22}, {Call::Standby, 0}});
  } else if (failure == RadioOutcome::Uncertain) {
    steps.insert(steps.end(), {{Call::Standby, 0}, {Call::Frequency, 0}, {Call::DirectTx, 0},
                              {Call::Standby, -30}, {Call::Standby, 0}});
  }
  expect(steps);
}

void start() {
  expect({{Call::Begin, 0}, {Call::Ook, 0}, {Call::Power, 0}, {Call::Standby, 0}});
  boot();
  expect({});
  assert(gpioMode == INPUT && highs == 0);
}

void serial(const char* line) {
  Serial.input = std::string(line) + '\n';
  loop();
  assert(Serial.input.empty());
}

void report(const CommandResult& result) {
  reports.push_back(result);
}

void stripSend(CommandService& service, Action action, uint32_t word) {
  const unsigned int before = highs;
  expectSend();
  const CommandResult result = service.execute(DeviceId::LedStrip, action);
  assert(result.status == CommandStatus::Sent && result.word == word);
  assert(result.radio.outcome == RadioOutcome::Sent && result.radio.available && result.radio.code == 0);
  assert(gpioMode == INPUT && gpioLevel == LOW && highs == before + 125);
}

void initFailure(const std::string& scenario) {
  int code;
  int cleanup = 0;
  if (scenario == "init-begin") {
    code = -10;
    expect({{Call::Begin, code}});
  } else if (scenario == "init-ook") {
    code = -11;
    expect({{Call::Begin, 0}, {Call::Ook, code}, {Call::Standby, 0}});
  } else if (scenario == "init-power") {
    code = -12;
    cleanup = -90;
    expect({{Call::Begin, 0}, {Call::Ook, 0}, {Call::Power, code}, {Call::Standby, cleanup}});
  } else {
    assert(scenario == "init-standby");
    code = -13;
    expect({{Call::Begin, 0}, {Call::Ook, 0}, {Call::Power, 0},
            {Call::Standby, code}, {Call::Standby, 0}});
  }
  const unsigned int inputCallsBefore = inputModeCalls;
  boot();
  expect({});
  assert(inputModeCalls == inputCallsBefore + 1 && gpioMode == INPUT);
  const auto blocked = rf::begin();  // A second begin must not touch the faulted radio.
  assert(blocked.outcome == RadioOutcome::Unavailable && !blocked.available);
  assert(blocked.code == code && blocked.cleanupCode == cleanup);
  serial("r1");
  serial("m");
  serial("rz");
  assert(gpioMode == INPUT && gpioLevel == LOW && highs == 0);
}

void preEmissionFailure(const std::string& scenario) {
  CommandService service;
  stripSend(service, Action::Cycle, 0xBE5C07);
  int code;
  if (scenario == "pre-standby") {
    code = -20;
    expect({{Call::Standby, code}, {Call::Standby, 0}});
  } else if (scenario == "pre-frequency") {
    code = -21;
    expect({{Call::Standby, 0}, {Call::Frequency, code}, {Call::Standby, 0}});
  } else {
    assert(scenario == "pre-direct");
    code = -22;
    expect({{Call::Standby, 0}, {Call::Frequency, 0}, {Call::DirectTx, code}, {Call::Standby, 0}});
  }
  const Action action = scenario == "pre-frequency" ? Action::Warmer : Action::Cycle;
  const auto result = service.execute(DeviceId::LedStrip, action);
  assert(result.status == CommandStatus::RadioError);
  assert(result.radio.outcome == RadioOutcome::FailedBeforeEmission);
  assert(result.radio.code == code && result.radio.available && result.radio.cleanupCode == 0);
  assert(gpioMode == INPUT && gpioLevel == LOW && highs == 125);
  stripSend(service, Action::Cycle, 0xBE5C09);  // Neither advanced nor reset on failure.
  stripSend(service, Action::Cycle, 0xBE5C0C);
  stripSend(service, Action::Cycle, 0xBE5C07);
}

void uncertainCycle() {
  CommandService service;
  stripSend(service, Action::Cycle, 0xBE5C07);
  expectUncertain(0);
  auto result = service.execute(DeviceId::LedStrip, Action::Cycle);
  assert(result.status == CommandStatus::RadioError && result.word == 0xBE5C09);
  assert(result.radio.outcome == RadioOutcome::Uncertain && result.radio.code == -30);
  assert(result.radio.available && gpioMode == INPUT && gpioLevel == LOW && highs == 250);
  expect({});
  assert(service.execute(DeviceId::LedStrip, Action::Cycle).status == CommandStatus::CycleUnknown);
  service.executeAll(Action::Cycle, report);
  assert(reports.size() == 1 && reports[0].status == CommandStatus::CycleUnknown);
  assert(reports[0].device->id == DeviceId::LedStrip && highs == 250);

  expect({{Call::Standby, 0}, {Call::Frequency, -21}, {Call::Standby, 0}});
  result = service.execute(DeviceId::LedStrip, Action::Warmer);
  assert(result.radio.outcome == RadioOutcome::FailedBeforeEmission && highs == 250);
  assert(service.execute(DeviceId::LedStrip, Action::Cycle).status == CommandStatus::CycleUnknown);
  stripSend(service, Action::Cooler, 0xBE5C05); // One explicit reset, no extra RF.
  stripSend(service, Action::Cycle, 0xBE5C07);

  expectUncertain(0);
  result = service.execute(DeviceId::LedStrip, Action::Night);
  assert(result.radio.outcome == RadioOutcome::Uncertain && result.word == 0xBE5C12);
  assert(service.execute(DeviceId::LedStrip, Action::Cycle).status == CommandStatus::CycleUnknown);
  stripSend(service, Action::Night, 0xBE5C12);
  stripSend(service, Action::Cycle, 0xBE5C07);
}

void uncertainOrdinaryCommands() {
  CommandService service;
  stripSend(service, Action::Cycle, 0xBE5C07);
  for (const Action action : {Action::On, Action::Brighter}) {
    const unsigned int before = highs;
    expectUncertain(0);
    const auto result = service.execute(DeviceId::LedStrip, action);
    assert(result.status == CommandStatus::RadioError);
    assert(result.radio.outcome == RadioOutcome::Uncertain && result.radio.available);
    assert(gpioMode == INPUT && gpioLevel == LOW && highs == before + 125);
    expect({});
    // Both operations must leave the already-advanced cycle index unchanged.
    stripSend(service, Action::Cycle, action == Action::On ? 0xBE5C09 : 0xBE5C0C);
  }
}

void cleanupFault(bool emitted) {
  CommandService service;
  expectSend();
  assert(service.execute(DeviceId::Spiral, Action::Off).status == CommandStatus::Sent);
  assert(service.estimatedState(DeviceId::Spiral)->power == EstimatedPower::Off);
  const unsigned int before = highs;
  if (emitted) {
    expectUncertain(-90);
  } else {
    expect({{Call::Standby, 0}, {Call::Frequency, 0}, {Call::DirectTx, -22}, {Call::Standby, -90}});
  }
  const auto result = service.execute(DeviceId::CornerRight, Action::On);
  const int code = emitted ? -30 : -22;
  assert(result.status == CommandStatus::RadioError);
  assert(result.radio.outcome == (emitted ? RadioOutcome::Uncertain : RadioOutcome::FailedBeforeEmission));
  assert(!result.radio.available && result.radio.code == code && result.radio.cleanupCode == -90);
  assert(gpioMode == (emitted ? OUTPUT : INPUT) && gpioLevel == LOW);
  expect({});
  const auto blocked = service.execute(DeviceId::Spiral, Action::On);
  assert(blocked.status == CommandStatus::RadioError && blocked.radio.outcome == RadioOutcome::Unavailable);
  assert(blocked.radio.code == code && blocked.radio.cleanupCode == -90);
  assert(service.estimatedState(DeviceId::Spiral)->power == EstimatedPower::Off);
  service.executeAll(Action::On, report);
  assert(reports.size() == 1 && reports[0].radio.outcome == RadioOutcome::Unavailable);
  assert(rf::begin().outcome == RadioOutcome::Unavailable);
  serial("m");
  serial("t1");
  assert(highs == before + (emitted ? 120u : 0u));
}

void groupFailure(bool uncertain) {
  CommandService service;
  expectSend();
  assert(service.execute(DeviceId::CornerLeft, Action::Off).status == CommandStatus::Sent);
  assert(service.estimatedState(DeviceId::CornerLeft)->power == EstimatedPower::Off);
  const unsigned int before = highs;
  if (uncertain) {
    expect({{Call::Standby, 0}, {Call::Frequency, 0}, {Call::DirectTx, 0}, {Call::Standby, 0},
            {Call::Standby, 0}, {Call::Frequency, 0}, {Call::DirectTx, 0},
            {Call::Standby, -30}, {Call::Standby, 0}});
  } else {
    expect({{Call::Standby, 0}, {Call::Frequency, 0}, {Call::DirectTx, 0}, {Call::Standby, 0},
            {Call::Standby, 0}, {Call::Frequency, -21}, {Call::Standby, 0}});
  }
  service.executeAll(Action::On, report);
  expect({});
  assert(reports.size() == 2 && highs == before + (uncertain ? 240u : 120u));
  assert(reports[0].status == CommandStatus::Sent && reports[0].device->id == DeviceId::CornerRight);
  assert(reports[1].status == CommandStatus::RadioError && reports[1].device->id == DeviceId::CornerLeft);
  assert(reports[1].radio.outcome ==
         (uncertain ? RadioOutcome::Uncertain : RadioOutcome::FailedBeforeEmission));
  assert(reports[1].radio.available && reports[1].radio.code == (uncertain ? -30 : -21));
  assert(gpioMode == INPUT && gpioLevel == LOW);
  assert(service.estimatedState(DeviceId::CornerRight)->power == EstimatedPower::On);
  assert(service.estimatedState(DeviceId::CornerLeft)->power ==
         (uncertain ? EstimatedPower::Unknown : EstimatedPower::Off));
  assert(service.estimatedState(DeviceId::Spiral)->power == EstimatedPower::Unknown);
  assert(service.estimatedState(DeviceId::LedStrip)->power == EstimatedPower::Unknown);
  stripSend(service, Action::Cycle, 0xBE5C07);
}

void radioLifecycle() {
  expect({});
  const auto blocked = rf::transmit(kDevices[0], 0x98CA41);
  assert(blocked.outcome == RadioOutcome::Unavailable && !blocked.available);
  assert(blocked.code == 0 && blocked.cleanupCode == 0);
  assert(inputModeCalls == 0 && gpioMode == INPUT && gpioLevel == LOW && highs == 0);

  start();
  const unsigned int inputCallsBefore = inputModeCalls;
  const auto ready = rf::begin();
  assert(ready.outcome == RadioOutcome::Ready && ready.available);
  assert(ready.code == 0 && ready.cleanupCode == 0);
  assert(inputModeCalls == inputCallsBefore && gpioMode == INPUT && gpioLevel == LOW && highs == 0);
  expect({});
  CommandService service;
  stripSend(service, Action::Cycle, 0xBE5C07);
}

void validation() {
  CommandService service;
  stripSend(service, Action::Cycle, 0xBE5C07);
  expect({});
  for (const Action action : {Action::Count, static_cast<Action>(255)}) {
    assert(std::string(actionName(action)) == "Unknown action");
    assert(service.execute(DeviceId::LedStrip, action).status == CommandStatus::InvalidAction);
    const size_t reportCount = reports.size();
    service.executeAll(action, report);
    assert(reports.size() == reportCount + 1);
    assert(reports.back().status == CommandStatus::InvalidAction);
  }
  assert(service.execute(static_cast<DeviceId>(255), Action::Warmer).status == CommandStatus::UnknownDevice);
  assert(highs == 125);
  stripSend(service, Action::Cycle, 0xBE5C09);

  CommandResolver resolver;
  Device unsupported = kDevices[3];
  unsupported.commands[static_cast<size_t>(Action::Warmer)] = 0;
  resolver.commit(resolver.prepare(unsupported, Action::Cycle).cycleChange);
  const auto invalid = resolver.prepare(unsupported, Action::Warmer);
  assert(invalid.status == PrepareStatus::Unsupported && invalid.word == 0);
  assert(invalid.cycleChange == CycleChange::None);
  assert(resolver.prepare(unsupported, Action::Cycle).word == 0xBE5C09);
}

void serialRecovery() {
  expectUncertain(0);
  serial("tt");
  expect({});
  serial("tt");
  serial("m");
  expectSend();
  serial("tw");
  expectSend();
  serial("tt");
  expect({{Call::Standby, 0}, {Call::Frequency, 0}, {Call::DirectTx, -22}, {Call::Standby, 0}});
  serial("r1");
  expectSend();
  serial("r1");
}

void serialLines() {
  SerialLineParser adminParser;
  for (const uint8_t byte : std::string("admin migrate")) {
    assert(adminParser.push(byte).kind == SerialLineKind::Pending);
  }
  assert(adminParser.push('\n').kind == SerialLineKind::InvalidExtended);

  expect({});
  serial("");
  serial(" \t\r");
  serial("r");
  serial("r11");
  serial("rz");
  serial("x1");
  Serial.input = std::string("r1\0\n", 4) + "r\xFF\nr\t1\n";
  loop();
  assert(Serial.input == "r\xFF\nr\t1\n");
  loop();
  assert(Serial.input == "r\t1\n");
  loop();
  assert(Serial.input.empty() && highs == 0);

  Serial.input = "\t M \r\n R+\t\n a0\r\n";
  loop();
  assert(Serial.input == " R+\t\n a0\r\n" && highs == 0);
  expectSend();
  loop();
  assert(Serial.input == " a0\r\n" && highs == 120);
  expect({{Call::Standby, 0}, {Call::Frequency, 0}, {Call::DirectTx, 0}, {Call::Standby, 0},
          {Call::Standby, 0}, {Call::Frequency, 0}, {Call::DirectTx, 0}, {Call::Standby, 0},
          {Call::Standby, 0}, {Call::Frequency, 0}, {Call::DirectTx, 0}, {Call::Standby, 0},
          {Call::Standby, 0}, {Call::Frequency, 0}, {Call::DirectTx, 0}, {Call::Standby, 0}});
  loop();
  assert(Serial.input.empty() && highs == 605);
}

void serialFragments() {
  expect({});
  Serial.input = "  L";
  loop();
  assert(Serial.input.empty());
  Serial.input = "1\r";
  loop();
  assert(Serial.input.empty());
  // Idle for more than the old default Stream timeout, with no LF yet.
  for (int i = 0; i < 110; ++i) loop();
  assert(highs == 0);
  Serial.input = "\nr";
  expectSend();
  loop();
  assert(Serial.input == "r" && highs == 120);
  expect({});
  loop();
  assert(Serial.input.empty() && highs == 120);
  Serial.input = "\n";
  loop();
  assert(Serial.input.empty() && highs == 120);
}

void serialOverflow() {
  expect({});
  // 32 pre-LF bytes is legal; here the CR takes the final slot.
  Serial.input = std::string(29, ' ') + "r1\r\n";
  loop();
  assert(Serial.input.size() == 17);
  loop();
  assert(Serial.input == "\n" && highs == 0);
  expectSend();
  loop();
  assert(Serial.input.empty() && highs == 120);

  // Exactly one byte too long, with a suffix that looks like a valid command.
  expect({});
  Serial.input = std::string(31, ' ') + "r1";
  loop();
  assert(Serial.input.size() == 17 && highs == 120);
  loop();
  assert(Serial.input == "1" && highs == 120);
  loop();
  assert(Serial.input.empty() && highs == 120);
  std::puts("overflow pending LF");
  Serial.input = "\nl1\n";
  loop();
  assert(Serial.input == "l1\n" && highs == 120);
  expectSend();
  loop();
  assert(Serial.input.empty() && highs == 240);
}

void serialFaulted() {
  expect({{Call::Begin, -10}});
  boot();
  expect({});
  Serial.input = " r1\r\n M \n t1\n";
  loop();
  assert(Serial.input == " M \n t1\n");
  loop();
  assert(Serial.input == " t1\n");
  loop();
  assert(Serial.input.empty() && highs == 0);
  serial("jobs");
}

void powerOn(CommandService& service, DeviceId id) {
  expectSend();
  assert(service.execute(id, Action::On).status == CommandStatus::Sent);
}

void checkFullCalibration(CommandService& service, DeviceId id, unsigned int steps,
                          uint32_t entry, uint32_t warmer, uint32_t dimmer) {
  const size_t firstWord = words.size();
  const unsigned int beforeDelays = lightingDelays;
  const unsigned int count = 2 * steps + (entry != 0 ? 1 : 0);
  expectSequence(count);
  const auto result = service.calibrate(id, CalibrationKind::Full);
  assert(result.status == ExecutionStatus::Completed && result.sentCount == count);
  expect({});
  assert(words.size() == firstWord + count && lightingDelays == beforeDelays + count - 1);
  size_t word = firstWord;
  if (entry != 0) assert(words[word++] == entry);
  for (unsigned int i = 0; i < steps; ++i) assert(words[word++] == warmer);
  for (unsigned int i = 0; i < steps; ++i) assert(words[word++] == dimmer);
  const auto& state = *service.estimatedState(id);
  assert(state.power == EstimatedPower::On && state.mode == EstimatedMode::Normal);
  assert(state.temperature == 0 && state.brightness == 0);
}

void calibration() {
  CommandService service;
  const DeviceId floor = DeviceId::CornerRight;
  const DeviceId strip = DeviceId::LedStrip;
  expect({});
  assert(service.calibrate(floor, CalibrationKind::Full).refusal == PlanStatus::DeviceNotEstimatedOn);
  assert(service.calibrate(static_cast<DeviceId>(255), CalibrationKind::Full).status == ExecutionStatus::UnknownDevice);
  expectSend();
  assert(service.execute(floor, Action::Off).status == CommandStatus::Sent);
  expect({});
  assert(service.calibrate(floor, CalibrationKind::Full).refusal == PlanStatus::DeviceNotEstimatedOn);
  assert(service.calibrate(floor, CalibrationKind::BrightnessOnly).refusal == PlanStatus::DeviceNotEstimatedOn);
  powerOn(service, floor);
  expect({});
  assert(service.calibrate(floor, CalibrationKind::BrightnessOnly).refusal == PlanStatus::NormalModeNotEstablished);
  assert(service.calibrate(floor, static_cast<CalibrationKind>(255)).refusal == PlanStatus::InvalidRequest);
  expectSend();
  assert(service.execute(floor, Action::Night).status == CommandStatus::Sent);
  checkFullCalibration(service, floor, 6, 0x98CA5E, 0x98CA82, 0x98CA3C);
  checkFullCalibration(service, floor, 6, 0, 0x98CA82, 0x98CA3C);
  powerOn(service, strip);
  expectSend();
  assert(service.execute(strip, Action::Night).status == CommandStatus::Sent);
  checkFullCalibration(service, strip, 10, 0xBE5C04, 0xBE5C04, 0xBE5C0F);
  expectSequence(10);
  assert(service.executeTarget(strip, LightingDimension::Temperature, 100).status == ExecutionStatus::Completed);
  const size_t firstWord = words.size();
  expectSequence(10);
  const auto result = service.calibrate(strip, CalibrationKind::BrightnessOnly);
  assert(result.status == ExecutionStatus::Completed && result.sentCount == 10);
  expect({});
  assert(words.size() == firstWord + 10);
  for (size_t i = firstWord; i < words.size(); ++i) assert(words[i] == 0xBE5C0F);
  assert(service.estimatedState(strip)->temperature == 10 && service.estimatedState(strip)->brightness == 0);
}

void calibrationFailures() {
  const DeviceId id = DeviceId::CornerRight;
  // Fail during entry, during temperature, and during brightness.
  for (const unsigned int sent : {0u, 2u, 8u}) {
    CommandService service;
    powerOn(service, id);
    expectSend();
    assert(service.execute(id, Action::Night).status == CommandStatus::Sent);
    expectSequence(sent, RadioOutcome::FailedBeforeEmission);
    const auto result = service.calibrate(id, CalibrationKind::Full);
    expect({});
    assert(result.status == ExecutionStatus::CommandFailed && result.sentCount == sent);
    assert(result.lastCommand.radio.outcome == RadioOutcome::FailedBeforeEmission);
    assert(result.lastCommand.action == (sent == 0 ? Action::Cycle : sent == 2 ? Action::Warmer : Action::Dimmer));
    const auto& state = *service.estimatedState(id);
    assert(state.mode == (sent == 0 ? EstimatedMode::Night : EstimatedMode::Normal));
    assert(state.power == EstimatedPower::On && state.brightness == kUnknownNativeLevel);
    assert(state.temperature == (sent == 8 ? 0 : kUnknownNativeLevel));
  }
  CommandService service;
  powerOn(service, id);
  expectSequence(7, RadioOutcome::Uncertain);  // Temperature completed; first Dimmer is uncertain.
  const auto result = service.calibrate(id, CalibrationKind::Full);
  expect({});
  assert(result.status == ExecutionStatus::CommandFailed && result.sentCount == 7);
  assert(result.lastCommand.action == Action::Dimmer && result.lastCommand.radio.outcome == RadioOutcome::Uncertain);
  const auto& state = *service.estimatedState(id);
  assert(state.power == EstimatedPower::Unknown && state.mode == EstimatedMode::Unknown);
  assert(state.temperature == kUnknownNativeLevel && state.brightness == kUnknownNativeLevel);
}

void targetExecution() {
  CommandService service;
  const DeviceId id = DeviceId::CornerRight;
  const auto brightness = LightingDimension::Brightness;
  const auto temperature = LightingDimension::Temperature;
  powerOn(service, id);
  expect({});
  assert(service.executeTarget(id, brightness, 50).refusal == PlanStatus::NormalModeNotEstablished);
  expectSend();
  assert(service.execute(id, Action::Cycle).status == CommandStatus::Sent);
  expect({});
  assert(service.executeTarget(id, brightness, 50).refusal == PlanStatus::UnknownCurrentLevel);
  assert(service.executeTarget(id, temperature, -1).refusal == PlanStatus::InvalidRequest);
  checkFullCalibration(service, id, 6, 0, 0x98CA82, 0x98CA3C);
  assert(service.executeTarget(id, brightness, 0).status == ExecutionStatus::AlreadyAtTarget);

  const auto runTarget = [&](LightingDimension dimension, int percent, unsigned int count, uint32_t word) {
    const size_t first = words.size();
    expectSequence(count);
    const auto result = service.executeTarget(id, dimension, percent);
    expect({});
    assert(result.status == ExecutionStatus::Completed && result.sentCount == count);
    assert(words.size() == first + count);
    for (size_t i = first; i < words.size(); ++i) assert(words[i] == word);
  };
  runTarget(brightness, 100, 6, 0x98CA2F);
  runTarget(brightness, 50, 3, 0x98CA3C);
  assert(service.estimatedState(id)->brightness == 3 && service.estimatedState(id)->temperature == 0);
  runTarget(temperature, 100, 6, 0x98CA77);
  runTarget(temperature, 50, 3, 0x98CA82);
  assert(service.estimatedState(id)->brightness == kUnknownNativeLevel);
  assert(service.estimatedState(id)->temperature == 3);
  assert(service.executeTarget(id, brightness, 50).refusal == PlanStatus::UnknownCurrentLevel);
  assert(service.executeTarget(id, temperature, 50).status == ExecutionStatus::AlreadyAtTarget);

  expectSequence(1, RadioOutcome::FailedBeforeEmission);
  const auto partial = service.executeTarget(id, temperature, 100);
  expect({});
  assert(partial.status == ExecutionStatus::CommandFailed && partial.sentCount == 1);
  assert(service.estimatedState(id)->temperature == 4);
  expectSequence(0, RadioOutcome::Uncertain);
  const auto uncertain = service.executeTarget(id, temperature, 100);
  expect({});
  assert(uncertain.status == ExecutionStatus::CommandFailed && uncertain.sentCount == 0);
  assert(service.estimatedState(id)->temperature == kUnknownNativeLevel);
  assert(service.estimatedState(id)->power == EstimatedPower::Unknown);
  assert(service.executeTarget(id, temperature, 100).refusal == PlanStatus::DeviceNotEstimatedOn);
}

void serialLighting() {
  expect({});
  for (const char* invalid : {"r11", "state a", "cal a", "cal r t", "state r x", "set r b 101",
                              "set r b -1", "set r b +1", "set r b 1.0", "set r b 1000",
                              "set r b 1 x", "set rr b 1", "set r x 1", "set r b"}) {
    serial(invalid);
  }
  Serial.input = std::string(33, ' ') + "set r b 50\n";
  for (int i = 0; i < 3; ++i) loop();
  assert(Serial.input.empty() && words.empty());
  Serial.input = " StA";
  loop();
  assert(Serial.input.empty());
  serial("Te R\r");
  serial("cal r");
  expectSend();
  serial("r1");
  expect({});
  serial("cal r b");
  expectSequence(13);
  serial(" cal  r ");
  expect({});
  serial("set r b +50");
  serial("set r b 50 x");
  expectSequence(3);
  serial("set r b 50");
  expectSequence(0, RadioOutcome::FailedBeforeEmission);
  serial("set r t 100");
  expectSequence(6);
  serial("set r t 100");
  expect({});
  serial("set r b 50");
  expectSequence(6);
  serial("cal r b");
  expect({});
  serial("state r");
  expectSend();
  serial("r0");
}

void prepareBatchDevice(CommandService& service, DeviceId id) {
  const bool strip = id == DeviceId::LedStrip;
  const uint32_t address = static_cast<uint32_t>(findDeviceById(id)->address) << 8;
  powerOn(service, id);
  checkFullCalibration(service, id, strip ? 10 : 6, address | (strip ? 0x04 : 0x5E),
                       address | (strip ? 0x04 : 0x82), address | (strip ? 0x0F : 0x3C));
}

void batchTargets() {
  CommandService service;
  const auto all = DeviceSelection::all();
  for (const auto& device : kDevices) prepareBatchDevice(service, device.id);
  size_t first = words.size();
  auto gaps = lightingDelays;
  expectSequence(28);
  auto result = service.executeSelectedTargets(all, LightingDimension::Brightness, 100);
  expect({});
  assert(result.status == BatchStatus::Completed && result.count == 4);
  for (size_t i = 0; i < result.count; ++i) {
    const auto& item = result.devices[i];
    const bool strip = i == 3;
    assert(item.id == kDevices[i].id && item.status == BatchDeviceStatus::Completed);
    assert(item.target.sentCount == (strip ? 10 : 6));
    assert(service.estimatedState(item.id)->brightness == (strip ? 10 : 6));
    const uint32_t word = (static_cast<uint32_t>(kDevices[i].address) << 8) | (strip ? 0x0D : 0x2F);
    for (unsigned int step = 0; step < item.target.sentCount; ++step) assert(words.at(first++) == word);
  }
  assert(words.size() == first && lightingDelays == gaps + 27);
  result = service.executeSelectedTargets(all, LightingDimension::Brightness, 100);
  assert(result.status == BatchStatus::Completed && result.count == 4);
  for (const auto& item : result.devices) assert(item.status == BatchDeviceStatus::AlreadyAtTarget);
  assert(words.size() == first && lightingDelays == gaps + 27);

  DeviceSelection selected;
  assert(selected.add(DeviceId::LedStrip) && selected.add(DeviceId::CornerLeft));
  assert(!selected.add(DeviceId::CornerLeft) && !selected.add(static_cast<DeviceId>(255)));
  gaps = lightingDelays;
  expectSequence(13);
  result = service.executeSelectedTargets(selected, LightingDimension::Temperature, 80);
  expect({});
  assert(result.status == BatchStatus::Completed && result.count == 2);
  assert(result.devices[0].id == DeviceId::CornerLeft && result.devices[0].target.sentCount == 5);
  assert(result.devices[1].id == DeviceId::LedStrip && result.devices[1].target.sentCount == 8);
  for (int i = 0; i < 5; ++i) assert(words.at(first++) == 0x9E0C77);
  for (int i = 0; i < 8; ++i) assert(words.at(first++) == 0xBE5C05);
  assert(words.size() == first && lightingDelays == gaps + 12);
  assert(service.estimatedState(DeviceId::CornerLeft)->temperature == 5);
  assert(service.estimatedState(DeviceId::LedStrip)->temperature == 8);
  assert(service.estimatedState(DeviceId::CornerRight)->temperature == 0);
  assert(service.estimatedState(DeviceId::Spiral)->temperature == 0);
  assert(service.estimatedState(DeviceId::CornerRight)->brightness == 6);
  assert(service.estimatedState(DeviceId::Spiral)->brightness == 6);
}

void batchPreflight() {
  CommandService service;
  const auto all = DeviceSelection::all();
  const auto brightness = LightingDimension::Brightness;
  expectSend();
  assert(service.execute(DeviceId::CornerLeft, Action::Off).status == CommandStatus::Sent);
  expect({});
  auto result = service.executeSelectedTargets(all, brightness, 50);
  assert(result.status == BatchStatus::NoEligibleDevices && result.count == 4);
  assert(result.devices[0].status == BatchDeviceStatus::SkippedUnknownPower);
  assert(result.devices[1].status == BatchDeviceStatus::SkippedOff);
  assert(service.executeSelectedTargets(all, brightness, 101).status == BatchStatus::InvalidRequest);
  assert(service.executeSelectedTargets(all, static_cast<LightingDimension>(255), 50).status == BatchStatus::InvalidRequest);
  assert(service.executeSelectedTargets({}, brightness, 50).status == BatchStatus::InvalidRequest);

  prepareBatchDevice(service, DeviceId::CornerRight);
  powerOn(service, DeviceId::Spiral);
  powerOn(service, DeviceId::LedStrip);
  expectSend();
  assert(service.execute(DeviceId::LedStrip, Action::Warmer).status == CommandStatus::Sent);
  expect({});
  const auto beforeWords = words.size();
  const auto beforeDelays = lightingDelays;
  result = service.executeSelectedTargets(all, brightness, 50);
  assert(result.status == BatchStatus::PreflightRejected && result.count == 4);
  assert(result.devices[0].status == BatchDeviceStatus::NotAttempted);
  assert(result.devices[1].status == BatchDeviceStatus::SkippedOff);
  assert(result.devices[2].status == BatchDeviceStatus::Rejected);
  assert(result.devices[2].target.refusal == PlanStatus::NormalModeNotEstablished);
  assert(result.devices[3].status == BatchDeviceStatus::Rejected);
  assert(result.devices[3].target.refusal == PlanStatus::UnknownCurrentLevel);
  assert(words.size() == beforeWords && lightingDelays == beforeDelays);
  assert(service.estimatedState(DeviceId::CornerRight)->brightness == 0);
}

void batchInterrupted() {
  for (const auto failure : {RadioOutcome::FailedBeforeEmission, RadioOutcome::Uncertain}) {
    CommandService service;
    for (const auto& device : kDevices) prepareBatchDevice(service, device.id);
    const auto first = words.size();
    const auto gaps = lightingDelays;
    expectSequence(4, failure);
    const auto result = service.executeSelectedTargets(DeviceSelection::all(), LightingDimension::Brightness, 50);
    expect({});
    assert(result.status == BatchStatus::Interrupted && result.count == 4);
    assert(result.devices[0].status == BatchDeviceStatus::Completed && result.devices[0].target.sentCount == 3);
    assert(result.devices[1].status == BatchDeviceStatus::Failed && result.devices[1].target.sentCount == 1);
    assert(result.devices[1].target.lastCommand.radio.outcome == failure);
    assert(result.devices[2].status == BatchDeviceStatus::NotAttempted);
    assert(result.devices[3].status == BatchDeviceStatus::NotAttempted);
    const bool uncertain = failure == RadioOutcome::Uncertain;
    assert(words.size() == first + (uncertain ? 5 : 4) && lightingDelays == gaps + 4);
    assert(service.estimatedState(DeviceId::CornerRight)->brightness == 3);
    assert(service.estimatedState(DeviceId::CornerLeft)->brightness == (uncertain ? kUnknownNativeLevel : 1));
    assert(service.estimatedState(DeviceId::Spiral)->brightness == 0);
    assert(service.estimatedState(DeviceId::LedStrip)->brightness == 0);
  }
}

void serialBatch() {
  const auto submit = [](const std::string& line) {
    Serial.input = line + '\n';
    for (int i = 0; i < 3 && !Serial.input.empty(); ++i) loop();
    assert(Serial.input.empty());
  };
  expect({});
  for (const char* invalid : {"set a b 50 rR", "set a b 50 a", "set a b 50 rltsr", "set a b 50 r l",
                              "set a b 50 rl ?", "set r b 50 rl", "set a b -1 rl", "set a t 101",
                              "set a b 50 r/", "set a b 50 s\tt"}) submit(invalid);
  submit(std::string(20, ' ') + "set a b 50 rl");  // 33 bytes before LF.
  assert(words.empty());
  serial("set a b 50");
  expectSend();
  serial("r1");
  expectSend();
  serial("l0");
  expectSequence(13);
  serial("cal r");
  expect({});
  submit(std::string(20, ' ') + "set a b 0 rl");  // Exactly 32 bytes before LF.
  expectSequence(3);
  serial(" SeT A B 50 LR\r");
  expectSequence(5);
  serial("set a t 80 rlt");
  expect({});
  serial("set a t 80");
  serial("set a b 50");
  expectSequence(0, RadioOutcome::Uncertain);
  serial("set a t 100");
  expectSequence(4);
  serial("a1");
  expectSequence(4);
  serial("a0");
  expect({});
}

struct SceneFixture {
  SceneId id;
  const char* key;
  const char* name;
  int percents[4];
  int levels[4];  // -1 is off, not a normalized brightness.
};

const SceneFixture kSceneFixtures[] = {
  {SceneId::Cozy, "cozy", "Cozy", {75, 75, 50, -1}, {5, 5, 3, -1}},
  {SceneId::Movie, "movie", "Movie", {-1, -1, -1, 50}, {-1, -1, -1, 5}},
  {SceneId::Gaming, "gaming", "Gaming", {75, 75, -1, 75}, {5, 5, -1, 8}},
  {SceneId::Hangout, "hangout", "Hangout", {100, 100, 50, 50}, {6, 6, 3, 5}},
  {SceneId::LateNight, "late-night", "Late Night", {30, 30, -1, -1}, {2, 2, -1, -1}},
  {SceneId::Ambient, "ambient", "Ambient", {-1, -1, 30, 30}, {-1, -1, 2, 3}},
};

void checkStartupScene(const SceneFixture& fixture, TemperaturePreference preference) {
  CommandService service;
  std::vector<uint32_t> expectedWords;
  const uint32_t bases[] = {0x98CA00, 0x9E0C00, 0x08C500, 0xBE5C00};
  unsigned int counts[4]{};
  for (size_t i = 0; i < 4; ++i) {
    const auto first = expectedWords.size();
    const bool strip = i == 3;
    const unsigned int steps = strip ? 10 : 6;
    const auto base = bases[i];
    if (fixture.levels[i] < 0) {
      expectedWords.push_back(base | (strip ? 0x02 : 0x1A));
    } else {
      expectedWords.push_back(base | (strip ? 0x01 : 0x41));
      expectedWords.push_back(base | (strip ? 0x04 : 0x5E));
      expectedWords.insert(expectedWords.end(), steps, base | (strip ? 0x04 : 0x82));
      if (preference == TemperaturePreference::Cool) {
        expectedWords.insert(expectedWords.end(), steps, base | (strip ? 0x05 : 0x77));
      }
      expectedWords.insert(expectedWords.end(), steps, base | (strip ? 0x0F : 0x3C));
      expectedWords.insert(expectedWords.end(), fixture.levels[i], base | (strip ? 0x0D : 0x2F));
    }
    counts[i] = expectedWords.size() - first;
  }
  if (preference == TemperaturePreference::Cool) assert(expectedWords.size() == 112);
  if (preference == TemperaturePreference::Warm && fixture.id == SceneId::Hangout) assert(expectedWords.size() == 84);
  const auto first = words.size();
  const auto delays = lightingDelays;
  expectSequence(expectedWords.size());
  const auto result = preference == TemperaturePreference::Warm
    ? service.activateScene(fixture.id) : service.activateScene(fixture.id, preference);
  expect({});
  assert(result.status == SceneStatus::Completed);
  assert(std::vector<uint32_t>(words.begin() + first, words.end()) == expectedWords);
  assert(lightingDelays == delays + expectedWords.size() - 1);
  for (size_t i = 0; i < 4; ++i) {
    const auto& item = result.devices[i];
    assert(item.id == static_cast<DeviceId>(i) && item.status == SceneDeviceStatus::Completed);
    assert(item.execution.sentCount == counts[i]);
    const auto& estimate = *service.estimatedState(item.id);
    if (fixture.levels[i] < 0) {
      assert(estimate.power == EstimatedPower::Off && estimate.brightness == kUnknownNativeLevel);
    } else {
      assert(estimate.power == EstimatedPower::On && estimate.mode == EstimatedMode::Normal);
      assert(estimate.brightness == fixture.levels[i]);
      assert(estimate.temperature == (preference == TemperaturePreference::Warm ? 0 : i == 3 ? 10 : 6));
    }
  }
  const auto repeat = service.activateScene(fixture.id, preference);
  assert(repeat.status == SceneStatus::Completed);
  for (const auto& device : repeat.devices) {
    assert(device.status == SceneDeviceStatus::Skipped && device.execution.sentCount == 0);
  }
  assert(words.size() == first + expectedWords.size() && lightingDelays == delays + expectedWords.size() - 1);
}

void sceneDefinitions() {
  CommandService service;
  expect({});
  assert(service.activateScene(static_cast<SceneId>(200)).status == SceneStatus::InvalidRequest);
  assert(service.activateScene(SceneId::Cozy, static_cast<TemperaturePreference>(1)).status == SceneStatus::InvalidRequest);
  assert(words.empty() && lightingDelays == 0);
  SerialLineParser parser;
  for (const auto& fixture : kSceneFixtures) {
    const auto* scene = findScene(fixture.id);
    assert(scene != nullptr && std::string(scene->name) == fixture.name && std::string(scene->key) == fixture.key);
    for (size_t i = 0; i < 4; ++i) {
      assert(scene->targets[i].on == (fixture.percents[i] >= 0));
      assert(scene->targets[i].brightnessPercent == (fixture.percents[i] < 0 ? 0 : fixture.percents[i]));
    }
    for (char byte : std::string("scene ") + fixture.key) {
      assert(parser.push(byte).kind == SerialLineKind::Pending);
    }
    const auto line = parser.push('\n');
    assert(line.kind == SerialLineKind::Scene && line.scene == fixture.id);
    checkStartupScene(fixture, TemperaturePreference::Warm);
  }
  checkStartupScene(kSceneFixtures[3], TemperaturePreference::Cool);
}

void sceneReuse() {
  CommandService service;
  expectSequence(30);  // Movie: three OFF sends; strip enters, homes and brightens.
  assert(service.activateScene(SceneId::Movie).status == SceneStatus::Completed);
  expectSequence(20);  // Five cooler, ten dimmer to recalibrate brightness, then five brighter.
  const auto first = words.size();
  const auto neutral = service.activateScene(SceneId::Movie, TemperaturePreference::Neutral);
  expect({});
  assert(neutral.status == SceneStatus::Completed && neutral.devices[3].execution.sentCount == 20);
  for (size_t i = 0; i < 3; ++i) assert(neutral.devices[i].status == SceneDeviceStatus::Skipped);
  assert(words.size() == first + 20);
  for (size_t i = 0; i < 20; ++i) assert(words[first + i] == (i < 5 ? 0xBE5C05 : i < 15 ? 0xBE5C0F : 0xBE5C0D));
  assert(service.estimatedState(DeviceId::LedStrip)->temperature == 5);
  assert(service.estimatedState(DeviceId::LedStrip)->brightness == 5);
  expectSend();
  assert(service.execute(DeviceId::LedStrip, Action::Brighter).status == CommandStatus::Sent);
  expectSequence(1);
  assert(service.activateScene(SceneId::Movie, TemperaturePreference::Neutral).devices[3].execution.sentCount == 1);
  expect({});
  assert(words.back() == 0xBE5C0F && service.estimatedState(DeviceId::LedStrip)->brightness == 5);

  // Both corners come on for Late Night, then go their separate ways.
  expectSequence(33);
  assert(service.activateScene(SceneId::LateNight).status == SceneStatus::Completed);
  expectSequence(2);
  assert(service.execute(DeviceId::CornerRight, Action::Off).status == CommandStatus::Sent);
  assert(service.execute(DeviceId::CornerLeft, Action::Brighter).status == CommandStatus::Sent);
  expect({});
  assert(words[words.size() - 2] == 0x98CA1A && words.back() == 0x9E0C2F);
  assert(service.estimatedState(DeviceId::CornerRight)->power == EstimatedPower::Off);
  assert(service.estimatedState(DeviceId::CornerLeft)->power == EstimatedPower::On);
  assert(service.estimatedState(DeviceId::CornerLeft)->brightness == 3);
}

void sceneInterruption() {
  for (const auto failure : {RadioOutcome::FailedBeforeEmission, RadioOutcome::Uncertain}) {
    CommandService service;
    expectSequence(30);
    assert(service.activateScene(SceneId::Movie).status == SceneStatus::Completed);
    const auto first = words.size();
    const auto gaps = lightingDelays;
    expectSequence(27, failure);  // Right completed (20); left is in temperature homing (7 successful).
    const auto result = service.activateScene(SceneId::Hangout);
    expect({});
    assert(result.status == SceneStatus::Interrupted);
    assert(result.devices[0].status == SceneDeviceStatus::Completed && result.devices[0].execution.sentCount == 20);
    const auto& failed = result.devices[1];
    assert(failed.status == SceneDeviceStatus::Failed && failed.execution.sentCount == 7);
    assert(failed.execution.lastCommand.action == Action::Warmer && failed.execution.lastCommand.radio.outcome == failure);
    assert(result.devices[2].status == SceneDeviceStatus::NotAttempted);
    assert(result.devices[3].status == SceneDeviceStatus::NotAttempted);
    const bool uncertain = failure == RadioOutcome::Uncertain;
    assert(words.size() == first + (uncertain ? 28 : 27) && lightingDelays == gaps + 27);
    assert(service.estimatedState(DeviceId::CornerRight)->brightness == 6);
    assert(service.estimatedState(DeviceId::CornerLeft)->temperature == kUnknownNativeLevel);
    assert(service.estimatedState(DeviceId::CornerLeft)->power ==
           (uncertain ? EstimatedPower::Unknown : EstimatedPower::On));
    assert(service.estimatedState(DeviceId::Spiral)->power == EstimatedPower::Off);
    const auto& strip = *service.estimatedState(DeviceId::LedStrip);
    assert(strip.power == EstimatedPower::On && strip.temperature == 0 && strip.brightness == 5);
  }
}

void serialScenes() {
  expect({});
  for (const auto* invalid : {"scene", "scene x", "scene movie x", "scene movie!", "scene late n",
                              "scene\tmovie"}) serial(invalid);
  Serial.input = "scene movie warm\n";
  loop();
  assert(Serial.input == "\n" && words.empty());
  loop();
  assert(Serial.input.empty() && words.empty());
  Serial.input = std::string(23, ' ') + "scene movie\n";  // 34 bytes before LF.
  for (int i = 0; i < 3; ++i) loop();
  assert(Serial.input.empty() && words.empty());
  Serial.input = " ScEnE   ";
  loop();
  assert(Serial.input.empty() && words.empty());
  expectSequence(30);
  serial("MoViE \r");
  expect({});
  serial("scene movie");
  expectSequence(0, RadioOutcome::Uncertain);
  serial("scene cozy");
  expect({});
  serial("state r");
}

DeviceSelection only(DeviceId id) {
  DeviceSelection selection;
  assert(selection.add(id));
  return selection;
}

void temperatureLevels() {
  for (const auto& device : kDevices) {
    CommandService service;
    const auto id = device.id;
    const auto selection = only(id);
    const bool strip = id == DeviceId::LedStrip;
    const unsigned int span = strip ? 10 : 6;
    const uint32_t base = static_cast<uint32_t>(device.address) << 8;
    prepareBatchDevice(service, id);
    for (unsigned int brightness = 0; brightness <= span; ++brightness) {
      if (brightness != 0) {
        expectSend();
        assert(service.execute(id, Action::Brighter).status == CommandStatus::Sent);
      }
      for (const auto preference : {TemperaturePreference::Neutral, TemperaturePreference::Cool,
                                    TemperaturePreference::Warm}) {
        const bool warmer = preference == TemperaturePreference::Warm;
        const auto first = words.size();
        const auto gaps = lightingDelays;
        const unsigned int tempSteps = warmer ? span : span / 2;
        const unsigned int sends = tempSteps + span + brightness;
        expectSequence(sends);
        const auto batch = service.setTemperaturePreference(preference, selection);
        expect({});
        assert(batch.status == BatchStatus::Completed && batch.count == 1 && batch.devices[0].id == id);
        assert(batch.devices[0].status == BatchDeviceStatus::Completed && batch.devices[0].target.sentCount == sends);
        assert(lightingDelays == gaps + sends - 1 && words.size() == first + sends);
        const auto temperatureWord = base | (warmer ? (strip ? 0x04 : 0x82) : (strip ? 0x05 : 0x77));
        for (unsigned int i = 0; i < sends; ++i) {
          assert(words[first + i] == (i < tempSteps ? temperatureWord :
                 i < tempSteps + span ? base | (strip ? 0x0F : 0x3C) : base | (strip ? 0x0D : 0x2F)));
        }
        const auto& state = *service.estimatedState(id);
        assert(state.power == EstimatedPower::On && state.mode == EstimatedMode::Normal);
        assert(state.brightness == brightness);
        assert(state.temperature == (warmer ? 0 : preference == TemperaturePreference::Neutral ? span / 2 : span));
        assert(service.temperaturePreference() == preference);
      }
    }
  }
}

void temperatureSelection() {
  CommandService service;
  const auto all = DeviceSelection::all();
  const auto right = DeviceId::CornerRight;
  const auto left = DeviceId::CornerLeft;
  const auto spiral = DeviceId::Spiral;
  const auto strip = DeviceId::LedStrip;
  const auto neutral = TemperaturePreference::Neutral;
  const auto cool = TemperaturePreference::Cool;
  assert(service.temperaturePreference() == TemperaturePreference::Warm);
  expect({});
  assert(service.setTemperaturePreference(static_cast<TemperaturePreference>(1), all).status == BatchStatus::InvalidRequest);
  assert(service.setTemperaturePreference(neutral, {}).status == BatchStatus::InvalidRequest);
  assert(service.temperaturePreference() == TemperaturePreference::Warm);
  auto batch = service.setTemperaturePreference(cool, all);
  assert(batch.status == BatchStatus::NoEligibleDevices && batch.count == 4 && words.empty() && lightingDelays == 0);
  assert(service.temperaturePreference() == cool);
  for (const auto& item : batch.devices) assert(item.status == BatchDeviceStatus::SkippedUnknownPower);

  prepareBatchDevice(service, right);
  prepareBatchDevice(service, strip);
  expectSend();
  assert(service.execute(left, Action::Off).status == CommandStatus::Sent);
  auto selection = only(right);
  assert(selection.add(left) && selection.add(spiral));
  expectSequence(9);
  batch = service.setTemperaturePreference(neutral, selection);
  expect({});
  assert(batch.status == BatchStatus::Completed && batch.count == 3 && service.temperaturePreference() == neutral);
  assert(batch.devices[0].id == right && batch.devices[0].status == BatchDeviceStatus::Completed);
  assert(batch.devices[1].id == left && batch.devices[1].status == BatchDeviceStatus::SkippedOff);
  assert(batch.devices[2].id == spiral && batch.devices[2].status == BatchDeviceStatus::SkippedUnknownPower);
  assert(service.estimatedState(right)->temperature == 3);
  assert(service.estimatedState(left)->power == EstimatedPower::Off);
  assert(service.estimatedState(spiral)->power == EstimatedPower::Unknown);
  assert(service.estimatedState(strip)->power == EstimatedPower::On && service.estimatedState(strip)->temperature == 0);
  assert(service.estimatedState(strip)->brightness == 0);

  // An ordinary temperature target invalidates brightness; a matching preference still needs no RF.
  expectSequence(3);
  assert(service.executeTarget(right, LightingDimension::Temperature, 100).status == ExecutionStatus::Completed);
  expect({});
  assert(service.estimatedState(right)->brightness == kUnknownNativeLevel);
  const auto first = words.size();
  batch = service.setTemperaturePreference(cool, only(right));
  assert(batch.status == BatchStatus::Completed && batch.devices[0].status == BatchDeviceStatus::AlreadyAtTarget);
  assert(service.temperaturePreference() == cool && words.size() == first);
  assert(service.estimatedState(right)->brightness == kUnknownNativeLevel);

  // The earlier right-only scope does not exclude the strip from scene activation.
  expectSequence(27);
  const auto scene = service.activateScene(SceneId::Movie);
  expect({});
  assert(scene.status == SceneStatus::Completed && scene.devices[3].execution.sentCount == 25);
  assert(service.estimatedState(right)->power == EstimatedPower::Off);
  assert(service.estimatedState(strip)->temperature == 10 && service.estimatedState(strip)->brightness == 5);
  assert(service.temperaturePreference() == cool);
}

void temperaturePreflight() {
  CommandService service;
  const auto right = DeviceId::CornerRight;
  const auto left = DeviceId::CornerLeft;
  const auto spiral = DeviceId::Spiral;
  const auto strip = DeviceId::LedStrip;
  prepareBatchDevice(service, right);
  prepareBatchDevice(service, left);
  powerOn(service, spiral);
  powerOn(service, strip);
  expectSequence(3);
  assert(service.execute(left, Action::Cooler).status == CommandStatus::Sent);
  assert(service.execute(spiral, Action::Cycle).status == CommandStatus::Sent);
  assert(service.execute(strip, Action::Night).status == CommandStatus::Sent);
  expect({});
  const auto first = words.size();
  const auto gaps = lightingDelays;
  const auto batch = service.setTemperaturePreference(TemperaturePreference::Cool, DeviceSelection::all());
  assert(batch.status == BatchStatus::PreflightRejected && batch.count == 4);
  assert(batch.devices[0].status == BatchDeviceStatus::NotAttempted);
  for (size_t i = 1; i < 4; ++i) assert(batch.devices[i].status == BatchDeviceStatus::Rejected);
  assert(batch.devices[1].target.refusal == PlanStatus::UnknownCurrentLevel);  // Missing brightness only.
  assert(batch.devices[2].target.refusal == PlanStatus::UnknownCurrentLevel);  // Missing temperature.
  assert(batch.devices[3].target.refusal == PlanStatus::NormalModeNotEstablished);
  assert(words.size() == first && lightingDelays == gaps);
  assert(service.temperaturePreference() == TemperaturePreference::Warm);
  assert(service.estimatedState(right)->temperature == 0 && service.estimatedState(right)->brightness == 0);
}

void temperatureInterruption() {
  for (const unsigned int leftSent : {2u, 8u, 13u}) {
    for (const auto outcome : {RadioOutcome::FailedBeforeEmission, RadioOutcome::Uncertain}) {
      CommandService service;
      const auto all = DeviceSelection::all();
      const auto left = DeviceId::CornerLeft;
      assert(service.setTemperaturePreference(TemperaturePreference::Neutral, all).status == BatchStatus::NoEligibleDevices);
      for (const auto& device : kDevices) prepareBatchDevice(service, device.id);
      expectSequence(3);
      assert(service.executeTarget(left, LightingDimension::Brightness, 50).status == ExecutionStatus::Completed);
      const auto first = words.size();
      const auto gaps = lightingDelays;
      // Right finishes (12); left fails in temperature, homing, or brightness restoration.
      expectSequence(12 + leftSent, outcome);
      const auto batch = service.setTemperaturePreference(TemperaturePreference::Cool, all);
      expect({});
      assert(batch.status == BatchStatus::Interrupted && batch.count == 4);
      assert(batch.devices[0].status == BatchDeviceStatus::Completed && batch.devices[0].target.sentCount == 12);
      const auto& failed = batch.devices[1];
      assert(failed.status == BatchDeviceStatus::Failed && failed.target.sentCount == leftSent);
      assert(failed.target.lastCommand.action == (leftSent == 2 ? Action::Cooler :
                                                leftSent == 8 ? Action::Dimmer : Action::Brighter));
      assert(failed.target.lastCommand.radio.outcome == outcome);
      assert(batch.devices[2].status == BatchDeviceStatus::NotAttempted);
      assert(batch.devices[3].status == BatchDeviceStatus::NotAttempted);
      const bool uncertain = outcome == RadioOutcome::Uncertain;
      assert(words.size() == first + 12 + leftSent + (uncertain ? 1 : 0) && lightingDelays == gaps + 12 + leftSent);
      assert(service.temperaturePreference() == TemperaturePreference::Neutral);
      const auto& rightState = *service.estimatedState(DeviceId::CornerRight);
      assert(rightState.temperature == 6 && rightState.brightness == 0 && rightState.power == EstimatedPower::On);
      const auto& state = *service.estimatedState(left);
      assert(state.temperature == (uncertain ? kUnknownNativeLevel : leftSent == 2 ? 2 : 6));
      assert(state.brightness == (uncertain || leftSent != 13 ? kUnknownNativeLevel : 1));
      assert(state.power == (uncertain ? EstimatedPower::Unknown : EstimatedPower::On));
      for (const auto id : {DeviceId::Spiral, DeviceId::LedStrip}) {
        const auto& later = *service.estimatedState(id);
        assert(later.power == EstimatedPower::On && later.temperature == 0 && later.brightness == 0);
      }
    }
  }
}

void temperatureMaximum() {
  CommandService service;
  for (const auto& device : kDevices) {
    prepareBatchDevice(service, device.id);
    expectSequence(device.id == DeviceId::LedStrip ? 10 : 6);
    assert(service.executeTarget(device.id, LightingDimension::Brightness, 100).status == ExecutionStatus::Completed);
  }
  const auto first = words.size();
  const auto gaps = lightingDelays;
  expectSequence(84);
  const auto batch = service.setTemperaturePreference(TemperaturePreference::Cool, DeviceSelection::all());
  expect({});
  assert(batch.status == BatchStatus::Completed && batch.count == 4);
  assert(words.size() == first + 84 && lightingDelays == gaps + 83);
  for (const auto& item : batch.devices) {
    const int span = item.id == DeviceId::LedStrip ? 10 : 6;
    assert(item.status == BatchDeviceStatus::Completed && item.target.sentCount == 3 * span);
    assert(service.estimatedState(item.id)->brightness == span && service.estimatedState(item.id)->temperature == span);
  }
}

void serialTemperature() {
  const auto submit = [](const std::string& line) {
    Serial.input = line + '\n';
    for (int i = 0; i < 3 && !Serial.input.empty(); ++i) loop();
    assert(Serial.input.empty());
  };
  expect({});
  serial("temp");
  submit(std::string(28, ' ') + "temp");  // Exactly 32 bytes before LF.
  for (const auto* invalid : {"temp 50", "temp r", "temp warm a", "temp neutral rr", "temp cool rLr",
                              "temp cool r l", "temp warm l x", "temp cool rlstx", "temp\tcool"}) submit(invalid);
  submit(std::string(20, ' ') + "temp neutral rl");  // Over the 32-byte input bound.
  assert(words.empty());
  submit(" TeMp   NeUtRaL \r");
  expectSequence(35);
  serial("scene movie");  // From unknown: three OFF sends, strip reaches Neutral at brightness 50%.
  expect({});
  serial("state t");
  serial("temp cool rl");  // Both corners estimated off; setting applies to later scenes only.
  serial("state t");
  expectSequence(20);
  serial("temp warm t");
  expectSequence(0, RadioOutcome::FailedBeforeEmission);
  serial("temp cool");
  expectSend();
  serial("tc");  // Direct temperature change leaves brightness unknown.
  expect({});
  serial("temp cool");
  serial("temp");
}

#undef loop

void rawSerial(const char* line) {
  Serial.input = std::string(line) + '\n';
  loop();
  assert(Serial.input.empty());
}

#if !defined(WAVORA_TEST_WIFI) || defined(WAVORA_TEST_WIFI_INCOMPLETE)
void serialNetDisabled() {
  rawSerial(" NeT \r");
  rawSerial("net extra");
  Serial.input = std::string(30, ' ') + "net\n";
  loop();
  assert(Serial.input.size() == 18);
  loop();
  assert(Serial.input.size() == 2);
  loop();
  assert(Serial.input.empty() && words.empty());
  expectSend();
  serial("r1");
#ifdef WAVORA_TEST_WIFI_INCOMPLETE
  assert(WiFi.starts == 0 && WiFi.stops == 0 && WiFi.STA.connectCalls == 0);
  assert(MDNS.begins == 0 && MDNS.ends == 0);
#endif
}
#else
void provideIpv4() {
  WiFi.STA.associated = WiFi.STA.ipv4 = true;
  WiFi.link = WL_CONNECTED;
}

void stationReady() {
  WiFi.STA.ready = true;
  WiFi.link = WL_DISCONNECTED;
}

void serialNetConnected() {
  rawSerial("net");
  assert(WiFi.starts == 1 && WiFi.STA.connectCalls == 0 && words.empty());
  stationReady();
  rawSerial("net");
  assert(WiFi.STA.connectCalls == 1 && WiFi.ipReads == 0);
  WiFi.STA.associated = true;
  WiFi.link = WL_IDLE_STATUS;  // Associated without IPv4 must not report connected.

  expectSend();
  duringSend = [] { mock_rtos::task().pauseDuringExecution(); };
  rawSerial("r1");
  mock_rtos::task().pump();
  assert(words.empty());
  rawSerial("net");
  rawSerial("jobs");
  rawSerial("state r");
  rawSerial("temp");
  mock_rtos::task().pump();
  rawSerial("state r");  // Drain completion and see the newly published snapshot.
  assert(words.size() == 1 && WiFi.STA.connectCalls == 1 && WiFi.stops == 0);
  assert(MDNS.begins == 0 && MDNS.ends == 0);

  provideIpv4();
  rawSerial("net");
  WiFi.signal = 0;
  rawSerial("net");
  assert(WiFi.ipReads == 4 && WiFi.signalReads == 2);
  assert(MDNS.begins == 1 && MDNS.ends == 0 && MDNS.initialized);
  WiFi.link = WL_CONNECTION_LOST;
  rawSerial("net");
  WiFi.link = WL_CONNECTED;  // Late driver event cannot revive the application attempt.
  rawSerial("net");
  assert(WiFi.starts == 1 && WiFi.stops == 1 && WiFi.STA.connectCalls == 1);
  assert(WiFi.ipReads == 4 && WiFi.signalReads == 2 && words.size() == 1);
  assert(MDNS.begins == 1 && MDNS.ends == 1 && !MDNS.initialized);

  mockMillis = 1999;
  expectSend();
  duringSend = [] { mock_rtos::task().pauseDuringExecution(); };
  rawSerial("l1");
  mock_rtos::task().pump();
  rawSerial("net");
  assert(WiFi.starts == 1 && words.size() == 1);
  mockMillis = 2000;
  rawSerial("net");
  assert(WiFi.starts == 2 && WiFi.STA.connectCalls == 1);
  WiFi.STA.ready = true;
  rawSerial("net");  // The new interface bit alone is not the STA_START status.
  assert(WiFi.STA.connectCalls == 1);
  stationReady();
  rawSerial("net");
  WiFi.link = WL_CONNECTED;  // A stale status alone cannot finish the new attempt.
  rawSerial("net");
  assert(WiFi.STA.connectCalls == 2 && WiFi.ipReads == 4 && words.size() == 1);
  provideIpv4();
  rawSerial("net");
  rawSerial("jobs");
  rawSerial("state r");
  assert(WiFi.ipReads == 8 && words.size() == 1);
  assert(MDNS.begins == 2 && MDNS.ends == 1 && MDNS.initialized);
  mock_rtos::task().pump();
  rawSerial("state l");
  assert((words == std::vector<uint32_t>{0x98CA41, 0x9E0C41}));
}

void serialNetTimeout(bool stationNeverReady) {
  // Cross rollover during connection in one case, during backoff in the other.
  const uint32_t first = UINT32_MAX - (stationNeverReady ? 15500u : 100u);
  mockMillis = first;
  rawSerial("net");
  if (!stationNeverReady) stationReady();
  rawSerial("net");
  if (!stationNeverReady) WiFi.link = WL_NO_SSID_AVAIL;
  mockMillis = first + uint32_t{14999};
  rawSerial("net");
  assert(WiFi.stops == 0 && words.empty());
  mockMillis = first + uint32_t{15000};
  provideIpv4();  // Too late under the application deadline.
  rawSerial("net");
  rawSerial("net");
  assert(WiFi.starts == 1 && WiFi.stops == 1 && WiFi.ipReads == 0);
  assert(MDNS.begins == 0 && MDNS.ends == 0);
  assert(WiFi.STA.connectCalls == (stationNeverReady ? 0u : 1u));
  expectSend();
  serial("r1");
  mockMillis = first + uint32_t{16999};
  rawSerial("net");
  assert(WiFi.starts == 1);
  mockMillis = first + uint32_t{17000};
  rawSerial("net");
  stationReady();
  rawSerial("net");
  provideIpv4();
  rawSerial("net");
  assert(WiFi.starts == 2 && WiFi.stops == 1 && WiFi.ipReads == 2 && words.size() == 1);
  assert(MDNS.begins == 1 && MDNS.ends == 0 && MDNS.initialized);
}

void serialNetFailed(const std::string& scenario) {
  WiFi.startOk = scenario != "net-mode-failed";
  WiFi.STA.connectOk = scenario != "net-connect-failed";
  rawSerial("net");
  stationReady();
  rawSerial("net");
  WiFi.link = WL_CONNECT_FAILED;
  rawSerial("net");
  assert(WiFi.starts == 1 && WiFi.stops == 1 && WiFi.ipReads == 0 && words.empty());
  assert(WiFi.STA.connectCalls == (WiFi.startOk ? 1u : 0u));
  assert(MDNS.begins == 0 && MDNS.ends == 0);
  expectSend();
  serial("r1");
}

void serialNetBackoff() {
  WiFi.STA.connectOk = false;
  rawSerial("net");
  unsigned attempts = 0;
  for (const uint32_t delay : {2000u, 4000u, 8000u, 16000u, 32000u, 60000u, 60000u}) {
    stationReady();
    rawSerial("net");
    ++attempts;
    assert(WiFi.starts == attempts && WiFi.stops == attempts && WiFi.STA.connectCalls == attempts);
    mockMillis += delay - 1;
    rawSerial("net");
    assert(WiFi.starts == attempts);
    ++mockMillis;
    rawSerial("net");
    assert(WiFi.starts == attempts + 1);
  }
  WiFi.STA.connectOk = true;
  stationReady();
  rawSerial("net");
  provideIpv4();
  rawSerial("net");
  WiFi.link = WL_CONNECTION_LOST;
  rawSerial("net");
  mockMillis += 1999;
  rawSerial("net");
  assert(WiFi.starts == attempts + 1);
  ++mockMillis;
  rawSerial("net");
  assert(WiFi.starts == attempts + 2 && WiFi.stops == attempts + 1 && words.empty());
}

void serialNetShutdownFailed() {
  rawSerial("net");
  stationReady();
  rawSerial("net");
  WiFi.stopOk = false;
  mockMillis = 15000;
  rawSerial("net");
  assert(WiFi.active && WiFi.STA.attemptStarted && words.empty());
  provideIpv4();  // An old attempt could still complete; do not adopt it.
  WiFi.stopOk = true;
  mockMillis += 120000;
  rawSerial("net");
  assert(WiFi.starts == 1 && WiFi.stops == 1 && WiFi.STA.connectCalls == 1 && WiFi.ipReads == 0);
  expectSend();
  serial("r1");
}

void serialMdnsAddressChange() {
  rawSerial("net");
  stationReady();
  rawSerial("net");
  provideIpv4();
  for (auto& octet : WiFi.ip) octet = 0;
  rawSerial("net");
  assert(MDNS.begins == 0 && MDNS.ends == 0);
  WiFi.ip[0] = 192;
  WiFi.ip[2] = 2;
  WiFi.ip[3] = 10;
  rawSerial("net");
  assert(MDNS.begins == 1 && MDNS.ends == 0 && MDNS.initialized);
  WiFi.ip[3] = 11;
  rawSerial("net");
  assert(MDNS.begins == 2 && MDNS.ends == 1 && MDNS.initialized);
  for (unsigned i = 0; i < 32; ++i) loop();
  assert(MDNS.begins == 2 && MDNS.ends == 1);
  for (auto& octet : WiFi.ip) octet = 0;
  rawSerial("net");
  rawSerial("net");
  assert(MDNS.begins == 2 && MDNS.ends == 2 && !MDNS.initialized);
  assert(WiFi.starts == 1 && WiFi.stops == 0 && words.empty());
}

void serialMdnsRetry() {
  mockMillis = UINT32_MAX - 100;
  rawSerial("net");
  stationReady();
  rawSerial("net");
  MDNS.failure = FakeMDNS::Failure::Init;
  provideIpv4();
  rawSerial("net");
  assert(MDNS.begins == 1 && MDNS.ends == 1 && !MDNS.initialized);
  mockMillis += 4999;
  WiFi.ip[3] = 11;  // DHCP change must not bypass a pending discovery retry.
  rawSerial("net");
  assert(MDNS.begins == 1 && MDNS.ends == 1);
  ++mockMillis;
  MDNS.failure = FakeMDNS::Failure::Hostname;
  rawSerial("net");
  assert(MDNS.begins == 2 && MDNS.ends == 2 && !MDNS.initialized);
  assert(words.empty());
  expectSend();
  serial("r1");
  mockMillis += 4999;
  rawSerial("net");
  assert(MDNS.begins == 2 && MDNS.ends == 2);
  ++mockMillis;
  MDNS.failure = FakeMDNS::Failure::None;
  rawSerial("net");
  rawSerial("net");
  assert(MDNS.begins == 3 && MDNS.ends == 2 && MDNS.initialized);
  assert(WiFi.starts == 1 && WiFi.stops == 0 && WiFi.STA.connectCalls == 1);
  assert((words == std::vector<uint32_t>{0x98CA41}));
}
#endif

void serialWorker() {
  std::vector<Step> steps;
  for (int i = 0; i < 5; ++i) {
    steps.insert(steps.end(), {{Call::Standby, 0}, {Call::Frequency, 0}, {Call::DirectTx, 0},
                              {Call::Standby, i == 1 ? -30 : 0}});
    if (i == 1) steps.push_back({Call::Standby, 0});
  }
  expect(steps);
  duringSend = [] { mock_rtos::task().pauseDuringExecution(); };
  rawSerial("r1");
  assert(consumed == 0);
  mock_rtos::task().pump();
  assert(consumed == 3 && words.empty());
  rawSerial("state r");
  rawSerial("temp");
  for (const char* command : {"l1", "s1", "t1", "r0", "t0", "JOBS", "jobs extra"}) rawSerial(command);
  assert(consumed == 3 && words.empty());
  mock_rtos::task().pump();
  // Four unconsumed results prevent starting the fifth job.
  assert(words.size() == 4 && consumed + 4 == expected.size());
  rawSerial("state r");
  mock_rtos::task().pump();
  assert(words.size() == 5 && consumed == expected.size());
  rawSerial("state r");
  rawSerial("jobs");
  rawSerial("jobs");
  assert((words == std::vector<uint32_t>{0x98CA41, 0x9E0C41, 0x08C541, 0xBE5C01, 0x98CA1A}));
}

void serialResultContext() {
  rawSerial("temp cool");
  rawSerial("temp neutral");
  mock_rtos::task().pump();
  rawSerial("temp");  // Both results drain here, then the current snapshot.
  assert(words.empty());

  // Neither calibration nor targeting would be ready at admission. Earlier
  // FIFO jobs make them ready by the time they are executed.
  expectSequence(17);
  rawSerial("r1");
  rawSerial("cal r");
  rawSerial("set r b 50");
  assert(words.empty());
  mock_rtos::task().pump();
  rawSerial("state r");
  assert(words.size() == 17);
}

void serialWorkerUnavailable(bool failMutex) {
  mock_rtos::task().failCreate = !failMutex;
  mock_rtos::task().failMutex = failMutex;
  boot();
  rawSerial("r1");
  rawSerial("jobs");
  rawSerial("state r");
  rawSerial("temp");
  assert(words.empty());
}

void httpWorkerConcurrency() {
  static LightingWorker worker;
  expect({{Call::Begin, 0}, {Call::Ook, 0}, {Call::Power, 0}, {Call::Standby, 0}});
  worker.start();
  mock_rtos::task().pump();
  const auto right = DeviceId::CornerRight;
  const auto on = LightingRequest::individual(right, Action::On);
  const auto off = LightingRequest::individual(right, Action::Off);
  const auto first = worker.submitHttp(on);
  assert(first.available && first.job.status == AdmissionStatus::Accepted);
  expectSequence(5);
  duringSend = [] { mock_rtos::task().pauseDuringExecution(); };
  mock_rtos::task().pump();

  HttpJobId ids[2]{};
  auto caller = [&](size_t index) {
    HttpJobView view;
    assert(worker.lookupHttp(first.job.id, view) == HttpJobState::Executing);
    assert(view.snapshot.lastFinished == kNoRequest);
    assert(view.snapshot.devices[static_cast<size_t>(right)].power == EstimatedPower::Unknown);
    const auto admission = worker.submitHttp(off);
    assert(admission.available && admission.job.status == AdmissionStatus::Accepted);
    ids[index] = admission.job.id;
    assert(worker.lookupHttp(ids[index], view) == HttpJobState::Pending);
    assert(worker.submit(on).request.status == AdmissionStatus::Accepted);
  };
  std::thread a(caller, 0), b(caller, 1);
  a.join();
  b.join();
  assert(ids[0].sequence != ids[1].sequence);
  assert(worker.status().queue.pendingCount == 4);
  const auto pending = worker.readHttpJobs();
  assert(pending.boot == first.job.id.boot && pending.workerReady && pending.idsAvailable);
  assert(pending.pendingAvailable == 0 && pending.count == 3);
  assert(pending.jobs[0].state == HttpJobState::Executing && pending.jobs[0].sequence == first.job.id.sequence);
  assert(pending.jobs[1].state == HttpJobState::Pending && pending.jobs[2].state == HttpJobState::Pending);
  assert(pending.jobs[1].sequence < pending.jobs[2].sequence);
  const auto before = worker.readLighting();
  assert(before.boot == first.job.id.boot && before.active && before.snapshot.lastFinished == kNoRequest);
  assert(worker.submitHttp(off).job.status == AdmissionStatus::QueueFull);
  FinishedRequest serial{};
  assert(!worker.consumeNext(serial));

  std::thread reader([&] {
    for (size_t i = 0; i < 200; ++i) {
      HttpJobView view;
      const auto state = worker.lookupHttp(first.job.id, view);
      if (state == HttpJobState::Executing) {
        assert(view.snapshot.lastFinished == kNoRequest);
      } else {
        assert(state == HttpJobState::Completed && view.result.id == first.job.id.sequence);
        assert(view.snapshot.lastFinished >= view.result.id);
      }
      const auto lighting = worker.readLighting();
      const auto finished = lighting.snapshot.lastFinished;
      const auto expected = finished == kNoRequest ? EstimatedPower::Unknown :
          (finished == ids[0].sequence || finished == ids[1].sequence) ? EstimatedPower::Off : EstimatedPower::On;
      assert(lighting.snapshot.devices[static_cast<size_t>(right)].power == expected);
      assert(lighting.snapshot.devices[static_cast<size_t>(DeviceId::LedStrip)].power == EstimatedPower::Unknown);
    }
  });
  mock_rtos::task().pump();
  reader.join();
  assert(words.size() == 5 && worker.status().snapshot.lastFinished == 5);
  const auto after = worker.readLighting();
  const auto jobs = worker.readHttpJobs();
  assert(!after.active && after.snapshot.lastFinished == 5);
  assert(jobs.count == 3 && jobs.pendingAvailable == RequestScheduler::kPendingCapacity);
  for (size_t i = 0; i < jobs.count; ++i) assert(jobs.jobs[i].state == HttpJobState::Completed);
  for (const auto id : ids) {
    HttpJobView view;
    assert(worker.lookupHttp(id, view) == HttpJobState::Completed && view.result.id == id.sequence);
    assert(view.snapshot.lastFinished == 5);
  }
  for (int i = 0; i < 2; ++i) {
    assert(worker.consumeNext(serial));
    assert(serial.id != ids[0].sequence && serial.id != ids[1].sequence && serial.id != first.job.id.sequence);
  }
  assert(!worker.consumeNext(serial));

  SubmissionKey key{};
  key.bytes[0] = 1;
  HttpAdmission duplicates[] = {{AdmissionStatus::InvalidRequest, {}}, {AdmissionStatus::InvalidRequest, {}}};
  auto sameSubmission = [&](size_t index) {
    const auto admission = worker.submitHttp(on, key);
    assert(admission.available && admission.job.status == AdmissionStatus::Accepted);
    duplicates[index] = admission.job;
  };
  std::thread c(sameSubmission, 0), d(sameSubmission, 1);
  c.join();
  d.join();
  assert(duplicates[0].id.sequence == duplicates[1].id.sequence);
  assert((duplicates[0].existing == HttpJobState::Pending) != (duplicates[1].existing == HttpJobState::Pending));
  assert(worker.submitHttp(off, key).job.conflict && worker.status().queue.pendingCount == 1);
  const auto sendsBeforeDuplicate = words.size();
  expectSequence(1);
  mock_rtos::task().pump();
  assert(words.size() == sendsBeforeDuplicate + 1);
  assert(worker.submitHttp(on, key).job.existing == HttpJobState::Completed);
}

}  // namespace

int radioCall(RadioCall call) {
  assert(consumed < expected.size() && expected[consumed].call == call);
  if (call == Call::Standby) assert(gpioLevel == LOW);
  const int code = expected[consumed++].code;
  if (call == Call::DirectTx && code == 0) {
    frameBitsSeen = 0;
    frameWord = 0;
    if (duringSend != nullptr) {
      const auto hook = duringSend;
      duringSend = nullptr;
      hook();
    }
  }
  return code;
}

void observeMode(int pin, int mode) {
  assert(pin == 4);
  gpioMode = mode;
  if (mode == INPUT) ++inputModeCalls;
}

void observeWrite(int pin, int level) {
  assert(pin == 4 && gpioMode == OUTPUT);
  gpioLevel = level;
  if (level == HIGH) ++highs;
}

void observePulseDelay(unsigned int us) {
  // Capture the first 24 HIGH durations only (not subsequent repeats or strip sync).
  if (gpioLevel != HIGH || frameBitsSeen >= 24) return;
  frameWord = (frameWord << 1) | (us >= 1200 ? 1u : 0u);
  if (++frameBitsSeen == 24) words.push_back(frameWord);
}

void observeLoopDelay(unsigned long ms) {
  if (ms == 150) {
    assert(gpioMode == INPUT && gpioLevel == LOW);
    ++lightingDelays;
  }
}

int main(int argc, char** argv) {
  assert(argc == 2);
  const std::string scenario = argv[1];
  if (scenario == "http-worker-concurrency") {
    httpWorkerConcurrency();
  } else if (scenario.find("init-") == 0) {
    initFailure(scenario);
  } else if (scenario == "lifecycle") {
    radioLifecycle();
  } else if (scenario == "serial-faulted") {
    serialFaulted();
  } else if (scenario == "serial-task-create-failed" || scenario == "serial-mutex-create-failed") {
    serialWorkerUnavailable(scenario == "serial-mutex-create-failed");
  } else {
    start();
#if defined(WAVORA_TEST_WIFI) && !defined(WAVORA_TEST_WIFI_INCOMPLETE)
    if (scenario == "net-connected") {
      serialNetConnected();
    } else if (scenario == "net-timeout" || scenario == "net-station-timeout") {
      serialNetTimeout(scenario == "net-station-timeout");
    } else if (scenario == "net-mode-failed" || scenario == "net-connect-failed" || scenario == "net-auth-failed") {
      serialNetFailed(scenario);
    } else if (scenario == "net-backoff") {
      serialNetBackoff();
    } else if (scenario == "net-shutdown-failed") {
      serialNetShutdownFailed();
    } else if (scenario == "mdns-address-change") {
      serialMdnsAddressChange();
    } else if (scenario == "mdns-retry") {
      serialMdnsRetry();
    } else
#else
    if (scenario == "net-disabled" || scenario == "net-incomplete") {
      serialNetDisabled();
    } else
#endif
    if (scenario == "serial-worker") {
      serialWorker();
    } else if (scenario == "serial-result-context") {
      serialResultContext();
    } else if (scenario == "pre-cleanup-fault" || scenario == "final-cleanup-fault") {
      cleanupFault(scenario == "final-cleanup-fault");
    } else if (scenario.find("pre-") == 0) {
      preEmissionFailure(scenario);
    } else if (scenario == "uncertain-cycle") {
      uncertainCycle();
    } else if (scenario == "uncertain-ordinary") {
      uncertainOrdinaryCommands();
    } else if (scenario == "group" || scenario == "group-uncertain") {
      groupFailure(scenario == "group-uncertain");
    } else if (scenario == "validation") {
      validation();
    } else if (scenario == "calibration") {
      calibration();
    } else if (scenario == "calibration-failures") {
      calibrationFailures();
    } else if (scenario == "target-execution") {
      targetExecution();
    } else if (scenario == "serial-lighting") {
      serialLighting();
    } else if (scenario == "batch-targets") {
      batchTargets();
    } else if (scenario == "batch-preflight") {
      batchPreflight();
    } else if (scenario == "batch-interrupted") {
      batchInterrupted();
    } else if (scenario == "serial-batch") {
      serialBatch();
    } else if (scenario == "scene-definitions") {
      sceneDefinitions();
    } else if (scenario == "scene-reuse") {
      sceneReuse();
    } else if (scenario == "scene-interruption") {
      sceneInterruption();
    } else if (scenario == "serial-scenes") {
      serialScenes();
    } else if (scenario == "temperature-levels") {
      temperatureLevels();
    } else if (scenario == "temperature-selection") {
      temperatureSelection();
    } else if (scenario == "temperature-preflight") {
      temperaturePreflight();
    } else if (scenario == "temperature-interruption") {
      temperatureInterruption();
    } else if (scenario == "temperature-maximum") {
      temperatureMaximum();
    } else if (scenario == "serial-temperature") {
      serialTemperature();
    } else if (scenario == "serial-lines") {
      serialLines();
    } else if (scenario == "serial-fragments") {
      serialFragments();
    } else if (scenario == "serial-overflow") {
      serialOverflow();
    } else {
      assert(scenario == "serial");
      serialRecovery();
    }
  }
  expect({});
}
