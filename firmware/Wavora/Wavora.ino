#include <Arduino.h>
#include <SPI.h>
#include <RadioLib.h>

#include "CommandResolver.h"

using namespace wavora;

constexpr int kGdo0 = 4;
constexpr int kChipSelect = 5;
constexpr int kGdo2 = 27;
constexpr int kSck = 18;
constexpr int kMiso = 19;
constexpr int kMosi = 23;
constexpr uint32_t kInitialFrequencyHz = 433925000;
constexpr int kOutputPowerDbm = 0;

CC1101 radio = new Module(kChipSelect, kGdo0, RADIOLIB_NC, kGdo2);

void check(int state) {
  if (state != RADIOLIB_ERR_NONE) {
    Serial.printf("Radio error: %d\n", state);
    while (true) delay(1000);
  }
}

void sendCommand(const wavora::Device& light, wavora::Action action) {
  static CommandResolver resolver;
  const uint32_t code = resolver.resolve(light, action);

  if (code == 0) {
    Serial.println("Unsupported command.");
    return;
  }

  const bool ledProtocol = light.protocol == RfProtocol::StripOok;
  check(radio.standby());
  check(radio.setFrequency(light.frequencyHz));
  check(radio.transmitDirectAsync());

  pinMode(kGdo0, OUTPUT);
  digitalWrite(kGdo0, LOW);
  delay(kTxGuardMs);

  for (int repeat = 0; repeat < kRepeats; repeat++) {

    for (int bit = kFrameBits - 1; bit >= 0; bit--) {
      bool value = (code >> bit) & 1;

      if (ledProtocol) {
        digitalWrite(kGdo0, HIGH);
        delayMicroseconds(value ? kStripHighOneUs : kStripHighZeroUs);

        digitalWrite(kGdo0, LOW);
        delayMicroseconds(value ? kStripLowOneUs : kStripLowZeroUs);

      } else {
        digitalWrite(kGdo0, HIGH);
        delayMicroseconds(value ? kFloorHighOneUs : kFloorHighZeroUs);

        digitalWrite(kGdo0, LOW);
        delayMicroseconds(
          bit == 0 ? light.frameGapUs : kFloorBitLowUs
        );
      }
    }

    if (ledProtocol) {
      digitalWrite(kGdo0, HIGH);
      delayMicroseconds(kStripSyncHighUs);

      digitalWrite(kGdo0, LOW);
      delayMicroseconds(light.frameGapUs);
    }
  }

  digitalWrite(kGdo0, LOW);
  check(radio.standby());
  pinMode(kGdo0, INPUT);

  Serial.printf("%s -> %s | 0x%06lX\n",
                light.name,
                actionName(action),
                (unsigned long)code);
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

  SPI.begin(kSck, kMiso, kMosi, kChipSelect);

  ConfigFSK_t config;
  config.frequency = kInitialFrequencyHz;

  check(radio.begin(config));
  check(radio.setOOK(true));
  check(radio.setOutputPower(kOutputPowerDbm));
  check(radio.standby());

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
      for (const Device& light : kDevices) {
        sendCommand(light, action);
        delay(50);
      }
      return;
    }

    const Device* light = findDeviceBySerialKey(device);
    if (light == nullptr) {
      Serial.println("Unknown device.");
      return;
    }

    sendCommand(*light, action);
  }

  delay(10);
}
