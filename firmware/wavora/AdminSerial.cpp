#include "AdminSerial.h"
#include "AdminAccess.h"
#include "SessionEntropy.h"

#if defined(ARDUINO_ARCH_ESP32)
#include <Arduino.h>
#include <atomic>
#include <bootloader_random.h>
#include <cstring>
#include <esp_random.h>
#include <freertos/semphr.h>
#include <mbedtls/platform_util.h>
#include <nvs.h>
#include <psa/crypto.h>

extern "C" {
#include <mbedtls/constant_time.h>  // Bundled header does not declare C linkage.
}

namespace wavora {
namespace {

using namespace admin;
constexpr char kNamespace[] = "wavora-admin";
constexpr unsigned kKeysPerBoot = 8;
constexpr uint32_t kCooldownMs = 2000;
constexpr uint32_t kAdminStackBytes = 6144;
StaticSemaphore_t credentialMutexStorage;
SemaphoreHandle_t credentialMutex;
uint64_t credentialGeneration = 1;
bool credentialAmbiguous = false;

const char* keyName(Key key) {
  switch (key) {
    case Key::Active: return "active";
    case Key::Slot0: return "record0";
    case Key::Slot1: return "record1";
  }
  return "";
}

class NvsStore final : public Store {
 public:
  ReadResult read(Key key, uint8_t* bytes, size_t& size) override {
    nvs_handle_t handle;
    auto status = nvs_open(kNamespace, NVS_READONLY, &handle);
    if (status == ESP_ERR_NVS_NOT_FOUND) return ReadResult::Missing;
    if (status != ESP_OK) return ReadResult::Failed;
    status = nvs_get_blob(handle, keyName(key), bytes, &size);
    nvs_close(handle);
    if (status == ESP_OK) return ReadResult::Ok;
    if (status == ESP_ERR_NVS_NOT_FOUND) return ReadResult::Missing;
    if (status == ESP_ERR_NVS_TYPE_MISMATCH) return ReadResult::Malformed;
    if (status == ESP_ERR_NVS_INVALID_LENGTH) return ReadResult::Oversized;
    return ReadResult::Failed;
  }

  bool commit(Key key, const uint8_t* bytes, size_t size) override {
    nvs_handle_t handle;
    if (nvs_open(kNamespace, NVS_READWRITE, &handle) != ESP_OK) return false;
    const bool saved = nvs_set_blob(handle, keyName(key), bytes, size) == ESP_OK && nvs_commit(handle) == ESP_OK;
    nvs_close(handle);
    return saved;
  }
};

class SdkCrypto final : public Crypto {
 public:
  void prepare() {
    // Arduino has not started Wi-Fi/Bluetooth; no Wavora ADC or I2S user exists.
    // Enable the documented SAR entropy source only during this boot step.
    bootloader_random_enable();
    ready_ = psa_crypto_init() == PSA_SUCCESS;
    if (ready_) {
      esp_fill_random(keys_, sizeof(keys_));
      seedSessionEntropy();
    }
    bootloader_random_disable();
  }

  bool generate(uint8_t* bytes) override {
    if (!ready_ || nextKey_ == kKeysPerBoot) return false;
    auto& key = keys_[nextKey_++];
    std::memcpy(bytes, key, sizeof(key));
    clear(key, sizeof(key));
    return true;
  }

  bool digest(const uint8_t* key, uint8_t* verifier) override {
    if (!ready_) return false;
    size_t written = 0;
    return psa_hash_compute(PSA_ALG_SHA_256, key, kAccessKeyBytes, verifier, kVerifierBytes,
                            &written) == PSA_SUCCESS && written == kVerifierBytes;
  }

  bool equal(const uint8_t* a, const uint8_t* b, size_t size) override {
    return mbedtls_ct_memcmp(a, b, size) == 0;
  }

  void clear(void* bytes, size_t size) override { mbedtls_platform_zeroize(bytes, size); }
  bool ready() const { return ready_; }

