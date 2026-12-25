#include <cassert>
#include <initializer_list>
#include <vector>

#include "RadioLib.h"
#include "SPI.h"
#include "CommandService.h"

MockSerial Serial;
MockSPI SPI;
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
std::vector<uint32_t> words;
std::vector<CommandResult> reports;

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
  setup();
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
  setup();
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
  setup();
  expect({});
  Serial.input = " r1\r\n M \n t1\n";
  loop();
  assert(Serial.input == " M \n t1\n");
  loop();
  assert(Serial.input == " t1\n");
  loop();
  assert(Serial.input.empty() && highs == 0);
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

}  // namespace

int radioCall(RadioCall call) {
  assert(consumed < expected.size() && expected[consumed].call == call);
  if (call == Call::Standby) assert(gpioLevel == LOW);
  const int code = expected[consumed++].code;
  if (call == Call::DirectTx && code == 0) {
    frameBitsSeen = 0;
    frameWord = 0;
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
  if (scenario.find("init-") == 0) {
    initFailure(scenario);
  } else if (scenario == "lifecycle") {
    radioLifecycle();
  } else if (scenario == "serial-faulted") {
    serialFaulted();
  } else {
    start();
    if (scenario == "pre-cleanup-fault" || scenario == "final-cleanup-fault") {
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
