#include "SerialLineParser.h"
#include "AdminCredentials.h"

namespace wavora {
namespace {

bool isWhitespace(uint8_t byte) {
  return byte == ' ' || byte == '\t' || byte == '\r' || byte == '\v' || byte == '\f';
}

char lowercase(uint8_t byte) {
  return static_cast<char>(byte >= 'A' && byte <= 'Z' ? byte + ('a' - 'A') : byte);
}

struct Token {
  const uint8_t* start;
  size_t size;
};

Token takeToken(const uint8_t*& cursor, const uint8_t* end) {
  while (cursor != end && *cursor == ' ') ++cursor;
  const uint8_t* start = cursor;
  while (cursor != end && *cursor != ' ') ++cursor;
  return {start, static_cast<size_t>(cursor - start)};
}

bool matches(Token token, const char* word) {
  for (size_t i = 0; i < token.size; ++i) {
    if (word[i] == '\0' || lowercase(token.start[i]) != word[i]) return false;
  }
  return word[token.size] == '\0';
}

bool parseSelection(const uint8_t*& cursor, const uint8_t* end, DeviceSelection& selection) {
  const Token keys = takeToken(cursor, end);
  if (cursor != end || keys.size > kDeviceCount) return false;
  if (keys.size == 0) selection = DeviceSelection::all();
  for (size_t i = 0; i < keys.size; ++i) {
    const Device* selected = findDeviceBySerialKey(lowercase(keys.start[i]));
    if (selected == nullptr || !selection.add(selected->id)) return false;
  }
  return true;
}

SerialLine parseExtended(const uint8_t* cursor, const uint8_t* end) {
  const Token verb = takeToken(cursor, end);
  const SerialLine invalid{SerialLineKind::InvalidExtended, 0, 0, 0};
  if (matches(verb, "jobs")) {
    return cursor == end ? SerialLine{SerialLineKind::Jobs, 0, 0, 0} : invalid;
  }
  if (matches(verb, "net")) {
    return cursor == end ? SerialLine{SerialLineKind::Net, 0, 0, 0} : invalid;
  }
  if (matches(verb, "admin")) {
    const Token command = takeToken(cursor, end);
    if (cursor != end) return invalid;
    admin::Operation operation;
    if (matches(command, "status")) operation = admin::Operation::Status;
    else if (matches(command, "create")) operation = admin::Operation::Create;
    else if (matches(command, "verify")) operation = admin::Operation::Verify;
    else if (matches(command, "rotate")) operation = admin::Operation::Rotate;
    else if (matches(command, "recover")) operation = admin::Operation::Recover;
    else return invalid;
    return {SerialLineKind::Admin, 0, static_cast<char>(operation), 0};
  }
  if (matches(verb, "devices")) {
    if (cursor == end) return {SerialLineKind::Devices, 0, 0, 0};
    const Token recover = takeToken(cursor, end);
    const Token confirm = takeToken(cursor, end);
    if (!matches(recover, "recover") || !matches(confirm, "confirm") || cursor != end) return invalid;
    return {SerialLineKind::RecoverSettings, 0, 0, 0};
  }
  if (matches(verb, "enable") || matches(verb, "disable")) {
    const Token key = takeToken(cursor, end);
    if (key.size != 1 || cursor != end) return invalid;
    const char device = lowercase(*key.start);
    if (findDeviceBySerialKey(device) == nullptr) return invalid;
    return {matches(verb, "enable") ? SerialLineKind::Enable : SerialLineKind::Disable, device, 0, 0};
  }
  if (matches(verb, "scene")) {
    const Token key = takeToken(cursor, end);
    if (cursor != end) return invalid;
    const Scene* scene = findSceneByKey(key.start, key.size);
    return scene == nullptr ? invalid : SerialLine{SerialLineKind::Scene, 0, 0, 0, {}, scene->id};
  }
  if (matches(verb, "temp")) {
    const Token key = takeToken(cursor, end);
    if (key.size == 0) return {SerialLineKind::QueryTemperaturePreference, 0, 0, 0};
    TemperaturePreference temperature;
    if (matches(key, "warm")) temperature = TemperaturePreference::Warm;
    else if (matches(key, "neutral")) temperature = TemperaturePreference::Neutral;
    else if (matches(key, "cool")) temperature = TemperaturePreference::Cool;
    else return invalid;

    DeviceSelection selection;
    if (!parseSelection(cursor, end, selection)) return invalid;
    return {SerialLineKind::SetTemperaturePreference, 0, 0, 0, selection, SceneId::Invalid, temperature};
  }
  const bool state = matches(verb, "state");
  const bool calibrate = matches(verb, "cal");
  if (!state && !calibrate && !matches(verb, "set")) return {SerialLineKind::InvalidLength, 0, 0, 0};

  const Token key = takeToken(cursor, end);
  if (key.size != 1) return invalid;
  const char device = lowercase(*key.start);
  const Token dimension = takeToken(cursor, end);
  if (state) return dimension.size == 0 ? SerialLine{SerialLineKind::State, device, 0, 0} : invalid;
  if (calibrate) {
    if (dimension.size == 0) return {SerialLineKind::Calibrate, device, 0, 0};
    if (!matches(dimension, "b") || cursor != end) return invalid;
    return {SerialLineKind::CalibrateBrightness, device, 0, 0};
  }

  const bool brightness = matches(dimension, "b");
  if (!brightness && !matches(dimension, "t")) return invalid;
  const Token number = takeToken(cursor, end);
  if (number.size == 0 || number.size > 3) return invalid;
  unsigned int percent = 0;
  for (size_t i = 0; i < number.size; ++i) {
    const uint8_t digit = number.start[i];
    if (digit < '0' || digit > '9') return invalid;
    percent = 10 * percent + (digit - '0');
  }
  if (percent > 100) return invalid;
  DeviceSelection selection;
  if (device == 'a' && !parseSelection(cursor, end, selection)) return invalid;
  if (cursor != end) return invalid;
  return {brightness ? SerialLineKind::SetBrightness : SerialLineKind::SetTemperature,
          device, 0, static_cast<uint8_t>(percent), selection};
}

}  // namespace

SerialLine SerialLineParser::push(uint8_t byte) {
  if (byte != '\n') {
    if (used_ == kMaxLineBytes) {
      overflow_ = true;
    } else {
      buffer_[used_++] = byte;
    }
    return {SerialLineKind::Pending, 0, 0, 0};
  }

  size_t end = used_;
  used_ = 0;
  if (overflow_) {
    overflow_ = false;
    return {SerialLineKind::TooLong, 0, 0, 0};
  }

  size_t first = 0;
  while (first < end && isWhitespace(buffer_[first])) ++first;
  while (first < end && isWhitespace(buffer_[end - 1])) --end;

  for (size_t i = first; i < end; ++i) {
    if (buffer_[i] < ' ' || buffer_[i] > '~') {
      return {SerialLineKind::InvalidByte, 0, 0, 0};
    }
  }
  const size_t length = end - first;
  if (length == 1 && lowercase(buffer_[first]) == 'm') {
    return {SerialLineKind::Menu, 0, 0, 0};
  }
  if (length == 2) {
    return {SerialLineKind::Command, lowercase(buffer_[first]), lowercase(buffer_[first + 1]), 0};
  }
  return parseExtended(buffer_ + first, buffer_ + end);
}

}  // namespace wavora