 private:
  uint8_t keys_[kKeysPerBoot][kAccessKeyBytes]{};
  unsigned nextKey_ = 0;
  bool ready_ = false;
};

enum class Phase : uint8_t { Idle, Queued, Done };
std::atomic<Phase> phase{Phase::Idle};
TaskHandle_t task;
SdkCrypto crypto;
Input input;
Request request{};
IssuedKey issued{};
Outcome outcome{};
Operation submitted;
uint32_t workMs, heapBefore, heapAfter;
uint32_t lastAttempt;
bool cooldown = false;

void run(void*) {
  NvsStore store;
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    if (phase.load() != Phase::Queued) continue;
    heapBefore = ESP.getFreeHeap();
    const uint32_t start = millis();
    if (!credentialMutex || xSemaphoreTake(credentialMutex, portMAX_DELAY) != pdTRUE) {
      outcome = {Result::StorageFailure, CredentialState::StorageFailure};
    } else {
      outcome = execute(store, crypto, request, issued);
      const bool update = request.operation == Operation::Create || request.operation == Operation::Rotate ||
                          request.operation == Operation::Recover;
      if (outcome.result == Result::Saved || outcome.result == Result::StorageFailure) {
        ++credentialGeneration;
        if (outcome.result == Result::Saved) credentialAmbiguous = false;
        else if (update) credentialAmbiguous = true;
      }
      xSemaphoreGive(credentialMutex);
    }
    workMs = millis() - start;
    crypto.clear(&request, sizeof(request));
    heapAfter = ESP.getFreeHeap();
    phase.store(Phase::Done);
  }
}

void submit() {
  // Keep credential work off the Serial loop and RF worker.
  if (!task && xTaskCreatePinnedToCore(run, "wavora-admin", kAdminStackBytes, nullptr,
                                      tskIDLE_PRIORITY, &task, xPortGetCoreID()) != pdPASS) {
    task = nullptr;
    crypto.clear(&request, sizeof(request));
    Serial.println("Admin: worker unavailable.");
    return;
  }
  submitted = request.operation;
  phase.store(Phase::Queued);
  xTaskNotifyGive(task);
}

const char* stateText(CredentialState state) {
  switch (state) {
    case CredentialState::Unprovisioned: return "unprovisioned";
    case CredentialState::Valid: return "valid";
    case CredentialState::Corrupt: return "corrupt";
    case CredentialState::Unsupported: return "unsupported credential profile";
    case CredentialState::StorageFailure: return "storage failure";
  }
  return "unavailable";
}

const char* resultText(Result result) {
  switch (result) {
    case Result::Status: return "status";
    case Result::Saved: return "credentials saved";
    case Result::Verified: return "credentials verified";
    case Result::Mismatch: return "credentials did not match";
    case Result::NotAllowed: return "operation not allowed in current state";
    case Result::StorageFailure: return "storage failure; check status before retrying";
    case Result::CryptoFailure: return "key verification unavailable";
    case Result::NoKey: return "no fresh key available; reboot before another update";
  }
  return "unavailable";
}

void rateLimit() {
  cooldown = true;
  lastAttempt = millis();
}

}  // namespace

void prepareAdminSerial() {
  credentialMutex = xSemaphoreCreateMutexStatic(&credentialMutexStorage);
  crypto.prepare();
}

AdminAccess::AdminAccess()
    : locked_(credentialMutex && xSemaphoreTake(credentialMutex, 0) == pdTRUE) {}

AdminAccess::~AdminAccess() {
  if (locked_) xSemaphoreGive(credentialMutex);
}

bool AdminAccess::available() const {
  if (!locked_ || credentialAmbiguous || !crypto.ready() || !sessionEntropyReady()) return false;
  NvsStore store;
  Request status{};
  status.operation = Operation::Status;
  IssuedKey unused{};
  const auto current = execute(store, crypto, status, unused);
  if (current.state != CredentialState::Valid) ++credentialGeneration;
  return current.state == CredentialState::Valid;
}

