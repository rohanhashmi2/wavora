#pragma once

#include <stdint.h>

namespace wavora {

struct Device;

enum class RadioOutcome : uint8_t {
  Unavailable, Ready, Sent, FailedBeforeEmission, Uncertain
};

struct RadioResult {
  RadioOutcome outcome;
  int code;
  int cleanupCode;
  bool available;
};

namespace rf {

// Synchronous access to the single radio; the caller must serialize use.
// An initialization fault or unconfirmed standby latches TX off until restart.
RadioResult begin();
RadioResult transmit(const Device& device, uint32_t word);

}  // namespace rf
}  // namespace wavora
