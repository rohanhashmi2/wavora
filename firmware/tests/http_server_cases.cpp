#include "http_server_mock.h"
#include "HttpServer.h"
#include "WifiManager.h"

#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <iostream>
#include <mutex>
#include <thread>
#include <vector>

namespace mock {
uint32_t now;
std::string interfaceName = "st1";
}

MockWifi WiFi;

namespace {
using wavora::HttpServerState;
using wavora::WifiState;
using namespace std::chrono_literals;

std::mutex mutex;
std::condition_variable changed;
std::thread supervisor;
std::vector<uint8_t> target;
wavora::WifiStatus wifiStatus;
bool pending, idle, quit, occupied, blockStart, blockStop;
bool failTask, failStart, failRoute, failErrorRoute, failStop;
unsigned tasks, starts, stops;
httpd_uri_t route;
esp_err_t (*methodError)(httpd_req_t*, httpd_err_code_t);

struct EndTask {};

template <typename Predicate>
void waitFor(Predicate predicate) {
  std::unique_lock<std::mutex> lock(mutex);
  assert(changed.wait_for(lock, 2s, predicate));
}

void settled(HttpServerState expected) {
  waitFor([] { return idle; });
  assert(wavora::httpServerState() == expected);
}

void poll(WifiState state, uint8_t address = 0) {
  wifiStatus.state = state;
  wifiStatus.ip[0] = address ? 192 : 0;
  wifiStatus.ip[1] = address ? 168 : 0;
  wifiStatus.ip[3] = address;
  mock::now += 100;
  static const wavora::WifiManager wifi;
  wavora::pollHttpServer(wifi);
}

void finish() {
  if (!supervisor.joinable()) return;
  {
    std::lock_guard<std::mutex> lock(mutex);
    quit = true;
  }
  changed.notify_all();
  supervisor.join();
}

void expectReply(httpd_req_t& request, const char* status) {
  const auto result = request.method == HTTP_GET ? route.handler(&request)
      : methodError(&request, HTTPD_405_METHOD_NOT_ALLOWED);
  assert(result == ESP_FAIL);  // Connection must close even on success.
  assert(request.status == status);
  if (!request.status.empty()) {
    assert(request.connection == "close" && request.cache == "no-store");
    if (request.method == HTTP_HEAD) assert(request.body.empty());
  }
}

void assertLockedPage() {
  for (const char* host : {"wavora.local", "WAVORA.LOCAL:80"}) {
    httpd_req_t req;
    req.host = host;
    expectReply(req, "200 OK");
    assert(req.type == "text/html; charset=utf-8");
    assert(req.body.find("Authentication is not yet configured") != std::string::npos);
    assert(req.body.find("<form") == std::string::npos && req.policy.find("default-src 'none'") == 0);
  }
  for (const char* host : {static_cast<const char*>(nullptr), "", "untrusted.local", "192.168.0.1",
                          "wavora.local:8080", "wavora.local.", "wavora.local,untrusted.local"}) {
    httpd_req_t req;
    req.host = host;
    expectReply(req, "400 Bad Request");
  }
  for (const char* path : {"/?setup", "/probe", "/api/v1/state", "/api/v1/session", "/settings"}) {
    httpd_req_t req;
    req.uri = path;
    expectReply(req, "404 Not Found");
    assert(req.body == "Not found.\n");
  }
  for (auto method : {HTTP_POST, HTTP_HEAD, HTTP_OPTIONS}) {
    httpd_req_t req;
    req.method = method;
    expectReply(req, "405 Method Not Allowed");
    assert(req.allow == "GET");
  }
  httpd_req_t wrongMethodHost;
  wrongMethodHost.method = HTTP_POST;
  wrongMethodHost.host = "untrusted.local";
  expectReply(wrongMethodHost, "400 Bad Request");
  httpd_req_t body;
  body.content_len = 9;
  expectReply(body, "400 Bad Request");
  httpd_req_t transfer;
  transfer.transfer = "chunked";
  expectReply(transfer, "400 Bad Request");
}
}  // namespace

wavora::WifiStatus wavora::WifiManager::status() const { return wifiStatus; }

QueueHandle_t xQueueCreateStatic(size_t length, size_t itemSize, uint8_t*, StaticQueue_t* queue) {
  assert(length == 1 && itemSize > 0);
  target.resize(itemSize);
  return queue;
}

