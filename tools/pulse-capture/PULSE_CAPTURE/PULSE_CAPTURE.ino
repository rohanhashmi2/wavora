
#include <SPI.h>
#include <RadioLib.h>

#define GDO0 4
#define MAX_PULSES 600

CC1101 radio = new Module(5, GDO0, RADIOLIB_NC, 27);

uint32_t durations[MAX_PULSES];
uint8_t levels[MAX_PULSES];

void check(int state) {
  if (state != RADIOLIB_ERR_NONE) {
    Serial.printf("Radio error: %d\n", state);
    while (true) delay(1000);
  }
}

void setup() {
  Serial.begin(115200);
  delay(1000);

  SPI.begin(18, 19, 23, 5);

  ConfigFSK_t config;
  config.frequency = 434025000;

  check(radio.begin(config));
  check(radio.setRxBandwidth(135000));
  check(radio.setOOK(true));
  check(radio.receiveDirectAsync());

  pinMode(GDO0, INPUT);

  Serial.println("LUMI - Safe Pulse Capture");
  Serial.println("Type c and press Enter to capture.");
}

void loop() {
  if (Serial.available()) {
    char cmd = Serial.read();

    if (cmd == 'c') {
      Serial.println("ARMED - Press remote now!");

      unsigned long waitStart = millis();

      while (radio.getRSSI() < -65) {
        if (millis() - waitStart > 10000) {
          Serial.println("Timeout. Try again.");
          return;
        }
        delay(1);
      }

      int count = 0;
      int previous = digitalRead(GDO0);

      uint32_t start = micros();
      uint32_t lastEdge = start;

      while (micros() - start < 100000 &&
             count < MAX_PULSES) {

        int current = digitalRead(GDO0);

        if (current != previous) {
          uint32_t now = micros();

          durations[count] = now - lastEdge;
          levels[count] = previous;

          count++;
          lastEdge = now;
          previous = current;
        }
      }

      Serial.printf("Captured %d pulses\n", count);

      for (int i = 0; i < count; i++) {
        Serial.printf("%c%lu ",
                      levels[i] ? 'H' : 'L',
                      (unsigned long)durations[i]);

        if ((i + 1) % 12 == 0) {
          Serial.println();
        }
      }

      Serial.println("\n--- END CAPTURE ---");
      Serial.println("Type c to capture again.");
    }
  }

  delay(10);
}
