#include "HttpServer.h"

#if defined(ARDUINO_ARCH_ESP32) && __has_include("arduino_secrets.h")
#include "arduino_secrets.h"
#endif

#if defined(ARDUINO_ARCH_ESP32) && defined(SECRET_SSID) && defined(SECRET_PASS)
#include <Arduino.h>
#include <WiFi.h>
#include <atomic>
#include <cstring>
#include <esp_http_server.h>
#include <freertos/queue.h>
#include <net/if.h>
#include <strings.h>

#include "WifiManager.h"

namespace wavora {
namespace {

constexpr uint32_t kPollMs = 100;
constexpr uint32_t kSupervisorStackBytes = 4096;
constexpr uint32_t kServerStackBytes = 4096;
constexpr bool kNetworkConfigured = (SECRET_SSID)[0] != '\0' && (SECRET_PASS)[0] != '\0';

struct StationTarget {
  uint32_t generation;
  bool available;
  struct ifreq binding;
};

QueueHandle_t mailbox;
StaticQueue_t mailboxQueue;
alignas(StationTarget) uint8_t mailboxStorage[sizeof(StationTarget)];
std::atomic<uint32_t> desiredGeneration{0};
std::atomic<uint32_t> servingGeneration{0};
std::atomic<HttpServerState> state{HttpServerState::WaitingForStation};

bool allowedHost(httpd_req_t* request) {
  const char* host = nullptr;
  size_t size = 0;
  if (httpd_req_get_hdr_value_str_ptr(request, "Host", &host, &size) != ESP_OK) return false;
  constexpr char kHost[] = "wavora.local";
  constexpr char kHostWithPort[] = "wavora.local:80";
  return (size == sizeof(kHost) - 1 && strncasecmp(host, kHost, size) == 0) ||
         (size == sizeof(kHostWithPort) - 1 && strncasecmp(host, kHostWithPort, size) == 0);
}

esp_err_t respond(httpd_req_t* request, const char* status, const char* type, const char* body) {
  httpd_resp_set_status(request, status);
  httpd_resp_set_type(request, type);
  httpd_resp_set_hdr(request, "Connection", "close");
  httpd_resp_set_hdr(request, "Cache-Control", "no-store");
  httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
  httpd_resp_sendstr(request, request->method == HTTP_HEAD ? "" : body);
  return ESP_FAIL;  // Close after sending; never drain or reuse an unexpected request body.
}

esp_err_t handleRequest(httpd_req_t* request) {
  const auto current = servingGeneration.load();
  if (current == 0 || current != desiredGeneration.load()) return ESP_FAIL;

  constexpr char kPlain[] = "text/plain; charset=utf-8";
  if (!allowedHost(request)) return respond(request, "400 Bad Request", kPlain, "Invalid Host.\n");

  const char* transfer = nullptr;
  size_t transferSize = 0;
  if (request->content_len != 0 ||
      httpd_req_get_hdr_value_str_ptr(request, "Transfer-Encoding", &transfer, &transferSize) != ESP_ERR_NOT_FOUND) {
    return respond(request, "400 Bad Request", kPlain, "Request bodies are not supported.\n");
  }
  if (std::strcmp(request->uri, "/") != 0) {
    return respond(request, "404 Not Found", kPlain, "Not found.\n");
  }
  if (request->method != HTTP_GET) {
    httpd_resp_set_hdr(request, "Allow", "GET");
    return respond(request, "405 Method Not Allowed", kPlain, "Use GET.\n");
  }
  httpd_resp_set_hdr(request, "Content-Security-Policy", "default-src 'none'; frame-ancestors 'none'");
  return respond(request, "200 OK", "text/html; charset=utf-8",
                 "<!doctype html><html lang=\"en\"><meta charset=\"utf-8\">"
                 "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
                 "<title>Wavora - Setup locked</title><h1>Wavora setup is locked</h1>"
                 "<p>Authentication is not yet configured. Lighting control is not available over HTTP.</p></html>\n");
}

esp_err_t rejectMethod(httpd_req_t* request, httpd_err_code_t) {
  return handleRequest(request);
}

esp_err_t startListener(httpd_handle_t* listener, struct ifreq& binding) {
  httpd_config_t config = HTTPD_DEFAULT_CONFIG();
  config.if_name = &binding;  // Needed only for the duration of httpd_start().
  config.core_id = xPortGetCoreID();
  config.stack_size = kServerStackBytes;
  config.server_port = 80;
  config.max_open_sockets = 2;
  config.backlog_conn = 2;
  config.max_uri_handlers = 1;
  config.max_uri_len = 128;
  config.max_req_hdr_len = 1024;
  config.max_resp_headers = 6;
  config.recv_wait_timeout = 2;
  config.send_wait_timeout = 2;
  config.lru_purge_enable = false;
  config.uri_match_fn = httpd_uri_match_wildcard;
  return httpd_start(listener, &config);
}

bool stopListener(httpd_handle_t& listener) {
  servingGeneration.store(0);
  if (listener && httpd_stop(listener) != ESP_OK) {
    state.store(HttpServerState::StopFailed);
    return false;
  }
  listener = nullptr;
  return true;
}

void supervise(void*) {
  httpd_handle_t listener = nullptr;
  StationTarget target{};
  for (;;) {
    if (xQueueReceive(mailbox, &target, portMAX_DELAY) != pdTRUE) continue;
    if (state.load() == HttpServerState::StopFailed || !stopListener(listener)) continue;
    if (!target.available || target.generation != desiredGeneration.load()) {
      state.store(HttpServerState::WaitingForStation);
      continue;
    }

    state.store(HttpServerState::Starting);
    if (startListener(&listener, target.binding) != ESP_OK) {
      // The SDK cleans up an unsuccessful start; a new station epoch may retry.
      listener = nullptr;
      state.store(HttpServerState::StartFailed);
      continue;
    }
    httpd_uri_t route{};
    route.uri = "/*";
    route.method = HTTP_GET;
    route.handler = handleRequest;
    if (httpd_register_uri_handler(listener, &route) != ESP_OK ||
        httpd_register_err_handler(listener, HTTPD_405_METHOD_NOT_ALLOWED, rejectMethod) != ESP_OK) {
      if (stopListener(listener)) state.store(HttpServerState::StartFailed);
      continue;
    }
    if (target.generation == desiredGeneration.load()) {
      servingGeneration.store(target.generation);
      state.store(HttpServerState::Locked);
    } else if (stopListener(listener)) {
      state.store(HttpServerState::WaitingForStation);
    }
  }
}

}  // namespace

void pollHttpServer(const WifiManager& wifi) {
  if (!kNetworkConfigured) return;
  static uint32_t lastPoll = 0;
  static uint32_t publishedAddress = 0;
  const uint32_t now = millis();
  if (now - lastPoll < kPollMs) return;
  lastPoll = now;
  const auto current = state.load();
  if (current == HttpServerState::TaskFailed || current == HttpServerState::StopFailed) return;

  const auto status = wifi.status();
  const auto& ip = status.ip;
  uint32_t address = status.state == WifiState::Connected
      ? (uint32_t{ip[0]} << 24) | (uint32_t{ip[1]} << 16) | (uint32_t{ip[2]} << 8) | ip[3] : 0;
  if (address == publishedAddress) return;
  StationTarget target{};
  if (address != 0) {
    const auto name = WiFi.STA.impl_name();
    if (name.length() == 0 || name.length() >= sizeof(target.binding.ifr_name)) {
      // Never bind on all interfaces. Invalidate an old listener if necessary.
      address = 0;
      if (publishedAddress == 0) return;
    } else {
      std::memcpy(target.binding.ifr_name, name.c_str(), name.length());
      target.available = true;
    }
  }
  if (!mailbox) {
    mailbox = xQueueCreateStatic(1, sizeof(StationTarget), mailboxStorage, &mailboxQueue);
    if (!mailbox ||
        xTaskCreatePinnedToCore(supervise, "wavora-http", kSupervisorStackBytes, nullptr, 1, nullptr,
                                xPortGetCoreID()) != pdPASS) {
      state.store(HttpServerState::TaskFailed);
      return;
    }
  }
  target.generation = desiredGeneration.load() + 1;
  if (target.generation == 0) ++target.generation;
  publishedAddress = address;
  desiredGeneration.store(target.generation);
  xQueueOverwrite(mailbox, &target);
}

HttpServerState httpServerState() { return state.load(); }

}  // namespace wavora
#else
namespace wavora {
void pollHttpServer(const WifiManager&) {}
HttpServerState httpServerState() { return HttpServerState::WaitingForStation; }
}  // namespace wavora
#endif
