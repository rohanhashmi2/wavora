#pragma once

#include "LightingState.h"

namespace wavora {

// Valid level counts are 2..255. Invalid inputs return false without changing the output.
bool percentToNativeLevel(int percent, int levelCount, uint8_t& level);
bool nativeLevelToPercent(int level, int levelCount, uint8_t& percent);

enum class LightingDimension : uint8_t { Brightness, Temperature };

enum class PlanStatus : uint8_t {
  Ready,
  AlreadyAtTarget,
  InvalidRequest,
  UnsupportedCapability,
  UnknownCurrentLevel,
  DeviceNotEstimatedOn,
  NormalModeNotEstablished
};

struct LightingPlan {
  PlanStatus status;
  uint8_t targetLevel;  // Unknown for invalid or unsupported requests.
  Action action;       // Action::Count means no action; only Ready carries a command.
  uint8_t commandCount;
};

// Plans one dimension against a snapshot. Does not mutate state or execute commands.
LightingPlan planLightingTarget(const DeviceCapabilities& capabilities,
                               const EstimatedLightingState& estimate,
                               LightingDimension dimension, int targetPercent);

}  // namespace wavora
