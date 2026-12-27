#include <string>

#include "Arduino.h"
#include "SPI.h"

MockSerial Serial;
MockSPI SPI;
MockESP ESP;
uint32_t mockMillis = 0;
void setup();
void loop();

void send(const char* input) {
  Serial.input = std::string(input) + "\n";
  std::printf("BEGIN %s\n", input);
  loop();
  std::printf("END\n");
}

int main() {
  setup();
  for (char device : std::string("rls")) {
    for (char action : std::string("10+-wctn")) {
      send(std::string{device, action}.c_str());
    }
  }
  for (const char* input : {"t1", "t0", "t+", "t-", "tw", "tc", "tn", "tt", "tt", "tt"}) {
    send(input);
  }
}
