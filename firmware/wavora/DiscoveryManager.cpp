#include "DiscoveryManager.h"

#if __has_include("arduino_secrets.h")
#include "arduino_secrets.h"
#endif

#if defined(SECRET_SSID) && defined(SECRET_PASS)
#include <Arduino.h>
#include <ESPmDNS.h>

namespace wavora {

namespace {
constexpr uint32_t kDiscoveryRetryMs = 5000;
}

void DiscoveryManager::poll(uint32_t ipv4) {
  if (state_ == DiscoveryState::Available) {
    if (ipv4 == ipv4_) return;
    MDNS.end();
    state_ = DiscoveryState::Inactive;
  }
  ipv4_ = ipv4;
  if (ipv4 == 0) {
    state_ = DiscoveryState::Inactive;
    return;
  }
  if (state_ == DiscoveryState::Failed &&
      static_cast<uint32_t>(millis()) - failedAt_ < kDiscoveryRetryMs) return;

  if (MDNS.begin(kDiscoveryHostname)) {
    state_ = DiscoveryState::Available;
  } else {
    // Core 4.0.0 can fail hostname setup after its responder has initialized.
    MDNS.end();
    failedAt_ = millis();
    state_ = DiscoveryState::Failed;
  }
}

}  // namespace wavora
#endif
