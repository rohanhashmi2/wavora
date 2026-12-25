#pragma once

#include <stdint.h>

namespace wavora {

struct Device;

struct RadioResult {
  int code;
  bool ok() const;
};

namespace rf {

// Synchronous access to the single radio; the caller must serialize use.
RadioResult begin();
RadioResult transmit(const Device& device, uint32_t word);

}  // namespace rf
}  // namespace wavora