int xQueueOverwrite(QueueHandle_t, const void* value) {
  {
    std::lock_guard<std::mutex> lock(mutex);
    std::memcpy(target.data(), value, target.size());
    pending = true;
    idle = false;
  }
  changed.notify_all();
  return pdTRUE;
}

int xQueueReceive(QueueHandle_t, void* value, uint32_t timeout) {
  assert(timeout == portMAX_DELAY);
  std::unique_lock<std::mutex> lock(mutex);
  idle = !pending;
  changed.notify_all();
  changed.wait(lock, [] { return quit || pending; });
  if (quit) throw EndTask{};
  std::memcpy(value, target.data(), target.size());
  pending = false;
  return pdTRUE;
}

int xTaskCreatePinnedToCore(void (*entry)(void*), const char*, uint32_t stack, void* argument,
                            int priority, void*, int affinity) {
  assert(stack == 4096 && priority == 1 && affinity == 1);
  ++tasks;
  if (failTask) return 0;
  supervisor = std::thread([=] {
    try { entry(argument); } catch (const EndTask&) {}
  });
  return pdPASS;
}

bool httpd_uri_match_wildcard(const char*, const char*, size_t) { return true; }

esp_err_t httpd_start(httpd_handle_t* listener, const httpd_config_t* config) {
  std::unique_lock<std::mutex> lock(mutex);
  assert(!occupied && listener && *listener == nullptr);
  assert(config->if_name && std::strcmp(config->if_name->ifr_name, "st1") == 0);
  assert(config->server_port == 80 && config->core_id == 1 && config->stack_size == 4096);
  assert(config->max_open_sockets == 2 && config->backlog_conn == 2 && !config->lru_purge_enable);
  assert(config->max_uri_handlers == 1 && config->max_uri_len == 128 && config->max_req_hdr_len == 1024);
  assert(config->recv_wait_timeout == 2 && config->send_wait_timeout == 2);
  assert(config->uri_match_fn == httpd_uri_match_wildcard);
  ++starts;
  changed.notify_all();
  changed.wait(lock, [] { return !blockStart; });
  if (failStart) return ESP_FAIL;
  occupied = true;
  *listener = &route;
  return ESP_OK;
}

esp_err_t httpd_stop(httpd_handle_t listener) {
  std::unique_lock<std::mutex> lock(mutex);
  assert(occupied && listener == &route);
  ++stops;
  changed.notify_all();
  changed.wait(lock, [] { return !blockStop; });
  if (failStop) return ESP_FAIL;
  occupied = false;
  return ESP_OK;
}

esp_err_t httpd_register_uri_handler(httpd_handle_t listener, const httpd_uri_t* value) {
  assert(occupied && listener == &route && value->method == HTTP_GET && std::strcmp(value->uri, "/*") == 0);
  route = *value;
  return failRoute ? ESP_FAIL : ESP_OK;
}

esp_err_t httpd_register_err_handler(httpd_handle_t listener, httpd_err_code_t code,
                                    esp_err_t (*value)(httpd_req_t*, httpd_err_code_t)) {
  assert(occupied && listener == &route && code == HTTPD_405_METHOD_NOT_ALLOWED);
  methodError = value;
  return failErrorRoute ? ESP_FAIL : ESP_OK;
}

esp_err_t httpd_req_get_hdr_value_str_ptr(httpd_req_t* req, const char* name, const char** value, size_t* size) {
  *value = std::strcmp(name, "Host") == 0 ? req->host : req->transfer;
  if (!*value) return ESP_ERR_NOT_FOUND;
  *size = std::strlen(*value);
  return ESP_OK;
}

esp_err_t httpd_resp_set_status(httpd_req_t* req, const char* value) { req->status = value; return ESP_OK; }
esp_err_t httpd_resp_set_type(httpd_req_t* req, const char* value) { req->type = value; return ESP_OK; }
esp_err_t httpd_resp_sendstr(httpd_req_t* req, const char* value) { req->body = value; return ESP_OK; }
esp_err_t httpd_resp_set_hdr(httpd_req_t* req, const char* name, const char* value) {
  const std::string header(name);
  if (header == "Allow") req->allow = value;
  if (header == "Connection") req->connection = value;
  if (header == "Cache-Control") req->cache = value;
  if (header == "Content-Security-Policy") req->policy = value;
  return ESP_OK;
}

