#include <Arduino.h>

#include "CommandService.h"
#include "RfTransmitter.h"
#include "SerialLineParser.h"

using namespace wavora;

static CommandService commands;
static SerialLineParser serialParser;
static constexpr size_t kSerialBytesPerLoop = 16;

void reportRadioError(const wavora::RadioResult& result) {
  if (result.code != 0) {
    Serial.printf("Radio error: %d\n", result.code);
  }
  if (result.outcome == RadioOutcome::FailedBeforeEmission) {
    Serial.println("Command waveform not emitted.");
  } else if (result.outcome == RadioOutcome::Uncertain) {
    Serial.println("Transmission outcome uncertain; lamp state unknown.");
  }
  if (result.cleanupCode != 0) {
    Serial.printf("Radio cleanup error: %d\n", result.cleanupCode);
  }
  if (!result.available) {
    Serial.println("Radio unavailable; power-cycle controller and radio.");
  }
}

void reportCommand(const wavora::CommandResult& result) {
  switch (result.status) {
    case CommandStatus::Sent:
      Serial.printf("%s -> %s | 0x%06lX\n",
                    result.device->name,
                    actionName(result.action),
                    static_cast<unsigned long>(result.word));
      return;
    case CommandStatus::UnknownDevice:
      Serial.println("Unknown device.");
      return;
    case CommandStatus::InvalidAction:
      Serial.println("Unknown action.");
      return;
    case CommandStatus::UnsupportedCommand:
      Serial.println("Unsupported command.");
      return;
    case CommandStatus::CycleUnknown:
      Serial.println("LED strip cycle unknown; use tw, tc, or tn to reset it.");
      return;
    case CommandStatus::RadioError:
      reportRadioError(result.radio);
      return;
  }
}

void printMenu() {
  Serial.println("\n===== WAVORA V2 =====");
  Serial.println("Atmosphere, engineered.");

  Serial.println("\nDEVICES:");
  Serial.println("r = Corner Right");
  Serial.println("l = Corner Left");
  Serial.println("s = Spiral Lamp");
  Serial.println("t = LED Strip");
  Serial.println("a = All lights");

  Serial.println("\nACTIONS:");
  Serial.println("1 = ON");
  Serial.println("0 = OFF");
  Serial.println("+ = Brighter");
  Serial.println("- = Dimmer");
  Serial.println("w = Warmer");
  Serial.println("c = Cooler");
  Serial.println("t = Cycle temperature");
  Serial.println("n = Night light");

  Serial.println("\nExamples: r+, lw, s0, t1");
  Serial.println("m = Show menu");
  Serial.println("=====================");
}

void setup() {
  Serial.begin(115200);
  delay(1500);

  const RadioResult radio = rf::begin();
  if (radio.outcome != RadioOutcome::Ready) reportRadioError(radio);

  printMenu();
}

static void handleSerialLine(const SerialLine& line) {
  switch (line.kind) {
    case SerialLineKind::Pending:
      return;
    case SerialLineKind::Menu:
      printMenu();
      return;
    case SerialLineKind::InvalidLength:
      Serial.println("Enter a two-character command.");
      return;
    case SerialLineKind::InvalidByte:
      Serial.println("Invalid character in command.");
      return;
    case SerialLineKind::TooLong:
      Serial.println("Command line too long.");
      return;
    case SerialLineKind::Command:
      break;
  }

  Action action;
  if (!parseAction(line.action, action)) {
    Serial.println("Unknown action.");
    return;
  }
  if (line.device == 'a') {
    commands.executeAll(action, reportCommand);
    return;
  }
  const Device* light = findDeviceBySerialKey(line.device);
  if (light == nullptr) {
    Serial.println("Unknown device.");
    return;
  }
  reportCommand(commands.execute(light->id, action));
  delay(10);
}

void loop() {
  for (size_t readCount = 0; readCount < kSerialBytesPerLoop; ++readCount) {
    if (!Serial.available()) {
      delay(10);
      return;
    }
    const int byte = Serial.read();
    if (byte < 0) return;
    const SerialLine line = serialParser.push(static_cast<uint8_t>(byte));
    if (line.kind != SerialLineKind::Pending) {
      handleSerialLine(line);
      return;
    }
  }
}
