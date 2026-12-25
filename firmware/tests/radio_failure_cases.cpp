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
std::vector<CommandResult> reports;

void expect(std::initializer_list<Step> steps) {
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

}  // namespace

int radioCall(RadioCall call) {
  assert(consumed < expected.size() && expected[consumed].call == call);
  if (call == Call::Standby) assert(gpioLevel == LOW);
  return expected[consumed++].code;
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
