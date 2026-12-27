#include <Arduino.h>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "Devices.h"
#include "RfProtocol.h"
#include "RfTransmitter.h"
#include "esp32-hal-rmt.h"

using namespace wavora;

extern int g_fail;

namespace {

const char* outcomeName(RadioOutcome outcome) {
  switch (outcome) {
    case RadioOutcome::Unavailable: return "Unavailable";
    case RadioOutcome::Ready: return "Ready";
    case RadioOutcome::Sent: return "Sent";
    case RadioOutcome::FailedBeforeEmission: return "FailedBeforeEmission";
    case RadioOutcome::Uncertain: return "Uncertain";
  }
  return "Unknown";
}

void printResult(const char* label, const RadioResult& result) {
  std::printf("%s %s %d cleanup=%d available=%d\n", label, outcomeName(result.outcome),
              result.code, result.cleanupCode, result.available ? 1 : 0);
}

void runCase(const char* name, int fail) {
  g_fail = fail;
  std::printf("CASE %s\n", name);
  printResult("BEGIN", rf::begin());
  const Device& device = kDevices[0];
  const uint32_t word = encodeCommandWord(device.address, device.commands[1]);
  printResult("TX", rf::transmit(device, word));
  if (fail == 1 || fail == 5 || fail == 6 || fail == 7 || fail == 8) {
    printResult("SECOND", rf::transmit(device, word));
    printResult("BEGIN2", rf::begin());
  }
  std::printf("ENDCASE\n");
}

}  // namespace

int main(int argc, char** argv) {
  const char* name = argc > 1 ? argv[1] : "success";
  int fail = 0;
  if (std::strcmp(name, "init") == 0) fail = 1;
  else if (std::strcmp(name, "eot") == 0) fail = 2;
  else if (std::strcmp(name, "timeout") == 0) fail = 3;
  else if (std::strcmp(name, "write") == 0) fail = 4;
  else if (std::strcmp(name, "deinit") == 0) fail = 5;
  else if (std::strcmp(name, "standby-final") == 0) fail = 6;
  else if (std::strcmp(name, "eot-deinit") == 0) fail = 7;
  else if (std::strcmp(name, "timeout-deinit") == 0) fail = 8;
  runCase(name, fail);
  return 0;
}
