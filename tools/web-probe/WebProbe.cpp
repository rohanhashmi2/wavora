#include "WebProbe.h"
#include "ProbeConfig.h"

#include <Arduino.h>
#include <esp_heap_caps.h>

#if WAVORA_WEB_PROBE
#include <WiFi.h>
#include <atomic>
#include <cstring>
#include <esp_http_server.h>
#include <freertos/queue.h>
#include <net/if.h>
#if WAVORA_WEB_PROBE == 2
#include <esp_https_server.h>
#include "ProbeIdentity.h"
#else
#include <unistd.h>
#endif
#endif

namespace {

constexpr uint32_t kPollMs = 100;
constexpr uint32_t kSampleMs = 2000;

struct HeapSample {
  unsigned free;
  unsigned minimum;
  unsigned largestInternal;
};

HeapSample heapSample() {
  return {static_cast<unsigned>(esp_get_free_heap_size()),
          static_cast<unsigned>(esp_get_minimum_free_heap_size()),
          static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT))};
}

#if WAVORA_WEB_PROBE
constexpr unsigned kStreamChunks = 8;
constexpr unsigned kStreamChunkBytes = 512;
constexpr uint32_t kStreamBudgetMs = 2500;
constexpr uint32_t kSupervisorStackBytes = 4096;
constexpr unsigned kEventCapacity = 12;

struct NetworkTarget {
  uint32_t address;
  uint32_t generation;
  struct ifreq interfaceName;
};

struct ProbeEvent {
  const char* label; // Always points to a string literal.
  int result;
  unsigned timeMs;
  HeapSample heap;
  unsigned serverStack; // Zero if not sampled in the server task.
};

static QueueHandle_t targets;
static QueueHandle_t events;
static StaticQueue_t targetQueue;
static StaticQueue_t eventQueue;
alignas(4) static uint8_t targetStorage[sizeof(NetworkTarget)];
alignas(4) static uint8_t eventStorage[sizeof(ProbeEvent) * kEventCapacity];
static std::atomic<uint32_t> desiredGeneration{0};
static std::atomic<uint32_t> servingGeneration{0};
static std::atomic<unsigned> dropped{0};

void record(const char* label, int result = 0, bool onServerTask = false) {
  const ProbeEvent event{label, result, static_cast<unsigned>(millis()), heapSample(),
                        onServerTask ? static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)) : 0u};
  if (xQueueSend(events, &event, 0) != pdTRUE) dropped.fetch_add(1, std::memory_order_relaxed);
}

bool serving() {
  const auto current = servingGeneration.load();
  return current != 0 && current == desiredGeneration.load();
}

esp_err_t probeResponse(httpd_req_t* request) {
  if (!serving()) return ESP_FAIL; // Close a stale socket after an observed link change.
  if (request->content_len != 0 || httpd_req_get_hdr_value_len(request, "Transfer-Encoding") != 0) {
    httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "GET only; no request body");
    return ESP_FAIL;
  }
  httpd_resp_set_hdr(request, "Cache-Control", "no-store");
  if (request->user_ctx == nullptr) {
    httpd_resp_set_type(request, "application/json");
    return httpd_resp_sendstr(request, "{\"probe\":\"synthetic\",\"value\":42}\n");
  }

  httpd_resp_set_type(request, "text/plain");
  char chunk[kStreamChunkBytes];
  std::memset(chunk, '.', sizeof(chunk));
  chunk[sizeof(chunk) - 1] = '\n';
  const uint32_t start = millis();
  for (unsigned i = 0; i < kStreamChunks; ++i) {
    if (!serving() || static_cast<uint32_t>(millis() - start) >= kStreamBudgetMs) return ESP_FAIL;
    if (httpd_resp_send_chunk(request, chunk, sizeof(chunk)) != ESP_OK) return ESP_FAIL;
  }
  return httpd_resp_send_chunk(request, nullptr, 0);
}

#if WAVORA_WEB_PROBE == 2
void tlsEvent(esp_https_server_user_cb_arg_t* event) {
  switch (event->user_cb_state) {
    case HTTPD_SSL_USER_CB_SESS_CREATE: record("tls-handshake-complete", 0, true); break;
    case HTTPD_SSL_USER_CB_SESS_ERROR: record("tls-handshake-error", 0, true); break;
    case HTTPD_SSL_USER_CB_SESS_CLOSE: record("tls-session-close", 0, true); break;
  }
}
#else
esp_err_t httpOpen(httpd_handle_t, int) {
  record("http-session-open", 0, true);
  return ESP_OK;
}

void httpClose(httpd_handle_t, int socket) {
  close(socket); // The SDK expects custom close hooks to close the socket.
  record("http-session-close", 0, true);
}
#endif

void configure(httpd_config_t& config, struct ifreq& binding) {
  config.if_name = &binding;
  config.core_id = xPortGetCoreID();
  config.max_open_sockets = 2;
  config.backlog_conn = 2;
  config.max_uri_handlers = 2;
  config.max_uri_len = 128;
  config.max_req_hdr_len = 1024;
  config.recv_wait_timeout = 2;
  config.send_wait_timeout = 2;
  config.lru_purge_enable = false;
}

