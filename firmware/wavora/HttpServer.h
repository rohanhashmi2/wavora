#pragma once

#include <stdint.h>

namespace wavora {

class WifiManager;
class LightingWorker;

enum class HttpServerState : uint8_t {
  WaitingForStation, Starting, Serving, StartFailed, StopFailed, TaskFailed
};

// The Arduino loop only publishes station changes; the supervisor owns the
// listener and the SDK server task handles requests. Nothing here owns RF.
void pollHttpServer(const WifiManager& wifi, LightingWorker& worker);
HttpServerState httpServerState();

}  // namespace wavora
