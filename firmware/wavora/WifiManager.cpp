#include "WifiManager.h"

#if __has_include("arduino_secrets.h")
#include "arduino_secrets.h"
#include <Arduino.h>
#include <WiFi.h>
#endif

namespace wavora {

#if __has_include("arduino_secrets.h")
namespace {

constexpr uint32_t kConnectionTimeoutMs = 15000;
constexpr char kSsid[] = SECRET_SSID;
constexpr char kPassword[] = SECRET_PASS;

}  // namespace

void WifiManager::poll() {
  if (!attempted_) {
    attempted_ = true;
    if (kSsid[0] == '\0' || kPassword[0] == '\0') return;

    heapBeforeStart_ = ESP.getFreeHeap();
    startedAt_ = millis();
    WiFi.persistent(false);
    WiFi.setAutoReconnect(false);
    if (WiFi.mode(WIFI_STA)) {
      state_ = WifiState::Starting;
    } else {
      stop(WifiState::Failed);
    }
    return;
  }

  if (state_ == WifiState::Starting || state_ == WifiState::Connecting) {
    if (static_cast<uint32_t>(millis() - startedAt_) >= kConnectionTimeoutMs) {
      stop(WifiState::TimedOut);
      return;
    }
    if (state_ == WifiState::Starting) {
      // Avoid WiFi.begin()/STA.begin(), which wait for the interface internally.
      if (!WiFi.STA.started()) return;
      if (WiFi.STA.connect(kSsid, kPassword)) state_ = WifiState::Connecting;
      else stop(WifiState::Failed);
      return;
    }
    // WL_CONNECTED on this core means station IPv4 acquisition, not just association.
    const auto link = WiFi.status();
    if (link == WL_CONNECTED) state_ = WifiState::Connected;
    else if (link == WL_CONNECT_FAILED) stop(WifiState::Failed);
  } else if (state_ == WifiState::Connected && WiFi.status() != WL_CONNECTED) {
    stop(WifiState::Disconnected);
  }
}

void WifiManager::stop(WifiState reason) {
  state_ = reason;
  shutdownFailed_ = !WiFi.mode(WIFI_OFF);
}
#else
void WifiManager::poll() {}
#endif

WifiStatus WifiManager::status() const {
  WifiStatus result;
  result.state = state_;
  result.heapBeforeStart = heapBeforeStart_;
  result.shutdownFailed = shutdownFailed_;
#if __has_include("arduino_secrets.h")
  if (state_ == WifiState::Connected) {
    if (WiFi.status() != WL_CONNECTED) {
      // The core can publish link loss between the poll and a Serial query.
      result.state = WifiState::Disconnected;
    } else {
      const auto ip = WiFi.localIP();
      for (uint8_t i = 0; i < 4; ++i) result.ip[i] = ip[i];
      result.rssi = WiFi.RSSI();
    }
  }
#endif
  return result;
}

}  // namespace wavora
