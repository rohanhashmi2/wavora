#pragma once

#include <stddef.h>
#include <stdint.h>

namespace wavora {

enum class SerialLineKind : uint8_t { Pending, Menu, Command, InvalidLength, InvalidByte, TooLong };

struct SerialLine {
  SerialLineKind kind;
  char device;
  char action;
};

class SerialLineParser {
 public:
  // Counts all bytes before LF, including whitespace and an optional CR.
  static constexpr size_t kMaxLineBytes = 32;

  SerialLine push(uint8_t byte);

 private:
  uint8_t buffer_[kMaxLineBytes];
  size_t used_ = 0;
  bool overflow_ = false;
};

}  // namespace wavora
