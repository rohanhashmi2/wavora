#include <cstdint>
#include <cstdio>

#include "Devices.h"
#include "RfProtocol.h"
#include "RfPulseEncoder.h"

using namespace wavora;

namespace {

void emitDevice(const Device& device) {
  rf::PulseSymbol symbols[rf::kMaxCommandSymbols];
  for (uint8_t command : device.commands) {
    if (device.protocol == RfProtocol::StripOok && command == 0) continue;
    const uint32_t word = encodeCommandWord(device.address, command);
    const size_t count =
        rf::encodeRepeatedCommand(device, word, symbols, rf::kMaxCommandSymbols);
    std::printf("BEGIN %s 0x%06lX %lu %zu fit=%d\n", deviceKey(device.id),
                static_cast<unsigned long>(word),
                static_cast<unsigned long>(device.frequencyHz), count,
                rf::commandFitsReservedMemory(count) ? 1 : 0);
    for (size_t i = 0; i < count; ++i) {
      std::printf("SYM %u %u %u %u\n", symbols[i].level0, symbols[i].duration0,
                  symbols[i].level1, symbols[i].duration1);
    }
    std::printf("EOF reserved=%zu need=%zu\n", rf::kRmtReservedSymbols, count + 1);
    std::printf("END\n");
  }
  if (device.protocol == RfProtocol::StripOok) {
    const uint8_t presets[] = {0x07, 0x09, 0x0C};
    for (uint8_t command : presets) {
      const uint32_t word = encodeCommandWord(device.address, command);
      const size_t count =
          rf::encodeRepeatedCommand(device, word, symbols, rf::kMaxCommandSymbols);
      std::printf("BEGIN %s 0x%06lX %lu %zu fit=%d\n", deviceKey(device.id),
                  static_cast<unsigned long>(word),
                  static_cast<unsigned long>(device.frequencyHz), count,
                  rf::commandFitsReservedMemory(count) ? 1 : 0);
      for (size_t i = 0; i < count; ++i) {
        std::printf("SYM %u %u %u %u\n", symbols[i].level0, symbols[i].duration0,
                    symbols[i].level1, symbols[i].duration1);
      }
      std::printf("EOF reserved=%zu need=%zu\n", rf::kRmtReservedSymbols, count + 1);
      std::printf("END\n");
    }
  }
}

}  // namespace

int main() {
  for (const Device& device : kDevices) emitDevice(device);
  return 0;
}
