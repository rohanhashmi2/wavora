#pragma once

#include <stddef.h>
#include <stdint.h>

#include "Devices.h"
#include "RfProtocol.h"

namespace wavora {
namespace rf {

// 1 MHz tick: one duration unit equals one microsecond from RfProtocol.
constexpr uint32_t kRmtResolutionHz = 1000000;
constexpr size_t kRmtSymbolsPerBlock = 64;
constexpr size_t kRmtReservedBlocks = 3;
constexpr size_t kRmtReservedSymbols = kRmtSymbolsPerBlock * kRmtReservedBlocks;
constexpr size_t kFloorFrameSymbols = kFrameBits;
constexpr size_t kStripFrameSymbols = kFrameBits + 1;
constexpr size_t kMaxCommandSymbols = kStripFrameSymbols * kRepeats;
constexpr uint32_t kRmtTxTimeoutMs = 400;
constexpr uint32_t kRmtMaxDurationTicks = 32767;

// Device gaps live in the registry; these are the verified maxima.
constexpr unsigned int kMaxFloorFrameGapUs = 8420;
constexpr unsigned int kMaxStripFrameGapUs = 12200;

constexpr uint32_t kMaxFloorFrameUs =
    static_cast<uint32_t>(kFrameBits) * kFloorHighOneUs +
    static_cast<uint32_t>(kFrameBits - 1) * kFloorBitLowUs + kMaxFloorFrameGapUs;
constexpr unsigned int kStripZeroBitUs = kStripHighZeroUs + kStripLowZeroUs;
constexpr unsigned int kStripOneBitUs = kStripHighOneUs + kStripLowOneUs;
constexpr unsigned int kMaxStripBitUs =
    kStripZeroBitUs > kStripOneBitUs ? kStripZeroBitUs : kStripOneBitUs;
constexpr uint32_t kMaxStripFrameUs =
    static_cast<uint32_t>(kFrameBits) * kMaxStripBitUs + kStripSyncHighUs +
    kMaxStripFrameGapUs;
constexpr uint32_t kMaxFloorCommandUs = kMaxFloorFrameUs * kRepeats;
constexpr uint32_t kMaxStripCommandUs = kMaxStripFrameUs * kRepeats;
constexpr uint32_t kMaxCommandUs =
    kMaxFloorCommandUs > kMaxStripCommandUs ? kMaxFloorCommandUs : kMaxStripCommandUs;

static_assert(kRmtResolutionHz == 1000000, "RMT tick must stay 1 us");
static_assert(kTxGuardMs == 10, "TX guard must stay 10 ms");
static_assert(kRepeats == 5, "repeat count must stay 5");
static_assert(kFloorHighZeroUs > 0 && kFloorHighZeroUs <= kRmtMaxDurationTicks, "floor 0 HIGH");
static_assert(kFloorHighOneUs > 0 && kFloorHighOneUs <= kRmtMaxDurationTicks, "floor 1 HIGH");
static_assert(kFloorBitLowUs > 0 && kFloorBitLowUs <= kRmtMaxDurationTicks, "floor bit LOW");
static_assert(kStripHighZeroUs > 0 && kStripHighZeroUs <= kRmtMaxDurationTicks, "strip 0 HIGH");
static_assert(kStripHighOneUs > 0 && kStripHighOneUs <= kRmtMaxDurationTicks, "strip 1 HIGH");
static_assert(kStripLowZeroUs > 0 && kStripLowZeroUs <= kRmtMaxDurationTicks, "strip 0 LOW");
static_assert(kStripLowOneUs > 0 && kStripLowOneUs <= kRmtMaxDurationTicks, "strip 1 LOW");
static_assert(kStripSyncHighUs > 0 && kStripSyncHighUs <= kRmtMaxDurationTicks, "strip sync");
static_assert(kMaxFloorFrameGapUs <= kRmtMaxDurationTicks, "floor gap fits 15-bit tick");
static_assert(kMaxStripFrameGapUs <= kRmtMaxDurationTicks, "strip gap fits 15-bit tick");
static_assert(kStripZeroBitUs == 1600 && kStripOneBitUs == 1600, "strip bit widths stay paired");
static_assert(kMaxCommandSymbols + 1 <= kRmtReservedSymbols,
              "five-repeat command plus EOF must fit reserved RMT memory");
static_assert(kRmtTxTimeoutMs * 1000u > kMaxCommandUs,
              "RMT timeout must exceed the worst-case five-repeat command");

// Portable host/device encoder symbol. Convert field-by-field to rmt_data_t.
struct PulseSymbol {
  uint16_t duration0;
  uint8_t level0;
  uint16_t duration1;
  uint8_t level1;
};

// Encodes all five repeats into HIGH/LOW symbols. Returns 0 on failure.
size_t encodeRepeatedCommand(const Device& device, uint32_t word, PulseSymbol* out,
                             size_t capacity);

// Driver appends one EOF symbol. The whole command must fit without refill.
bool commandFitsReservedMemory(size_t symbolCount);

}  // namespace rf
}  // namespace wavora
