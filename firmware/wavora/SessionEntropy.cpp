#include "SessionEntropy.h"

#if defined(ARDUINO_ARCH_ESP32) && __has_include("arduino_secrets.h")
#include "arduino_secrets.h"
#endif

#if defined(ARDUINO_ARCH_ESP32) && defined(SECRET_SSID) && defined(SECRET_PASS)
#include <esp_random.h>

extern "C" {
#include <mbedtls/private/ctr_drbg.h>  // Bundled SDK 6.1.1 driver API.
}

namespace wavora {
namespace {

constexpr bool kNetworkConfigured = (SECRET_SSID)[0] != '\0' && (SECRET_PASS)[0] != '\0';
constexpr int kReseedInterval = 1000000;
mbedtls_ctr_drbg_context generator;
bool entropyActive = false;
bool ready = false;

int sessionEntropy(void*, unsigned char* output, size_t size) {
  if (!entropyActive) return MBEDTLS_ERR_CTR_DRBG_ENTROPY_SOURCE_FAILED;
  esp_fill_random(output, size);
  return 0;
}

}  // namespace

void seedSessionEntropy() {
  if (!kNetworkConfigured) return;
  constexpr unsigned char kPersonalization[] = "Wavora HTTP sessions v1";
  mbedtls_ctr_drbg_init(&generator);
  entropyActive = true;
  ready = mbedtls_ctr_drbg_seed(&generator, sessionEntropy, nullptr,
                              kPersonalization, sizeof(kPersonalization) - 1) == 0;
  entropyActive = false;
  if (ready) mbedtls_ctr_drbg_set_reseed_interval(&generator, kReseedInterval);
  else mbedtls_ctr_drbg_free(&generator);
}

bool sessionEntropyReady() { return kNetworkConfigured && ready; }

bool drawSessionEntropy(uint8_t* output, size_t size) {
  if (!sessionEntropyReady()) return false;
  if (mbedtls_ctr_drbg_random(&generator, output, size) == 0) return true;
  ready = false;
  mbedtls_ctr_drbg_free(&generator);
  return false;
}

}  // namespace wavora
#else
namespace wavora {
void seedSessionEntropy() {}
bool sessionEntropyReady() { return false; }
bool drawSessionEntropy(uint8_t*, size_t) { return false; }
}  // namespace wavora
#endif
