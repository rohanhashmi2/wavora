#include "WifiManager.h"

#if __has_include("arduino_secrets.h")
#include "arduino_secrets.h"
#endif

#if defined(SECRET_SSID) && defined(SECRET_PASS)
#include <Arduino.h>
#include <WiFi.h>
#endif

namespace wavora {

#if defined(SECRET_SSID) && defined(SECRET_PASS)
namespace {

constexpr uint32_t kConnectionTimeoutMs = 15000;
constexpr char kSsid[] = SECRET_SSID;
constexpr char kPassword[] = SECRET_PASS;
constexpr bool kConfigured = kSsid[0] != '\0' && kPassword[0] != '\0';

template <typename Address>
uint32_t ipv4Key(const Address& ip) {
  return (uint32_t{ip[0]} << 24) | (uint32_t{ip[1]} << 16) | (uint32_t{ip[2]} << 8) | ip[3];
}

uint32_t retryDelayMs(uint32_t retryCount) {
  return retryCount < 5 ? (uint32_t{2000} << retryCount) : uint32_t{60000};
}

uint32_t elapsedSince(uint32_t since) {
  return static_cast<uint32_t>(millis()) - since;
}

bool inBackoff(WifiState state) {
  return state == WifiState::Failed || state == WifiState::TimedOut || state == WifiState::Disconnected;
}

bool hasCurrentIpv4() {
  // Arduino link status is published asynchronously. Require current station
  // interface bits too, so a delayed status alone cannot complete an attempt.
  return WiFi.status() == WL_CONNECTED && WiFi.STA.connected() && WiFi.STA.hasIP();
}

}  // namespace

void WifiManager::poll() {
  if (!kConfigured || shutdownFailed_) return;

  if (state_ == WifiState::Disabled) {
    heapBeforeStart_ = ESP.getFreeHeap();
    startAttempt();
    return;
  }
  if (inBackoff(state_)) {
    if (elapsedSince(phaseStartedAt_) >= retryDelayMs(retryCount_)) {
      if (retryCount_ != UINT32_MAX) ++retryCount_;
      startAttempt();
    }
    return;
  }

  if (state_ == WifiState::Starting || state_ == WifiState::Connecting) {
    if (elapsedSince(phaseStartedAt_) >= kConnectionTimeoutMs) {
      stop(WifiState::TimedOut);
      return;
    }
    if (state_ == WifiState::Starting) {
      // Wait for the core's STA_START status as well as the interface bit.
      // The bit can be set before the queued event replaces the old link status.
      // Avoid calling STA.connect() on an associated interface (it can wait).
      if (!WiFi.STA.started() || WiFi.status() != WL_DISCONNECTED || WiFi.STA.connected()) return;
      if (WiFi.STA.connect(kSsid, kPassword)) state_ = WifiState::Connecting;
      else stop(WifiState::Failed);
      return;
    }
    if (hasCurrentIpv4()) {
      state_ = WifiState::Connected;
      retryCount_ = 0;
      discovery_.poll(ipv4Key(WiFi.localIP()));
    } else if (WiFi.status() == WL_CONNECT_FAILED) {
      stop(WifiState::Failed);
    }
  } else if (state_ == WifiState::Connected) {
    if (hasCurrentIpv4()) discovery_.poll(ipv4Key(WiFi.localIP()));
    else stop(WifiState::Disconnected);
  }
}

void WifiManager::startAttempt() {
  phaseStartedAt_ = millis();
  WiFi.persistent(false);
  WiFi.setAutoReconnect(false);
  if (WiFi.mode(WIFI_STA)) state_ = WifiState::Starting;
  else stop(WifiState::Failed);
}

void WifiManager::stop(WifiState reason) {
  state_ = reason;
  discovery_.poll(0);
  // A full driver/interface stop separates attempts, including the core's
  // internal first-disconnect retry. Never start again if it returns failure.
  shutdownFailed_ = !WiFi.mode(WIFI_OFF);
  phaseStartedAt_ = millis();
}
#else
void WifiManager::poll() {}
#endif

WifiStatus WifiManager::status() const {
  WifiStatus result;
  result.state = state_;
  result.heapBeforeStart = heapBeforeStart_;
  result.retryCount = retryCount_;
  result.shutdownFailed = shutdownFailed_;
#if defined(SECRET_SSID) && defined(SECRET_PASS)
  if (!kConfigured) return result;
  result.retryScheduled = !shutdownFailed_ && inBackoff(state_);
  if (result.retryScheduled) {
    const auto elapsed = elapsedSince(phaseStartedAt_);
    const auto delayMs = retryDelayMs(retryCount_);
    result.retryInMs = elapsed < delayMs ? delayMs - elapsed : 0;
  }
  if (state_ == WifiState::Connected) {
    if (!hasCurrentIpv4()) {
      // The core can publish link loss between the poll and a Serial query.
      result.state = WifiState::Disconnected;
    } else {
      const auto ip = WiFi.localIP();
      for (uint8_t i = 0; i < 4; ++i) result.ip[i] = ip[i];
      result.rssi = WiFi.RSSI();
      result.discovery = discovery_.status(ipv4Key(ip));
    }
  }
#endif
  return result;
}

}  // namespace wavora
