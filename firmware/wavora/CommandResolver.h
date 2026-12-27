#pragma once

#include "Devices.h"

namespace wavora {

enum class PrepareStatus : uint8_t { Ready, Unsupported, CycleUnknown };
enum class CycleChange : uint8_t { None, Advance, Reset };

struct PreparedCommand {
  PrepareStatus status;
  uint32_t word;
  CycleChange cycleChange;
};

class CommandResolver {
 public:
  PreparedCommand prepare(const Device& device, Action action) const;
  // Apply the just-prepared change only after a confirmed transmitter outcome.
  void commit(CycleChange change);
  void invalidate(CycleChange change);
  void forgetCycle();

 private:
  uint8_t nextStripPreset_ = 0;
};

}  // namespace wavora