esp_err_t startServer(httpd_handle_t& server, struct ifreq& binding) {
#if WAVORA_WEB_PROBE == 2
  httpd_ssl_config_t config = HTTPD_SSL_CONFIG_DEFAULT();
  configure(config.httpd, binding);
  config.port_secure = 8443;
  config.servercert = reinterpret_cast<const uint8_t*>(kProbeCertificate);
  config.servercert_len = sizeof(kProbeCertificate);
  config.prvtkey_pem = reinterpret_cast<const uint8_t*>(kProbePrivateKey);
  config.prvtkey_len = sizeof(kProbePrivateKey);
  config.tls_handshake_timeout_ms = 2500;
  config.user_cb = tlsEvent;
  return httpd_ssl_start(&server, &config);
#else
  httpd_config_t config = HTTPD_DEFAULT_CONFIG();
  configure(config, binding);
  config.server_port = 8080;
  config.open_fn = httpOpen;
  config.close_fn = httpClose;
  return httpd_start(&server, &config);
#endif
}

esp_err_t stopServer(httpd_handle_t server) {
#if WAVORA_WEB_PROBE == 2
  return httpd_ssl_stop(server);
#else
  return httpd_stop(server);
#endif
}

void supervise(void*) {
  httpd_handle_t server = nullptr;
  bool stopFailed = false;
  NetworkTarget target{};
  static char streamTag;
  for (;;) {
    if (xQueueReceive(targets, &target, portMAX_DELAY) != pdTRUE || stopFailed) continue;
    servingGeneration.store(0);
    if (server) {
      const auto result = stopServer(server);
      record("server-stop", result);
      if (result != ESP_OK) {
        stopFailed = true; // Never launch a second listener after failed cleanup.
        continue;
      }
      server = nullptr;
    }
    if (target.address == 0 || desiredGeneration.load() != target.generation) continue;
    record("server-before-start");
    auto result = startServer(server, target.interfaceName);
    const bool started = result == ESP_OK;
    if (started) {
      httpd_uri_t status{};
      status.uri = "/probe";
      status.method = HTTP_GET;
      status.handler = probeResponse;
      httpd_uri_t stream = status;
      stream.uri = "/probe/stream";
      stream.user_ctx = &streamTag;
      result = httpd_register_uri_handler(server, &status);
      if (result == ESP_OK) result = httpd_register_uri_handler(server, &stream);
    }
    record("server-after-start", result);
    if (result == ESP_OK) {
      servingGeneration.store(target.generation);
    } else if (started) {
      result = stopServer(server);
      record("server-cleanup", result);
      if (result != ESP_OK) stopFailed = true;
      else server = nullptr;
    } else {
      server = nullptr; // The SDK start call cleans up on failure.
    }
  }
}

void updateTarget(const wavora::WifiStatus& status) {
  static bool attempted = false;
  static uint32_t publishedAddress = 0;
  static uint32_t generation = 0;
  const auto& ip = status.ip;
  const uint32_t address = (uint32_t{ip[0]} << 24) | (uint32_t{ip[1]} << 16) | (uint32_t{ip[2]} << 8) | ip[3];
  if (address != 0 && !attempted) {
    attempted = true;
    targets = xQueueCreateStatic(1, sizeof(NetworkTarget), targetStorage, &targetQueue);
    events = xQueueCreateStatic(kEventCapacity, sizeof(ProbeEvent), eventStorage, &eventQueue);
    if (xTaskCreatePinnedToCore(supervise, "web-probe", kSupervisorStackBytes, nullptr, 1, nullptr,
                                xPortGetCoreID()) != pdPASS) {
      Serial.println("Probe supervisor creation failed; no server started.");
      targets = nullptr;
    }
  }
  if (!targets || address == publishedAddress) return;
  NetworkTarget target{};
  if (address != 0) {
    const auto name = WiFi.STA.impl_name();
    if (name.length() != 0 && name.length() < sizeof(target.interfaceName.ifr_name)) {
      std::memcpy(target.interfaceName.ifr_name, name.c_str(), name.length());
      target.address = address;
    } else if (publishedAddress == 0) {
      return; // Do not fall back to a listener on all interfaces.
    }
  }
  if (++generation == 0) ++generation;
  target.generation = generation;
  publishedAddress = target.address;
  desiredGeneration.store(generation);
  xQueueOverwrite(targets, &target);
}
#endif

} // namespace

void webProbePoll(wavora::WifiManager& wifi, wavora::LightingWorker& worker) {
  static bool announced = false;
  static uint32_t lastPoll = 0;
  static uint32_t lastSample = 0;
  const uint32_t now = millis();
  if (!announced) {
    Serial.printf("Isolated web probe mode=%d RF-stub=%d.\n", WAVORA_WEB_PROBE, WAVORA_RF_STUB);
    announced = true;
  }
  if (now - lastPoll < kPollMs) return;
  lastPoll = now;
  const auto wifiStatus = wifi.status();
#if WAVORA_WEB_PROBE
  updateTarget(wifiStatus);
#endif
  if (now - lastSample < kSampleMs) return;
  lastSample = now;
  const auto memory = heapSample();
  const auto rf = worker.status().stackHeadroom;
  Serial.printf("Probe sample ms=%u wifi=%u free=%u min=%u largest-internal=%u RF-stack-unused=%u\n",
                static_cast<unsigned>(now), wifiStatus.state == wavora::WifiState::Connected ? 1u : 0u,
                memory.free, memory.minimum, memory.largestInternal, static_cast<unsigned>(rf));
#if WAVORA_WEB_PROBE
  ProbeEvent event;
  for (unsigned i = 0; events && i < 4 && xQueueReceive(events, &event, 0) == pdTRUE; ++i) {
    Serial.printf("Probe %s ms=%u result=%d free=%u min=%u largest-internal=%u server-stack-unused=%u\n",
                  event.label, event.timeMs, event.result, event.heap.free, event.heap.minimum,
                  event.heap.largestInternal, event.serverStack);
  }
  const auto lost = dropped.exchange(0, std::memory_order_relaxed);
  if (lost != 0) Serial.printf("Probe events dropped=%u\n", lost);
#endif
}
