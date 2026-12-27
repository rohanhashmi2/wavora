#include <Arduino.h>
#include <cstdint>
#include <cstdio>

#include "Devices.h"
#include "RfProtocol.h"
#include "RfTransmitter.h"
#include "SPI.h"

MockSPI SPI;

using namespace wavora;

namespace {

void emitDevice(const Device& device) {
  for (uint8_t command : device.commands) {
    if (device.protocol == RfProtocol::StripOok && command == 0) continue;
    const uint32_t word = encodeCommandWord(device.address, command);
    std::printf("BEGIN %s 0x%06lX %lu\n", deviceKey(device.id),
                static_cast<unsigned long>(word),
                static_cast<unsigned long>(device.frequencyHz));
    rf::transmit(device, word);
    std::printf("END\n");
  }
  if (device.protocol == RfProtocol::StripOok) {
    const uint8_t presets[] = {0x07, 0x09, 0x0C};
    for (uint8_t command : presets) {
      const uint32_t word = encodeCommandWord(device.address, command);
      std::printf("BEGIN %s 0x%06lX %lu\n", deviceKey(device.id),
                  static_cast<unsigned long>(word),
                  static_cast<unsigned long>(device.frequencyHz));
      rf::transmit(device, word);
      std::printf("END\n");
    }
  }
}

}  // namespace

int main() {
  rf::begin();
  for (const Device& device : kDevices) emitDevice(device);
  return 0;
}
