#include <cstdio>

#include "RfPulseEncoder.h"
#include "RfProtocol.h"

int main() {
  using namespace wavora;
  using namespace wavora::rf;
  std::printf("resolution_hz=%lu\n", static_cast<unsigned long>(kRmtResolutionHz));
  std::printf("guard_ms=%lu\n", kTxGuardMs);
  std::printf("repeats=%d\n", kRepeats);
  std::printf("max_floor_frame_us=%lu\n", static_cast<unsigned long>(kMaxFloorFrameUs));
  std::printf("max_strip_frame_us=%lu\n", static_cast<unsigned long>(kMaxStripFrameUs));
  std::printf("max_command_us=%lu\n", static_cast<unsigned long>(kMaxCommandUs));
  std::printf("timeout_ms=%lu\n", static_cast<unsigned long>(kRmtTxTimeoutMs));
  std::printf("floor_symbols=%zu\n", kFloorFrameSymbols * kRepeats);
  std::printf("strip_symbols=%zu\n", kMaxCommandSymbols);
  std::printf("reserved_symbols=%zu\n", kRmtReservedSymbols);
  std::printf("eof_need=%zu\n", kMaxCommandSymbols + 1);
  std::printf("max_duration_ticks=%lu\n", static_cast<unsigned long>(kRmtMaxDurationTicks));
  std::printf("max_strip_gap_us=%u\n", kMaxStripFrameGapUs);
  return 0;
}
