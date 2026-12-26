#pragma once

#include <stdint.h>

#include "DiscoveryManager.h"

namespace wavora {

enum class WifiState : uint8_t { Disabled, Starting, Connecting, Connected, Failed, TimedOut, Disconnected };

struct WifiStatus {
  WifiState state = WifiState::Disabled;
  uint8_t ip[4]{};
  int32_t rssi = 0;  // Core returns zero when unavailable.
  uint32_t heapBeforeStart = 0;
  uint32_t retryCount = 0;  // Retries started since boot or last IPv4 acquisition.
  uint32_t retryInMs = 0;
  bool retryScheduled = false;
  bool shutdownFailed = false;
  DiscoveryState discovery = DiscoveryState::Inactive;
};

// Owned only by the Arduino loop. No application Wi-Fi task or callbacks.
class WifiManager {
 public:
  void poll();
  WifiStatus status() const;

 private:
  void startAttempt();
  void stop(WifiState reason);

  WifiState state_ = WifiState::Disabled;
  uint32_t phaseStartedAt_ = 0;
  uint32_t heapBeforeStart_ = 0;
  uint32_t retryCount_ = 0;
  bool shutdownFailed_ = false;
  DiscoveryManager discovery_;
};

}  // namespace wavora
