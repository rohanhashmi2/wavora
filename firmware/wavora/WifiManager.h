#pragma once

#include <stdint.h>

namespace wavora {

enum class WifiState : uint8_t { Disabled, Starting, Connecting, Connected, Failed, TimedOut, Disconnected };

struct WifiStatus {
  WifiState state = WifiState::Disabled;
  uint8_t ip[4]{};
  int32_t rssi = 0;  // Core returns zero when unavailable.
  uint32_t heapBeforeStart = 0;
  bool shutdownFailed = false;
};

// Owned only by the Arduino loop. No application Wi-Fi task or callbacks.
class WifiManager {
 public:
  void poll();
  WifiStatus status() const;

 private:
  void stop(WifiState reason);

  WifiState state_ = WifiState::Disabled;
  uint32_t startedAt_ = 0;
  uint32_t heapBeforeStart_ = 0;
  bool attempted_ = false;
  bool shutdownFailed_ = false;
};

}  // namespace wavora