int main(int argc, char** argv) {
  assert(argc == 2);
  const std::string scenario(argv[1]);
  poll(WifiState::Disabled);
  poll(WifiState::Connecting, 4);
  poll(WifiState::Connected);
  mock::interfaceName.clear();
  poll(WifiState::Connected, 4);
  assert(tasks == 0 && starts == 0 && wavora::httpServerState() == HttpServerState::WaitingForStation);
  mock::interfaceName = "st1";

  if (scenario == "disabled") {
    poll(WifiState::Connected, 4);  // Even an asserted address cannot start an unconfigured build.
    assert(tasks == 0 && starts == 0);
  } else if (scenario == "task-failure") {
    failTask = true;
    poll(WifiState::Connected, 4);
    poll(WifiState::Disconnected);
    poll(WifiState::Connected, 5);
    assert(tasks == 1 && starts == 0 && wavora::httpServerState() == HttpServerState::TaskFailed);
  } else if (scenario == "lifecycle") {
    poll(WifiState::Connected, 4);
    settled(HttpServerState::Locked);
    for (int i = 0; i < 10; ++i) poll(WifiState::Connected, 4);
    assert(starts == 1 && stops == 0);
    assertLockedPage();
    poll(WifiState::Connected, 5);
    settled(HttpServerState::Locked);
    assert(starts == 2 && stops == 1);
    poll(WifiState::Disconnected);
    settled(HttpServerState::WaitingForStation);
    assert(stops == 2 && !occupied);
    poll(WifiState::Connected, 5);
    settled(HttpServerState::Locked);
    assert(starts == 3 && stops == 2 && tasks == 1);
    mock::interfaceName.clear();
    poll(WifiState::Connected, 6);
    settled(HttpServerState::WaitingForStation);
    assert(starts == 3 && stops == 3);
    mock::interfaceName = "st1";
    poll(WifiState::Connected, 6);
    settled(HttpServerState::Locked);
    assert(starts == 4 && stops == 3);
  } else if (scenario == "startup-race") {
    blockStart = true;
    poll(WifiState::Connected, 4);
    waitFor([] { return starts == 1; });
    poll(WifiState::Disconnected);
    poll(WifiState::Connected, 4);  // Same address, but the latest generation wins.
    assert(wavora::httpServerState() == HttpServerState::Starting);
    {
      std::lock_guard<std::mutex> lock(mutex);
      blockStart = false;
    }
    changed.notify_all();
    settled(HttpServerState::Locked);
    assert(starts == 2 && stops == 1);
  } else if (scenario == "teardown-race") {
    blockStop = true;
    poll(WifiState::Connected, 4);
    settled(HttpServerState::Locked);
    poll(WifiState::Disconnected);
    waitFor([] { return stops == 1; });
    httpd_req_t stale;
    expectReply(stale, "");
    poll(WifiState::Connected, 5);
    poll(WifiState::Connected, 6);
    assert(starts == 1);  // Cannot bind a second listener while stop is outstanding.
    {
      std::lock_guard<std::mutex> lock(mutex);
      blockStop = false;
    }
    changed.notify_all();
    settled(HttpServerState::Locked);
    assert(starts == 2 && stops == 1);
  } else if (scenario == "stop-failure" || scenario == "registration-cleanup-failure") {
    failStop = true;
    failRoute = scenario == "registration-cleanup-failure";
    poll(WifiState::Connected, 4);
    if (!failRoute) {
      settled(HttpServerState::Locked);
      poll(WifiState::Disconnected);
    }
    settled(HttpServerState::StopFailed);
    poll(WifiState::Connected, 5);
    settled(HttpServerState::StopFailed);
    assert(starts == 1 && stops == 1 && occupied);
    httpd_req_t stale;
    expectReply(stale, "");
  } else {
    failStart = scenario == "start-failure";
    failRoute = scenario == "route-failure";
    failErrorRoute = scenario == "error-route-failure";
    assert(failStart || failRoute || failErrorRoute);
    poll(WifiState::Connected, 4);
    settled(HttpServerState::StartFailed);
    for (int i = 0; i < 3; ++i) poll(WifiState::Connected, 4);
    assert(starts == 1 && stops == (failStart ? 0u : 1u) && !occupied);
    failStart = failRoute = failErrorRoute = false;
    poll(WifiState::Disconnected);
    settled(HttpServerState::WaitingForStation);
    poll(WifiState::Connected, 4);
    settled(HttpServerState::Locked);
    assert(starts == 2);
  }
  finish();
  std::cout << "PASS http-" << scenario << '\n';
}