admin::Outcome AdminAccess::verify(const uint8_t* key) const {
  if (!locked_ || credentialAmbiguous || !crypto.ready() || !sessionEntropyReady()) {
    return {Result::StorageFailure, CredentialState::StorageFailure};
  }
  NvsStore store;
  Request login{};
  login.operation = Operation::Verify;
  login.hasCurrent = true;
  std::memcpy(login.current, key, sizeof(login.current));
  IssuedKey unused{};
  const auto result = execute(store, crypto, login, unused);
  crypto.clear(&login, sizeof(login));
  if (result.state != CredentialState::Valid || result.result == Result::CryptoFailure) {
    ++credentialGeneration;
  }
  return result;
}

uint64_t AdminAccess::generation() const { return locked_ ? credentialGeneration : 0; }

bool AdminAccess::random(uint8_t* output, size_t size) const {
  if (!locked_ || !sessionEntropyReady()) return false;
  if (drawSessionEntropy(output, size)) return true;
  ++credentialGeneration;
  return false;
}

bool AdminAccess::equal(const uint8_t* a, const uint8_t* b, size_t size) {
  return crypto.equal(a, b, size);
}

void AdminAccess::clear(void* bytes, size_t size) { crypto.clear(bytes, size); }

void pollAdminSerial() {
  if (input.expire(millis(), crypto) == InputEvent::TimedOut) {
    rateLimit();
    Serial.println("Admin: timed out; send a blank line to clear input.");
  }
  if (phase.load() != Phase::Done) return;
  if (submitted != Operation::Status) rateLimit();
  Serial.printf("Admin: %s (%s).\n", resultText(outcome.result), stateText(outcome.state));
  if (outcome.result == Result::Saved) {
    constexpr char kHex[] = "0123456789abcdef";
    char receipt[kAccessKeyHexBytes + 1]{};
    for (size_t i = 0; i < kAccessKeyBytes; ++i) {
      receipt[2 * i] = kHex[issued.bytes[i] >> 4];
      receipt[2 * i + 1] = kHex[issued.bytes[i] & 15];
    }
    Serial.printf("Admin receipt: %s\n", receipt);
    crypto.clear(receipt, sizeof(receipt));
    crypto.clear(&issued, sizeof(issued));
  }
  if (submitted != Operation::Status) {
    Serial.printf("Admin work: %lu ms; heap before/after %lu/%lu bytes.\n",
                  static_cast<unsigned long>(workMs),
                  static_cast<unsigned long>(heapBefore), static_cast<unsigned long>(heapAfter));
  }
  phase.store(Phase::Idle);
}

void startAdminCommand(Operation operation) {
  if (phase.load() != Phase::Idle) {
    Serial.println("Admin: busy.");
    return;
  }
  if (operation == Operation::Status) {
    request.operation = operation;
    submit();
    return;
  }
  if (cooldown && static_cast<uint32_t>(millis()) - lastAttempt < kCooldownMs) {
    Serial.println("Admin: wait before trying again.");
    return;
  }
  if (!crypto.ready()) {
    Serial.println("Admin: secure credential operations unavailable.");
    return;
  }
  input.begin(operation, millis());
  Serial.println("Admin: ready for one confirmed USB frame.");
}

bool consumeAdminByte(uint8_t byte) {
  if (!input.active()) return false;
  const auto event = input.push(byte, crypto, request);
  if (event == InputEvent::Accepted) {
    rateLimit();
    submit();
  } else if (event == InputEvent::Invalid) {
    rateLimit();
    Serial.println("Admin: invalid or unconfirmed input.");
  }
  return true;
}

}  // namespace wavora
#else
namespace wavora {
void prepareAdminSerial() {}
void pollAdminSerial() {}
void startAdminCommand(admin::Operation) {}
bool consumeAdminByte(uint8_t) { return false; }
}  // namespace wavora
#endif
