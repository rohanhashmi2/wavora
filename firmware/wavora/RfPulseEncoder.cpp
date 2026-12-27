#include "RfPulseEncoder.h"

namespace wavora {
namespace rf {
namespace {

bool appendSymbol(PulseSymbol* out, size_t capacity, size_t& count, unsigned int highUs,
                  unsigned int lowUs) {
  if (out == nullptr || count >= capacity) return false;
  if (highUs == 0 || lowUs == 0) return false;
  if (highUs > kRmtMaxDurationTicks || lowUs > kRmtMaxDurationTicks) return false;

  PulseSymbol symbol{};
  symbol.duration0 = static_cast<uint16_t>(highUs);
  symbol.level0 = 1;
  symbol.duration1 = static_cast<uint16_t>(lowUs);
  symbol.level1 = 0;
  out[count++] = symbol;
  return true;
}

}  // namespace

size_t encodeRepeatedCommand(const Device& device, uint32_t word, PulseSymbol* out,
                             size_t capacity) {
  if (out == nullptr || capacity < kMaxCommandSymbols) return 0;
  if (device.frameGapUs == 0 || device.frameGapUs > kRmtMaxDurationTicks) return 0;

  const bool strip = device.protocol == RfProtocol::StripOok;
  size_t count = 0;

  for (int repeat = 0; repeat < kRepeats; ++repeat) {
    for (int bit = kFrameBits - 1; bit >= 0; --bit) {
      const bool value = ((word >> bit) & 1u) != 0;
      unsigned int highUs = 0;
      unsigned int lowUs = 0;
      if (strip) {
        highUs = value ? kStripHighOneUs : kStripHighZeroUs;
        lowUs = value ? kStripLowOneUs : kStripLowZeroUs;
      } else {
        highUs = value ? kFloorHighOneUs : kFloorHighZeroUs;
        lowUs = bit == 0 ? device.frameGapUs : kFloorBitLowUs;
      }
      if (!appendSymbol(out, capacity, count, highUs, lowUs)) return 0;
    }

    if (strip) {
      if (!appendSymbol(out, capacity, count, kStripSyncHighUs, device.frameGapUs)) {
        return 0;
      }
    }
  }

  const size_t expected = strip ? kMaxCommandSymbols : kFloorFrameSymbols * kRepeats;
  return count == expected ? count : 0;
}

bool commandFitsReservedMemory(size_t symbolCount) {
  return symbolCount > 0 && (symbolCount + 1u) <= kRmtReservedSymbols;
}

}  // namespace rf
}  // namespace wavora
