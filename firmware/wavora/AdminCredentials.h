#pragma once

#include <stddef.h>
#include <stdint.h>

namespace wavora {
namespace admin {

constexpr char kUsername[] = "admin";
constexpr size_t kAccessKeyBytes = 32;
constexpr size_t kAccessKeyHexBytes = 2 * kAccessKeyBytes;
constexpr size_t kVerifierBytes = 32;
constexpr uint32_t kInputWindowMs = 30000;
constexpr size_t kRecordBytes = 4 + kVerifierBytes;

enum class CredentialState : uint8_t { Unprovisioned, Valid, Corrupt, Unsupported, StorageFailure };
enum class Operation : uint8_t { Status, Create, Verify, Rotate, Recover };
enum class Result : uint8_t { Status, Saved, Verified, Mismatch, NotAllowed, StorageFailure, CryptoFailure, NoKey };
enum class Key : uint8_t { Active, Slot0, Slot1 };
enum class ReadResult : uint8_t { Ok, Missing, Malformed, Oversized, Failed };

struct Store {
  virtual ReadResult read(Key key, uint8_t* bytes, size_t& size) = 0;
  virtual bool commit(Key key, const uint8_t* bytes, size_t size) = 0;
 protected:
  ~Store() = default;
};

struct Crypto {
  virtual bool generate(uint8_t* key) = 0;
  virtual bool digest(const uint8_t* key, uint8_t* verifier) = 0;
  virtual bool equal(const uint8_t* a, const uint8_t* b, size_t size) = 0;
  virtual void clear(void* bytes, size_t size) = 0;
 protected:
  ~Crypto() = default;
};

struct Request {
  Operation operation;
  bool hasCurrent;
  uint8_t current[kAccessKeyBytes];
};

struct IssuedKey {
  uint8_t bytes[kAccessKeyBytes];
};

struct Outcome {
  Result result;
  CredentialState state;
};

// Only Saved populates issued. The caller must wipe it after one delivery.
Outcome execute(Store& store, Crypto& crypto, const Request& request, IssuedKey& issued);

enum class InputEvent : uint8_t { Pending, Accepted, Invalid, TimedOut };

// Separate from the lighting line parser. After timeout, swallow bytes through
// LF so a partial credential frame cannot turn into a lighting command.
class Input {
 public:
  bool active() const { return collecting_ || draining_; }
  void begin(Operation operation, uint32_t now);
  InputEvent expire(uint32_t now, Crypto& crypto);
  InputEvent push(uint8_t byte, Crypto& crypto, Request& result);

 private:
  static constexpr size_t kCapacity = sizeof("CONFIRM\t") - 1 + kAccessKeyHexBytes + 1;
  uint8_t bytes_[kCapacity]{};
  size_t used_ = 0;
  uint32_t started_ = 0;
  Operation operation_ = Operation::Status;
  bool collecting_ = false, draining_ = false, overflow_ = false;
};

}  // namespace admin
}  // namespace wavora
