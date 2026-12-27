#include "AdminCredentials.h"

#include <array>
#include <cassert>
#include <cstring>
#include <iostream>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <string>
#include <vector>

namespace {
using namespace wavora::admin;

bool sha256(const void* input, size_t size, uint8_t* output) {
  unsigned written = 0;
  return EVP_Digest(input, size, output, &written, EVP_sha256(), nullptr) == 1 &&
         written == kVerifierBytes;
}

class HostCrypto final : public Crypto {
 public:
  bool generate(uint8_t* bytes) override {
    if (noKey) return false;
    std::memset(bytes, keys++, kAccessKeyBytes);
    return true;
  }
  bool digest(const uint8_t* key, uint8_t* verifier) override {
    ++calls;
    return !failHash && sha256(key, kAccessKeyBytes, verifier);
  }
  bool equal(const uint8_t* a, const uint8_t* b, size_t size) override { return CRYPTO_memcmp(a, b, size) == 0; }
  void clear(void* bytes, size_t size) override { OPENSSL_cleanse(bytes, size); }
  unsigned keys = 0, calls = 0;
  bool noKey = false, failHash = false;
};

class MemoryStore final : public Store {
 public:
  ReadResult read(Key key, uint8_t* bytes, size_t& size) override {
    if (failRead) return ReadResult::Failed;
    const auto& value = values[static_cast<size_t>(key)];
    if (value.empty()) return ReadResult::Missing;
    if (size < value.size()) return ReadResult::Oversized;
    size = value.size();
    std::memcpy(bytes, value.data(), size);
    return ReadResult::Ok;
  }
  bool commit(Key key, const uint8_t* bytes, size_t size) override {
    ++writes;
    auto& value = values[static_cast<size_t>(key)];
    if (writes == failAt) {
      if (partial && key != Key::Active) value.assign(bytes, bytes + size / 2);
      if (applied) value.assign(bytes, bytes + size);
      return false;
    }
    value.assign(bytes, bytes + size);
    return true;
  }
  std::vector<uint8_t>& active() { return values[values[0][0] == 0 ? 1 : 2]; }
  std::array<std::vector<uint8_t>, 3> values;
  unsigned writes = 0, failAt = 0;
  bool failRead = false, partial = false, applied = false;
};

Request credential(Operation op, int key = -1) {
  Request request{};
  request.operation = op;
  request.hasCurrent = key >= 0;
  if (request.hasCurrent) std::memset(request.current, key, sizeof(request.current));
  return request;
}

Outcome run(Store& store, HostCrypto& crypto, const Request& request) {
  IssuedKey issued;
  std::memset(&issued, 0xff, sizeof(issued));
  const auto outcome = execute(store, crypto, request, issued);
  for (auto byte : issued.bytes) {
    assert(byte == (outcome.result == Result::Saved ? crypto.keys - 1 : 0));
  }
  return outcome;
}

void checkPublishedVectors() {
  // RFC 6234 SHA-256 "abc" test vector.
  constexpr uint8_t expected[] = {
    0xba,0x78,0x16,0xbf,0x8f,0x01,0xcf,0xea,0x41,0x41,0x40,0xde,0x5d,0xae,0x22,0x23,
    0xb0,0x03,0x61,0xa3,0x96,0x17,0x7a,0x9c,0xb4,0x10,0xff,0x61,0xf2,0x00,0x15,0xad,
  };
  uint8_t actual[kVerifierBytes]{};
  assert(sha256("abc", 3, actual));
  assert(CRYPTO_memcmp(actual, expected, sizeof(actual)) == 0);
}

void checkRecords() {
  MemoryStore store;
  HostCrypto crypto;
  const auto status = credential(Operation::Status);
  const auto create = credential(Operation::Create);
  const auto verify = credential(Operation::Verify, 0);
  const auto recover = credential(Operation::Recover);
  assert(run(store, crypto, status).state == CredentialState::Unprovisioned);
  assert(run(store, crypto, verify).result == Result::NotAllowed && crypto.calls == 0);
  assert(run(store, crypto, credential(Operation::Create, 1)).result == Result::NotAllowed);
  assert(run(store, crypto, create).result == Result::Saved);
  assert(run(store, crypto, create).result == Result::NotAllowed);
  assert(run(store, crypto, verify).result == Result::Verified);
  const auto initial = store.active();
  assert(initial.size() == kRecordBytes && initial[0] == 'W' &&
         initial[1] == 2 && initial[2] == 2 && initial[3] == 32);
  // Independent SHA-256 fixture for 32 raw zero bytes, not 64 text digits.
  constexpr uint8_t expected[kVerifierBytes] = {
    0x66,0x68,0x7a,0xad,0xf8,0x62,0xbd,0x77,0x6c,0x8f,0xc1,0x8b,0x8e,0x9f,0x8e,0x20,
    0x08,0x97,0x14,0x85,0x6e,0xe2,0x33,0xb3,0x90,0x2a,0x59,0x1d,0x0d,0x5f,0x29,0x25,
  };
  assert(CRYPTO_memcmp(initial.data() + kRecordBytes - kVerifierBytes, expected, sizeof(expected)) == 0);
  assert(run(store, crypto, credential(Operation::Rotate, 1)).result == Result::Mismatch);
  assert(store.active() == initial);
  assert(run(store, crypto, credential(Operation::Rotate, 0)).result == Result::Saved);
  const auto verifyNew = credential(Operation::Verify, 1);
  HostCrypto reboot;
  assert(run(store, reboot, verify).result == Result::Mismatch);
  assert(run(store, reboot, verifyNew).result == Result::Verified);

  const auto replaced = store.active();
  store.active()[1] = 9;
  assert(run(store, crypto, status).state == CredentialState::Unsupported);
  assert(run(store, crypto, verify).result == Result::NotAllowed);
  assert(run(store, crypto, recover).result == Result::NotAllowed);
  store.active().resize(89);
  assert(run(store, crypto, status).state == CredentialState::Unsupported);
  assert(run(store, crypto, recover).result == Result::NotAllowed);
  store.active() = replaced;
  store.active()[3] = 0;
  assert(run(store, crypto, status).state == CredentialState::Corrupt);
  store.active() = replaced;
  store.active().back() ^= 1;  // A structurally valid damaged verifier must not authenticate.
  assert(run(store, crypto, verifyNew).result == Result::Mismatch);
  store.active().resize(4);
  assert(run(store, crypto, status).state == CredentialState::Corrupt);
  assert(run(store, crypto, create).result == Result::NotAllowed);
  assert(run(store, crypto, recover).result == Result::Saved);
  assert(run(store, crypto, credential(Operation::Verify, 2)).result == Result::Verified);
  store.values[0] = {2};
  assert(run(store, crypto, status).state == CredentialState::Corrupt);
  store.failRead = true;
  const auto before = store.writes;
  assert(run(store, crypto, recover).result == Result::StorageFailure);
  assert(before == store.writes);
}

void checkUnsupportedProfiles() {
  HostCrypto crypto;
  MemoryStore store;
  store.values[0] = {0};
  std::vector<uint8_t> legacy(88, 0);
  legacy[0] = 'W';
  legacy[1] = legacy[2] = 1;
  for (const auto& unsupported : {legacy, std::vector<uint8_t>{'W', 1},
                                 std::vector<uint8_t>{'W', 9, 2}, std::vector<uint8_t>{'W', 2, 9}}) {
    store.active() = unsupported;
    const auto original = store.values;
    assert(run(store, crypto, credential(Operation::Status)).state == CredentialState::Unsupported);
    assert(run(store, crypto, credential(Operation::Create)).result == Result::NotAllowed);
    assert(run(store, crypto, credential(Operation::Verify, 0)).result == Result::NotAllowed);
    assert(run(store, crypto, credential(Operation::Rotate, 0)).result == Result::NotAllowed);
    assert(run(store, crypto, credential(Operation::Recover)).result == Result::NotAllowed);
    assert(store.values == original && store.writes == 0 && crypto.calls == 0 && crypto.keys == 0);
  }
}

void checkInterruptedUpdates() {
  HostCrypto crypto;
  const auto create = credential(Operation::Create);
  const auto status = credential(Operation::Status);
  const auto recover = credential(Operation::Recover);
  MemoryStore firstBoot;
  firstBoot.failAt = 2;
  assert(run(firstBoot, crypto, create).result == Result::StorageFailure);
  assert(!firstBoot.values[1].empty());  // The staged slot alone must never become active.
  assert(run(firstBoot, crypto, status).state == CredentialState::Unprovisioned);

  MemoryStore store;
  assert(run(store, crypto, create).result == Result::Saved);
  const auto verify = credential(Operation::Verify, 1);
  auto old = store.active();
  store.failAt = store.writes + 1;
  store.partial = true;
  assert(run(store, crypto, recover).result == Result::StorageFailure);
  assert(store.active() == old && run(store, crypto, verify).result == Result::Verified);
  store.failAt = store.writes + 2;
  assert(run(store, crypto, recover).result == Result::StorageFailure);
  assert(store.active() == old && run(store, crypto, verify).result == Result::Verified);
  store.failAt = store.writes + 2;
  store.applied = true;  // SDK reports failure after applying the selector.
  assert(run(store, crypto, recover).result == Result::StorageFailure);
  assert(run(store, crypto, verify).result == Result::Mismatch);
  assert(run(store, crypto, credential(Operation::Verify, 4)).result == Result::Verified);
  crypto.noKey = true;
  assert(run(store, crypto, recover).result == Result::NoKey);
  crypto.noKey = false;
  crypto.failHash = true;
  assert(run(store, crypto, recover).result == Result::CryptoFailure);
}

InputEvent feed(Input& input, HostCrypto& crypto, Request& result, const std::string& line) {
  InputEvent event = InputEvent::Pending;
  for (uint8_t c : line) event = input.push(c, crypto, result);
  return event;
}

void checkInput() {
  HostCrypto crypto;
  Input input;
  Request result{};
  for (const auto& text : {"r1\n", "CANCEL\n", "CONFIRM\towner\tshort\n", "CONFIRM \n"}) {
    input.begin(Operation::Create, 0);
    assert(feed(input, crypto, result, text) == InputEvent::Invalid && !input.active());
    assert(!result.hasCurrent);
  }
  input.begin(Operation::Create, 0);
  assert(feed(input, crypto, result, std::string(256, 'x') + "r1\n") == InputEvent::Invalid);
  input.begin(Operation::Create, UINT32_MAX - 100);
  assert(feed(input, crypto, result, "CONFI") == InputEvent::Pending);
  assert(input.expire(kInputWindowMs - 102, crypto) == InputEvent::Pending);
  assert(input.expire(kInputWindowMs - 101, crypto) == InputEvent::TimedOut);
  assert(input.active());
  assert(feed(input, crypto, result, "r1\n") == InputEvent::Pending && !input.active());
  input.begin(Operation::Recover, 0);
  assert(feed(input, crypto, result, "CONFIRM\n") == InputEvent::Accepted);
  assert(result.operation == Operation::Recover && !result.hasCurrent);
  input.begin(Operation::Rotate, 0);
  assert(feed(input, crypto, result, "CONFIRM\n") == InputEvent::Invalid);
  input.begin(Operation::Rotate, 0);
  assert(feed(input, crypto, result, "CONFIRM\t" + std::string(63, 'c') + "G\n") == InputEvent::Invalid);
  for (auto byte : result.current) assert(byte == 0);
  input.begin(Operation::Rotate, 0);
  const std::string maximum = "CONFIRM\t" + std::string(64, 'c') + "\r\n";
  assert(feed(input, crypto, result, maximum) == InputEvent::Accepted);
  assert(result.hasCurrent && result.operation == Operation::Rotate && !input.active());
  for (auto byte : result.current) assert(byte == 0xcc);
}
}  // namespace

int main() {
  checkPublishedVectors();
  std::cout << "PASS RFC 6234 SHA-256 vector\n";
  checkRecords();
  std::cout << "PASS access-key record, no defaults, verification, rotation and recovery\n";
  checkUnsupportedProfiles();
  std::cout << "PASS old and unknown profiles cannot verify, rotate, recover, or be overwritten\n";
  checkInterruptedUpdates();
  std::cout << "PASS interrupted slots, selector failures, crypto and storage errors\n";
  checkInput();
  std::cout << "PASS bounded confirmation input, malformed frames, timeout and rollover\n";
}
