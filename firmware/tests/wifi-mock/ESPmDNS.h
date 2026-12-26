#pragma once

#include "WiFi.h"

struct FakeMDNS {
  enum class Failure { None, Init, Hostname };

  Failure failure = Failure::None;
  bool initialized = false;
  unsigned begins = 0;
  unsigned ends = 0;

  bool begin(const char* hostname) {
    assert(!initialized && WiFi.active && WiFi.STA.connected() && WiFi.STA.hasIP());
    assert(WiFi.status() == WL_CONNECTED && (WiFi.ip[0] || WiFi.ip[1] || WiFi.ip[2] || WiFi.ip[3]));
    assert(std::strcmp(hostname, "wavora") == 0);
    ++begins;
    initialized = failure != Failure::Init;
    return failure == Failure::None;
  }

  void end() {
    assert(WiFi.active);  // Discovery must be stopped before station shutdown.
    ++ends;
    initialized = false;
  }
};

extern FakeMDNS MDNS;
