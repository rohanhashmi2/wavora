
#include <SPI.h>
#include <RadioLib.h>

CC1101 radio = new Module(5, 4, RADIOLIB_NC, 27);

void check(int state) {
  if (state != RADIOLIB_ERR_NONE) {
    Serial.printf("Radio error: %d\n", state);
    while (true) delay(1000);
  }
}

void setup() {
  Serial.begin(115200);
  delay(1500);

  SPI.begin(18, 19, 23, 5);

  ConfigFSK_t config;
  config.frequency = 433920000;

  check(radio.begin(config));
  check(radio.setRxBandwidth(58000));

  Serial.println("\nLUMI - Frequency Scanner V2");
}

void loop() {
  float bestRSSI = -200;
  uint32_t bestFreq = 0;

  for (uint32_t freq = 433500000;
       freq <= 434500000;
       freq += 25000) {

    check(radio.standby());
    check(radio.setFrequency(freq));
    check(radio.receiveDirectAsync());

    delay(10);

    float peak = -200;

    unsigned long start = millis();

    while (millis() - start < 100) {
      float rssi = radio.getRSSI();

      if (rssi > peak) {
        peak = rssi;
      }

      delay(1);
    }

    if (peak > bestRSSI) {
      bestRSSI = peak;
      bestFreq = freq;
    }
  }

  Serial.printf("Peak: %.3f MHz | RSSI: %.1f dBm\n",
                bestFreq / 1000000.0, bestRSSI);

  delay(500);
}
