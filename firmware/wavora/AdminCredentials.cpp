#include "AdminCredentials.h"

#if defined(ARDUINO_ARCH_ESP32) || defined(WAVORA_ADMIN_HOST_TEST)
#include <cstring>

namespace wavora {
namespace admin {
namespace {

constexpr uint8_t kMagic = 'W', kVersion = 2, kSha256AccessKeyProfile = 2;
constexpr size_t kVerifierOffset = 4;

struct Wipe {
  Crypto& crypto;
  void* data;
  size_t size;
  ~Wipe() { crypto.clear(data, size); }
};

int hexDigit(uint8_t value) {
  if (value >= '0' && value <= '9') return value - '0';
  if (value >= 'a' && value <= 'f') return value - 'a' + 10;
  return -1;
}

bool needsCurrent(Operation operation) {
  return operation == Operation::Verify || operation == Operation::Rotate;
}

CredentialState validate(const uint8_t* bytes, size_t size) {
  if (size == 0 || bytes[0] != kMagic) return CredentialState::Corrupt;
  if ((size >= 2 && bytes[1] != kVersion) ||
      (size >= 3 && bytes[2] != kSha256AccessKeyProfile)) {
    return CredentialState::Unsupported;
  }
  if (size != kRecordBytes || bytes[3] != kAccessKeyBytes) return CredentialState::Corrupt;
  return CredentialState::Valid;
}

Key slotKey(uint8_t slot) { return slot == 0 ? Key::Slot0 : Key::Slot1; }

CredentialState load(Store& store, uint8_t& active, uint8_t* bytes) {
  uint8_t slot = 0;
  size_t size = 1;
  const auto head = store.read(Key::Active, &slot, size);
  if (head == ReadResult::Missing) return CredentialState::Unprovisioned;
  if (head == ReadResult::Failed) return CredentialState::StorageFailure;
  if (head != ReadResult::Ok || size != 1 || slot > 1) return CredentialState::Corrupt;
  active = slot;
  size = kRecordBytes;
  const auto body = store.read(slotKey(slot), bytes, size);
  if (body == ReadResult::Failed) return CredentialState::StorageFailure;
  // An oversized blob might be from a newer profile. Do not recover over it.
  if (body == ReadResult::Oversized) return CredentialState::Unsupported;
  if (body != ReadResult::Ok) return CredentialState::Corrupt;
  return validate(bytes, size);
}

Result match(Crypto& crypto, const uint8_t* record, const uint8_t* key) {
  uint8_t calculated[kVerifierBytes]{};
  const Wipe wipe{crypto, calculated, sizeof(calculated)};
  if (!crypto.digest(key, calculated)) return Result::CryptoFailure;
  return crypto.equal(calculated, record + kVerifierOffset, sizeof(calculated)) ? Result::Verified : Result::Mismatch;
}

bool mayWrite(Operation op, CredentialState state) {
  if (op == Operation::Create) return state == CredentialState::Unprovisioned;
  if (op == Operation::Rotate) return state == CredentialState::Valid;
  if (op == Operation::Recover) {
    return state == CredentialState::Valid || state == CredentialState::Corrupt;
  }
  return false;
}

}  // namespace

Outcome execute(Store& store, Crypto& crypto, const Request& request, IssuedKey& issued) {
  crypto.clear(&issued, sizeof(issued));
  uint8_t record[kRecordBytes]{};
  const Wipe wipe{crypto, record, sizeof(record)};
  uint8_t active = 1;  // Place the first record in slot 0.
  const auto state = load(store, active, record);
  if (state == CredentialState::StorageFailure) return {Result::StorageFailure, state};
  if (request.operation == Operation::Status) return {Result::Status, state};
  if (request.hasCurrent != needsCurrent(request.operation)) return {Result::NotAllowed, state};
  if (request.operation == Operation::Verify) {
    if (state != CredentialState::Valid) return {Result::NotAllowed, state};
    return {match(crypto, record, request.current), state};
  }
  if (!mayWrite(request.operation, state)) return {Result::NotAllowed, state};
  if (request.operation == Operation::Rotate) {
    const auto result = match(crypto, record, request.current);
    if (result != Result::Verified) return {result, state};
  }
  crypto.clear(record, sizeof(record));
  record[0] = kMagic;
  record[1] = kVersion;
  record[2] = kSha256AccessKeyProfile;
  record[3] = kAccessKeyBytes;
  uint8_t generated[kAccessKeyBytes]{};
  const Wipe wipeKey{crypto, generated, sizeof(generated)};
  if (!crypto.generate(generated)) return {Result::NoKey, state};
  if (!crypto.digest(generated, record + kVerifierOffset)) {
    return {Result::CryptoFailure, state};
  }
  const auto next = static_cast<uint8_t>(1 - active);
  uint8_t checked[kRecordBytes]{};
  const Wipe wipeChecked{crypto, checked, sizeof(checked)};
  size_t size = sizeof(checked);
  if (!store.commit(slotKey(next), record, kRecordBytes) ||
      store.read(slotKey(next), checked, size) != ReadResult::Ok ||
      size != sizeof(checked) || !crypto.equal(checked, record, sizeof(checked)) ||
      !store.commit(Key::Active, &next, 1)) {
    // A selector commit error is ambiguous; report failure, never auto-promote
    // either slot. The next explicit operation reads the actual selector.
    return {Result::StorageFailure, CredentialState::StorageFailure};
  }
  uint8_t selected = 0;
  size = 1;
  if (store.read(Key::Active, &selected, size) != ReadResult::Ok || size != 1 || selected != next) {
    return {Result::StorageFailure, CredentialState::StorageFailure};
  }
  std::memcpy(issued.bytes, generated, sizeof(generated));
  return {Result::Saved, CredentialState::Valid};
}

void Input::begin(Operation operation, uint32_t now) {
  operation_ = operation;
  started_ = now;
  collecting_ = true;
}

InputEvent Input::expire(uint32_t now, Crypto& crypto) {
  if (!collecting_ || now - started_ < kInputWindowMs) return InputEvent::Pending;
  collecting_ = false;
  draining_ = true;
  crypto.clear(bytes_, sizeof(bytes_));
  used_ = 0;
  overflow_ = false;
  return InputEvent::TimedOut;
}

InputEvent Input::push(uint8_t byte, Crypto& crypto, Request& result) {
  if (draining_) {
    if (byte == '\n') draining_ = false;
    return InputEvent::Pending;
  }
  if (!collecting_) return InputEvent::Invalid;
  if (byte != '\n') {
    if (used_ == sizeof(bytes_)) overflow_ = true;
    else bytes_[used_++] = byte;
    return InputEvent::Pending;
  }

  const Wipe wipe{crypto, bytes_, sizeof(bytes_)};
  constexpr char kConfirm[] = "CONFIRM";
  size_t size = used_;
  used_ = 0;
  collecting_ = false;
  const bool overflow = overflow_;
  overflow_ = false;
  crypto.clear(&result, sizeof(result));
  if (size && bytes_[size - 1] == '\r') --size;
  constexpr size_t kConfirmBytes = sizeof(kConfirm) - 1;
  if (overflow || size < kConfirmBytes || std::memcmp(bytes_, kConfirm, kConfirmBytes) != 0) {
    return InputEvent::Invalid;
  }
  if (needsCurrent(operation_)) {
    if (size != kConfirmBytes + 1 + kAccessKeyHexBytes || bytes_[kConfirmBytes] != '\t') {
      return InputEvent::Invalid;
    }
    for (size_t i = 0; i < kAccessKeyBytes; ++i) {
      const auto* pair = bytes_ + kConfirmBytes + 1 + 2 * i;
      const int high = hexDigit(pair[0]), low = hexDigit(pair[1]);
      if (high < 0 || low < 0) {
        crypto.clear(&result, sizeof(result));
        return InputEvent::Invalid;
      }
      result.current[i] = static_cast<uint8_t>((high << 4) | low);
    }
    result.hasCurrent = true;
  } else if (size != kConfirmBytes) {
    return InputEvent::Invalid;
  }
  result.operation = operation_;
  return InputEvent::Accepted;
}

}  // namespace admin
}  // namespace wavora
#endif
