#pragma once

#include <cassert>
#include <cstdint>
#include <cstring>

enum wifi_mode_t { WIFI_OFF, WIFI_STA };
enum wl_status_t { WL_STOPPED, WL_DISCONNECTED, WL_IDLE_STATUS, WL_NO_SSID_AVAIL,
                   WL_CONNECTED, WL_CONNECT_FAILED, WL_CONNECTION_LOST };

struct FakeStation {
  bool ready = false;
  bool connectOk = true;
  unsigned connectCalls = 0;

  bool started() const { return ready; }
  bool connect(const char* ssid, const char* password) {
    assert(ready);
    assert(std::strcmp(ssid, "wavora-host-test-network") == 0);
    assert(std::strcmp(password, "mock-passphrase-only") == 0);
    ++connectCalls;
    return connectOk;
  }
};

struct FakeWiFi {
  FakeStation STA;
  wl_status_t link = WL_STOPPED;
  bool storagePersistent = true;
  bool autoReconnect = true;
  bool startOk = true;
  bool stopOk = true;
  unsigned starts = 0;
  unsigned stops = 0;
  uint8_t ip[4]{192, 0, 2, 10};  // Documentation-only address.
  int32_t signal = -47;
  mutable unsigned ipReads = 0;
  mutable unsigned signalReads = 0;

  void persistent(bool enabled) { storagePersistent = enabled; }
  bool setAutoReconnect(bool enabled) {
    autoReconnect = enabled;
    return true;
  }
  bool mode(wifi_mode_t mode) {
    if (mode == WIFI_STA) {
      assert(!storagePersistent && !autoReconnect);
      ++starts;
      return startOk;
    }
    ++stops;
    return stopOk;
  }
  wl_status_t status() const { return link; }
  const uint8_t* localIP() const {
    assert(link == WL_CONNECTED);
    ++ipReads;
    return ip;
  }
  int32_t RSSI() const {
    assert(link == WL_CONNECTED);
    ++signalReads;
    return signal;
  }
};

extern FakeWiFi WiFi;
