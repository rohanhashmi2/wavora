#include <Arduino.h>

#include "CommandService.h"
#include "RfTransmitter.h"

using namespace wavora;

static CommandService commands;

void haltOnRadioError(int code) {
  Serial.printf("Radio error: %d\n", code);
  while (true) delay(1000);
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
    case CommandStatus::UnsupportedCommand:
      Serial.println("Unsupported command.");
      return;
    case CommandStatus::RadioError:
      haltOnRadioError(result.radioError);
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
  if (!radio.ok()) haltOnRadioError(radio.code);

  printMenu();
}

void loop() {
  if (Serial.available()) {

    String input = Serial.readStringUntil('\n');
    input.trim();
    input.toLowerCase();

    if (input == "m") {
      printMenu();
      return;
    }

    if (input.length() != 2) {
      Serial.println("Enter a two-character command.");
      return;
    }

    char device = input[0];
    char command = input[1];

    Action action;
    if (!parseAction(command, action)) {
      Serial.println("Unknown action.");
      return;
    }

    if (device == 'a') {
      commands.executeAll(action, reportCommand);
      return;
    }

    const Device* light = findDeviceBySerialKey(device);
    const CommandResult result = light == nullptr
      ? CommandResult{CommandStatus::UnknownDevice, nullptr, action, 0, 0}
      : commands.execute(light->id, action);
    reportCommand(result);
    if (result.status == CommandStatus::UnknownDevice) return;
  }

  delay(10);
}
