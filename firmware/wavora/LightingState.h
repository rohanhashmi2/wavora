#pragma once

#include "Devices.h"
#include "RfTransmitter.h"  // Outcome value only; no Arduino or RadioLib dependency.

namespace wavora {

enum class EstimatedPower : uint8_t { Unknown, Off, On };
enum class EstimatedMode : uint8_t { Unknown, Normal, Night };

constexpr uint8_t kUnknownNativeLevel = UINT8_MAX;

struct EstimatedLightingState {
  EstimatedPower power = EstimatedPower::Unknown;
  EstimatedMode mode = EstimatedMode::Unknown;
  // Zero-based native steps: dimmest to brightest, warmest to coolest.
  uint8_t brightness = kUnknownNativeLevel;
  uint8_t temperature = kUnknownNativeLevel;
};

// Pure transition for an attempted command and a caller-supplied prior estimate.
EstimatedLightingState nextLightingState(EstimatedLightingState prior, const Device& device,
                                        Action action, RadioOutcome outcome);

class LightingState {
 public:
  const EstimatedLightingState* find(DeviceId id) const;
  void observe(DeviceId id, Action action, RadioOutcome outcome);
  void invalidate(DeviceId id);

 private:
  friend class CommandService;
  // Only the completed calibration phase may establish an endpoint.
  void updateCalibrationLevel(DeviceId id, Action towardEndpoint, bool complete);
  // Indexed by the explicit DeviceId values, not the registry's dispatch order.
  EstimatedLightingState estimates_[kDeviceCount]{};
};

}  // namespace wavora
