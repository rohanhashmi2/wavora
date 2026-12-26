#pragma once

#include <stdint.h>

namespace wavora {

constexpr char kDiscoveryHostname[] = "wavora";

enum class DiscoveryState : uint8_t { Inactive, Available, Failed };

// Only the Arduino loop manages the core's single MDNS responder.
class DiscoveryManager {
 public:
  void poll(uint32_t ipv4);
  DiscoveryState status(uint32_t ipv4) const {
    return ipv4 != 0 && ipv4 == ipv4_ ? state_ : DiscoveryState::Inactive;
  }

 private:
  uint32_t ipv4_ = 0;
  uint32_t failedAt_ = 0;
  DiscoveryState state_ = DiscoveryState::Inactive;
};

}  // namespace wavora
