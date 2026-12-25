#pragma once

#include <stdint.h>

namespace wavora {

enum class RfProtocol : uint8_t { FloorOok, StripOok };

constexpr int kFrameBits = 24;
constexpr int kRepeats = 5;
constexpr unsigned long kTxGuardMs = 10;

constexpr unsigned int kFloorHighZeroUs = 700;
constexpr unsigned int kFloorHighOneUs = 1800;
constexpr unsigned int kFloorBitLowUs = 400;

constexpr unsigned int kStripHighZeroUs = 400;
constexpr unsigned int kStripHighOneUs = 1200;
constexpr unsigned int kStripLowZeroUs = 1200;
constexpr unsigned int kStripLowOneUs = 400;
constexpr unsigned int kStripSyncHighUs = 400;

constexpr uint32_t encodeCommandWord(uint16_t address, uint8_t command) {
  return (static_cast<uint32_t>(address) << 8) | command;
}

}  // namespace wavora
