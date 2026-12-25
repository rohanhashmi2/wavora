#include "SerialLineParser.h"

namespace wavora {
namespace {

bool isWhitespace(uint8_t byte) {
  return byte == ' ' || byte == '\t' || byte == '\r' || byte == '\v' || byte == '\f';
}

char lowercase(uint8_t byte) {
  return static_cast<char>(byte >= 'A' && byte <= 'Z' ? byte + ('a' - 'A') : byte);
}

}  // namespace

SerialLine SerialLineParser::push(uint8_t byte) {
  if (byte != '\n') {
    if (used_ == kMaxLineBytes) {
      overflow_ = true;
    } else {
      buffer_[used_++] = byte;
    }
    return {SerialLineKind::Pending, 0, 0};
  }

  size_t end = used_;
  used_ = 0;
  if (overflow_) {
    overflow_ = false;
    return {SerialLineKind::TooLong, 0, 0};
  }

  size_t first = 0;
  while (first < end && isWhitespace(buffer_[first])) ++first;
  while (first < end && isWhitespace(buffer_[end - 1])) --end;

  for (size_t i = first; i < end; ++i) {
    if (buffer_[i] < ' ' || buffer_[i] > '~') {
      return {SerialLineKind::InvalidByte, 0, 0};
    }
  }
  const size_t length = end - first;
  if (length == 1 && lowercase(buffer_[first]) == 'm') {
    return {SerialLineKind::Menu, 0, 0};
  }
  if (length == 2) {
    return {SerialLineKind::Command, lowercase(buffer_[first]), lowercase(buffer_[first + 1])};
  }
  return {SerialLineKind::InvalidLength, 0, 0};
}

}  // namespace wavora
