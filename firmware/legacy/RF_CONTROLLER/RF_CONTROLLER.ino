
#include <SPI.h>
#include <RadioLib.h>

#define GDO0 4
#define REPEATS 5

CC1101 radio = new Module(5, GDO0, RADIOLIB_NC, 27);

enum Action {
  ON, OFF, BRIGHTER, DIMMER,
  WARMER, COOLER, CYCLE, NIGHT
};

struct Light {
  const char* name;
  uint32_t frequency;
  uint16_t address;
  bool ledProtocol;
  int frameGap;
  uint8_t commands[8];
};

Light lights[] = {
  {
    "Corner Right", 433925000, 0x98CA,
    false, 8420,
    {0x41, 0x1A, 0x2F, 0x3C,
     0x82, 0x77, 0x5E, 0x65}
  },
  {
    "Corner Left", 433925000, 0x9E0C,
    false, 8400,
    {0x41, 0x1A, 0x2F, 0x3C,
     0x82, 0x77, 0x5E, 0x65}
  },
  {
    "Spiral Lamp", 433925000, 0x08C5,
    false, 8080,
    {0x41, 0x1A, 0x2F, 0x3C,
     0x82, 0x77, 0x5E, 0x65}
  },
  {
    "LED Strip", 434025000, 0xBE5C,
    true, 12200,
    {0x01, 0x02, 0x0D, 0x0F,
     0x04, 0x05, 0x00, 0x12}
  }
};

const char* actionNames[] = {
  "ON", "OFF", "Brighter", "Dimmer",
  "Warmer", "Cooler", "Cycle", "Night"
};

void check(int state) {
  if (state != RADIOLIB_ERR_NONE) {
    Serial.printf("Radio error: %d\n", state);
    while (true) delay(1000);
  }
}

void sendCommand(int index, Action action) {
  Light &light = lights[index];


static uint8_t ledCycleIndex = 0;

const uint8_t ledTemperaturePresets[] = {
  0x07, // 2700K
  0x09, // 4000K
  0x0C  // 6500K
};

uint8_t commandByte = light.commands[action];

if (light.ledProtocol) {
  if (action == CYCLE) {
    commandByte = ledTemperaturePresets[ledCycleIndex];
    ledCycleIndex = (ledCycleIndex + 1) % 3;
  } else if (action == WARMER ||
             action == COOLER ||
             action == NIGHT) {
    ledCycleIndex = 0;
  }
}

if (commandByte == 0) {
  Serial.println("Unsupported command.");
  return;
}

uint32_t code =
    ((uint32_t)light.address << 8)
    | commandByte;

  check(radio.standby());
  check(radio.setFrequency(light.frequency));
  check(radio.transmitDirectAsync());

  pinMode(GDO0, OUTPUT);
  digitalWrite(GDO0, LOW);
  delay(10);

  for (int repeat = 0; repeat < REPEATS; repeat++) {

    for (int bit = 23; bit >= 0; bit--) {
      bool value = (code >> bit) & 1;

      if (light.ledProtocol) {
        digitalWrite(GDO0, HIGH);
        delayMicroseconds(value ? 1200 : 400);

        digitalWrite(GDO0, LOW);
        delayMicroseconds(value ? 400 : 1200);

      } else {
        digitalWrite(GDO0, HIGH);
        delayMicroseconds(value ? 1800 : 700);

        digitalWrite(GDO0, LOW);
        delayMicroseconds(
          bit == 0 ? light.frameGap : 400
        );
      }
    }

    if (light.ledProtocol) {
      digitalWrite(GDO0, HIGH);
      delayMicroseconds(400);

      digitalWrite(GDO0, LOW);
      delayMicroseconds(light.frameGap);
    }
  }

  digitalWrite(GDO0, LOW);
  check(radio.standby());
  pinMode(GDO0, INPUT);

  Serial.printf("%s -> %s | 0x%06lX\n",
                light.name,
                actionNames[action],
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

  SPI.begin(18, 19, 23, 5);

  ConfigFSK_t config;
  config.frequency = 433925000;

  check(radio.begin(config));
  check(radio.setOOK(true));
  check(radio.setOutputPower(0));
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

    switch (command) {
      case '1': action = ON; break;
      case '0': action = OFF; break;
      case '+': action = BRIGHTER; break;
      case '-': action = DIMMER; break;
      case 'w': action = WARMER; break;
      case 'c': action = COOLER; break;
      case 't': action = CYCLE; break;
      case 'n': action = NIGHT; break;

      default:
        Serial.println("Unknown action.");
        return;
    }

    if (device == 'a') {
      for (int i = 0; i < 4; i++) {
        sendCommand(i, action);
        delay(50);
      }
      return;
    }

    int index;

    switch (device) {
      case 'r': index = 0; break;
      case 'l': index = 1; break;
      case 's': index = 2; break;
      case 't': index = 3; break;

      default:
        Serial.println("Unknown device.");
        return;
    }

    sendCommand(index, action);
  }

  delay(10);
}
