#pragma once

#include "Devices.h"

namespace wavora {

class CommandResolver {
 public:
  // Returns zero for an unsupported action.
  uint32_t resolve(const Device& device, Action action);

 private:
  uint8_t nextStripPreset_ = 0;
};

}  // namespace wavora
