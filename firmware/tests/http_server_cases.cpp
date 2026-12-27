#include "http_server_mock.h"
#include "AdminAccess.h"
#include "HttpServer.h"
#include "WifiManager.h"

#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <iostream>
#include <mutex>
#include <netinet/in.h>
#include <sys/socket.h>
#include <thread>
#include <vector>

namespace mock {
uint64_t now;
std::string interfaceName = "st1";
}

MockWifi WiFi;

namespace {
using wavora::HttpServerState;
using wavora::WifiState;
using namespace std::chrono_literals;
constexpr auto kServing = HttpServerState::Serving;

std::mutex mutex;
std::condition_variable changed;
std::thread supervisor;
std::vector<uint8_t> target;
wavora::WifiStatus wifiStatus;
bool pending, idle, quit, occupied, blockStart, blockStop;
bool failTask, failStart, failRoute, failErrorRoute, failStop;
unsigned tasks, starts, stops;
httpd_uri_t route, postRoute, deleteRoute;
esp_err_t (*methodError)(httpd_req_t*, httpd_err_code_t);
bool provisioned, credentialBusy, storageFailure, randomFailure, repeatedRandom, rotateOnSend;
uint64_t credentialGeneration = 1;
uint32_t activePeer;
uint8_t randomSequence;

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
  const bool session = std::strcmp(request.uri, "/api/v1/session") == 0;
  const auto result = request.method == HTTP_GET ? route.handler(&request) :
      session && request.method == HTTP_POST ? postRoute.handler(&request) :
      session && request.method == HTTP_DELETE ? deleteRoute.handler(&request) :
      methodError(&request, HTTPD_405_METHOD_NOT_ALLOWED);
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
    assert(req.body.find("<h1>Wavora</h1>") != std::string::npos);
    assert(req.body.find("This HTTP connection is not encrypted.") != std::string::npos);
    assert(req.body.find("<form") == std::string::npos && req.policy.find("default-src 'none'") == 0);
  }
  for (const char* host : {static_cast<const char*>(nullptr), "", "untrusted.local", "192.168.0.1",
                          "wavora.local:8080", "wavora.local.", "wavora.local,untrusted.local"}) {
    httpd_req_t req;
    req.host = host;
    expectReply(req, "400 Bad Request");
  }
  for (const char* path : {"/?setup", "/probe", "/api/v1/state", "/settings"}) {
    httpd_req_t req;
    req.uri = path;
    expectReply(req, "404 Not Found");
    assert(req.body == "{\"error\":{\"code\":\"not_found\"}}\n");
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

std::string logIn(uint32_t peer, const char* expected = "200 OK", char key = 'a',
                  const char* origin = "http://wavora.local", bool failSend = false) {
  httpd_req_t req;
  req.method = HTTP_POST;
  req.uri = "/api/v1/session";
  req.input = "{\"username\":\"admin\",\"password\":\"" + std::string(64, key) + "\"}";
  const auto length = std::to_string(req.input.size());
  req.content_len = req.input.size();
  req.length = length.c_str();
  req.media = "application/json";
  req.origin = origin;
  req.peer = peer;
  req.failSend = failSend;
  expectReply(req, expected);
  if (req.setCookie.empty()) return {};
  const std::string attributes = "; Path=/; HttpOnly; SameSite=Strict; Max-Age=2592000";
  assert(req.setCookie.compare(req.setCookie.find(';'), std::string::npos, attributes) == 0);
  assert(req.setCookie.find("Secure") == std::string::npos && req.setCookie.find("Domain") == std::string::npos);
  return req.setCookie.substr(0, req.setCookie.find(';'));
}

std::string sessionGet(const std::string& cookie, const char* expected, bool health = false) {
  httpd_req_t req;
  req.uri = health ? "/api/v1/health" : "/api/v1/session";
  if (!cookie.empty()) req.cookie = cookie.c_str();
  expectReply(req, expected);
  assert(req.setCookie.empty());  // Read activity does not extend the browser's absolute cookie lifetime.
  if (std::strcmp(expected, "200 OK") != 0) return {};
  if (health) {
    assert(req.body == "{\"status\":\"ok\",\"lightingControl\":\"serial-only\"}\n");
    return {};
  }
  const auto from = req.body.find("\"csrfToken\":\"");
  assert(from != std::string::npos);
  return req.body.substr(from + sizeof("\"csrfToken\":\"") - 1, 64);
}

void logout(const std::string& cookie, const char* csrf, const char* expected,
            const char* origin = "http://wavora.local") {
  httpd_req_t req;
  req.uri = "/api/v1/session";
  req.method = HTTP_DELETE;
  req.cookie = cookie.c_str();
  req.origin = origin;
  req.csrf = csrf;
  expectReply(req, expected);
  if (std::strcmp(expected, "200 OK") == 0) assert(req.setCookie.find("Max-Age=0") != std::string::npos);
}

void assertAuthFooter(const std::string& body) {
  const auto button = body.find("</button>");
  const auto error = body.find("id=\"error\" class=\"feedback\" role=\"alert\"");
  const auto footer = body.find("<footer class=\"notice\">Trusted LAN only. This HTTP connection is not encrypted.</footer>");
  assert(footer != std::string::npos && button < error && error < footer);
}

void assertAuth(const std::string& scenario) {
  provisioned = true;
  if (scenario == "auth") {
    sessionGet("", "401 Unauthorized");
    sessionGet("", "401 Unauthorized", true);
    httpd_req_t page;
    expectReply(page, "200 OK");
    assert(page.body.find("autocomplete=\"current-password\"") != std::string::npos);
    assert(page.body.find("<h1>Wavora</h1>") != std::string::npos);
    assert(page.body.find("Sign in to your lighting hub") != std::string::npos);
    assert(page.body.find("<label for=\"password\">Password</label>") != std::string::npos);
    assert(page.body.find("autocomplete=\"username\"") != std::string::npos);
    assert(page.body.find("class=\"spinner\" aria-hidden=\"true\"") != std::string::npos);
    assert(page.body.find("prefers-reduced-motion:reduce") != std::string::npos);
    assert(page.body.find("role=\"status\"") != std::string::npos && page.body.find("role=\"alert\"") != std::string::npos);
    assertAuthFooter(page.body);
    assert(logIn(1, "403 Forbidden", 'a', "http://wavora.local:80").empty());
    assert(logIn(1, "403 Forbidden", 'a', nullptr).empty());
    assert(logIn(1, "401 Unauthorized", 'b').empty());
    const auto a = logIn(1);
    const auto b = logIn(2);
    assert(!a.empty() && !b.empty() && a != b);
    const auto csrfA = sessionGet(a, "200 OK"), csrfB = sessionGet(b, "200 OK");
    assert(csrfA.size() == 64 && csrfB.size() == 64 && csrfA != csrfB);
    sessionGet(a + "; " + a, "401 Unauthorized");
    sessionGet(a, "200 OK", true);
    httpd_req_t signedIn;
    signedIn.cookie = a.c_str();
    expectReply(signedIn, "200 OK");
    assert(signedIn.body.find("Signed in to Wavora") != std::string::npos);
    assert(signedIn.body.find("<h1>Wavora</h1>") != std::string::npos);
    assert(signedIn.body.find("class=\"spinner\" aria-hidden=\"true\"") != std::string::npos);
    assertAuthFooter(signedIn.body);
    logout(a, csrfA.c_str(), "403 Forbidden", "http://other.local");
    logout(a, nullptr, "403 Forbidden");
    logout(a, csrfB.c_str(), "403 Forbidden");
    logout(a, csrfA.c_str(), "200 OK");
    sessionGet(a, "401 Unauthorized");
    logout(a, csrfA.c_str(), "401 Unauthorized");
    sessionGet(b, "200 OK");
  } else if (scenario == "expiry") {
    constexpr uint64_t dayMs = UINT64_C(24) * 60 * 60 * 1000;
    constexpr uint64_t idleMs = 7 * dayMs;
    // Cross the 32-bit millis rollover while the monotonic session clock keeps increasing.
    mock::now = UINT32_MAX - 1000;
    const auto a = logIn(1);
    mock::now += idleMs - 1;
    sessionGet(a, "200 OK");
    mock::now += idleMs;
    sessionGet(a, "401 Unauthorized");
    const auto b = logIn(1);
    for (unsigned i = 0; i < 5; ++i) {
      mock::now += 6 * dayMs - (i == 4 ? 1 : 0);
      sessionGet(b, "200 OK");
    }
    ++mock::now;
    sessionGet(b, "401 Unauthorized");
    assert(!logIn(1).empty());
  } else if (scenario == "capacity") {
    std::string cookie[4];
    for (unsigned i = 0; i < 4; ++i) cookie[i] = logIn(i + 1);
    assert(logIn(5, "409 Conflict").empty());
    for (unsigned i = 0; i < 4; ++i) {
      sessionGet(cookie[i], "200 OK");
      for (unsigned j = 0; j < i; ++j) assert(cookie[i] != cookie[j]);
    }
    logout(cookie[0], sessionGet(cookie[0], "200 OK").c_str(), "200 OK");
    assert(!logIn(5).empty());
  } else if (scenario == "limits") {
    for (int i = 0; i < 4; ++i) assert(logIn(1, "401 Unauthorized", 'b').empty());
    assert(logIn(1, "429 Too Many Requests").empty());
    for (int i = 0; i < 4; ++i) {
      assert(logIn(2, "401 Unauthorized", 'b').empty());
      assert(logIn(3, "401 Unauthorized", 'b').empty());
    }
    assert(logIn(4, "429 Too Many Requests").empty());
    mock::now += 60000;
    assert(!logIn(1).empty());
  } else if (scenario == "malformed") {
    unsigned peer = 10;
    for (const char* body : {"{}", "{\"username\":\"admin\",\"username\":\"admin\"}",
                            "{\"username\":\"admin\",\"password\":[]}",
                            "{\"username\":\"admin\",\"password\":\"b\"}{}",
                            "{\"username\":\"admin\",\"password\":\"b\",\"extra\":true}",
                            "{\"username\":\"adm\\u0069n\",\"password\":\"b\"}"}) {
      httpd_req_t req;
      req.uri = "/api/v1/session";
      req.method = HTTP_POST;
      req.origin = "http://wavora.local";
      req.media = "application/json";
      req.input = body;
      req.content_len = req.input.size();
      const auto length = std::to_string(req.content_len);
      req.length = length.c_str();
      req.peer = peer++;
      expectReply(req, "400 Bad Request");
      assert(req.setCookie.empty());
    }
    for (int test = 0; test < 7; ++test) {
      httpd_req_t req;
      req.uri = "/api/v1/session";
      req.method = HTTP_POST;
      req.origin = "http://wavora.local";
      req.media = test == 0 ? "application/x-www-form-urlencoded" : "application/json";
      req.length = test == 1 ? "130" : test == 2 ? "5, 5" : test == 3 ? nullptr : "5";
      req.content_len = test == 1 ? 130 : 5;
      req.transfer = test == 4 ? "chunked" : nullptr;
      req.expect = test == 5 ? "100-continue" : nullptr;
      req.encoding = test == 6 ? "gzip" : nullptr;
      expectReply(req, (test == 0 || test == 6) ? "415 Unsupported Media Type" :
                       test == 1 ? "413 Payload Too Large" : "400 Bad Request");
    }
  } else if (scenario == "credential-races") {
    const auto a = logIn(1);
    credentialBusy = true;
    sessionGet(a, "401 Unauthorized");
    assert(logIn(2, "503 Service Unavailable").empty());
    credentialBusy = false;
    rotateOnSend = true;  // A USB commit immediately after releasing the credential lease.
    const auto stale = logIn(2);
    assert(!stale.empty());
    sessionGet(a, "401 Unauthorized");
    sessionGet(stale, "401 Unauthorized");
    const auto b = logIn(3);
    storageFailure = true;
    sessionGet(b, "401 Unauthorized");
    assert(logIn(4, "503 Service Unavailable").empty());
    storageFailure = false;
    sessionGet(b, "401 Unauthorized");
    repeatedRandom = true;
    assert(logIn(5, "503 Service Unavailable").empty());
    repeatedRandom = false;
    randomFailure = true;
    assert(logIn(4, "503 Service Unavailable").empty());
  } else if (scenario == "client-disconnect") {
    httpd_req_t req;
    req.uri = "/api/v1/session";
    req.method = HTTP_POST;
    req.origin = "http://wavora.local";
    req.media = "application/json";
    req.length = "80";
    req.content_len = 80;
    req.input = "{";
    expectReply(req, "");
    httpd_req_t slow = req;
    slow.recvTimeout = true;
    expectReply(slow, "408 Request Timeout");
    const auto orphan = logIn(2, "200 OK", 'a', "http://wavora.local", true);
    assert(!orphan.empty());
    sessionGet(orphan, "401 Unauthorized");
    const auto a = logIn(3);
    sessionGet(a, "200 OK");
    poll(WifiState::Disconnected);
    settled(HttpServerState::WaitingForStation);
    poll(WifiState::Connected, 4);
    settled(kServing);
    sessionGet(a, "401 Unauthorized");
  } else {
    assert(false);
  }
}
}  // namespace

wavora::WifiStatus wavora::WifiManager::status() const { return wifiStatus; }

wavora::AdminAccess::AdminAccess() : locked_(!credentialBusy) {}
wavora::AdminAccess::~AdminAccess() = default;
bool wavora::AdminAccess::available() const {
  if (storageFailure) ++credentialGeneration;
  return locked_ && provisioned && !storageFailure;
}
wavora::admin::Outcome wavora::AdminAccess::verify(const uint8_t* key) const {
  using namespace wavora::admin;
  if (!available()) return {Result::StorageFailure, CredentialState::StorageFailure};
  for (size_t i = 0; i < kAccessKeyBytes; ++i) {
    if (key[i] != 0xaa) return {Result::Mismatch, CredentialState::Valid};
  }
  return {Result::Verified, CredentialState::Valid};
}
uint64_t wavora::AdminAccess::generation() const { return credentialGeneration; }
bool wavora::AdminAccess::random(uint8_t* output, size_t size) const {
  if (randomFailure) return false;
  std::memset(output, repeatedRandom ? 0x7e : ++randomSequence, size);
  return true;
}
bool wavora::AdminAccess::equal(const uint8_t* a, const uint8_t* b, size_t size) {
  return std::memcmp(a, b, size) == 0;
}
void wavora::AdminAccess::clear(void* bytes, size_t size) { std::memset(bytes, 0, size); }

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
  assert(config->server_port == 80 && config->core_id == 1 && config->stack_size == 6144);
  assert(config->max_open_sockets == 2 && config->backlog_conn == 2 && !config->lru_purge_enable);
  assert(config->max_uri_handlers == 3 && config->max_uri_len == 128 && config->max_req_hdr_len == 1024);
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
  assert(occupied && listener == &route);
  if (value->method == HTTP_GET) {
    assert(std::strcmp(value->uri, "/*") == 0);
    route = *value;
  } else {
    assert(std::strcmp(value->uri, "/api/v1/session") == 0);
    assert(value->method == HTTP_POST || value->method == HTTP_DELETE);
    (value->method == HTTP_POST ? postRoute : deleteRoute) = *value;
  }
  return failRoute ? ESP_FAIL : ESP_OK;
}

esp_err_t httpd_register_err_handler(httpd_handle_t listener, httpd_err_code_t code,
                                    esp_err_t (*value)(httpd_req_t*, httpd_err_code_t)) {
  assert(occupied && listener == &route && code == HTTPD_405_METHOD_NOT_ALLOWED);
  methodError = value;
  return failErrorRoute ? ESP_FAIL : ESP_OK;
}

esp_err_t httpd_req_get_hdr_value_str_ptr(httpd_req_t* req, const char* name, const char** value, size_t* size) {
  const std::string headerName(name);
  *value = headerName == "Host" ? req->host : headerName == "Transfer-Encoding" ? req->transfer :
           headerName == "Content-Length" ? req->length : headerName == "Content-Type" ? req->media :
           headerName == "Origin" ? req->origin : headerName == "Cookie" ? req->cookie :
           headerName == "X-CSRF-Token" ? req->csrf : headerName == "Expect" ? req->expect :
           headerName == "Content-Encoding" ? req->encoding : nullptr;
  if (!*value) return ESP_ERR_NOT_FOUND;
  *size = std::strlen(*value);
  return ESP_OK;
}

esp_err_t httpd_resp_set_status(httpd_req_t* req, const char* value) { req->status = value; return ESP_OK; }
esp_err_t httpd_resp_set_type(httpd_req_t* req, const char* value) { req->type = value; return ESP_OK; }
esp_err_t httpd_resp_sendstr(httpd_req_t* req, const char* value) {
  if (rotateOnSend) {
    ++credentialGeneration;
    rotateOnSend = false;
  }
  req->body = value;
  return req->failSend ? ESP_FAIL : ESP_OK;
}
esp_err_t httpd_resp_set_hdr(httpd_req_t* req, const char* name, const char* value) {
  const std::string header(name);
  if (header == "Allow") req->allow = value;
  if (header == "Connection") req->connection = value;
  if (header == "Cache-Control") req->cache = value;
  if (header == "Content-Security-Policy") req->policy = value;
  if (header == "Set-Cookie") req->setCookie = value;
  if (header == "Retry-After") req->retry = value;
  return ESP_OK;
}

int httpd_req_recv(httpd_req_t* req, char* output, size_t size) {
  if (req->recvTimeout) return HTTPD_SOCK_ERR_TIMEOUT;
  if (req->input.empty()) return 0;
  const auto count = req->input.size() < size ? req->input.size() : size;
  std::memcpy(output, req->input.data(), count);
  req->input.erase(0, count);
  return static_cast<int>(count);
}

int httpd_req_to_sockfd(httpd_req_t* req) { activePeer = req->peer; return 10; }

extern "C" int mock_getpeername(int fd, sockaddr* address, socklen_t* length) {
  assert(fd == 10 && *length >= sizeof(sockaddr_in));
  sockaddr_in peer{};
  peer.sin_family = AF_INET;
  peer.sin_addr.s_addr = activePeer;
  std::memcpy(address, &peer, sizeof(peer));
  *length = sizeof(peer);
  return 0;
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
    settled(kServing);
    for (int i = 0; i < 10; ++i) poll(WifiState::Connected, 4);
    assert(starts == 1 && stops == 0);
    assertLockedPage();
    poll(WifiState::Connected, 5);
    settled(kServing);
    assert(starts == 2 && stops == 1);
    poll(WifiState::Disconnected);
    settled(HttpServerState::WaitingForStation);
    assert(stops == 2 && !occupied);
    poll(WifiState::Connected, 5);
    settled(kServing);
    assert(starts == 3 && stops == 2 && tasks == 1);
    mock::interfaceName.clear();
    poll(WifiState::Connected, 6);
    settled(HttpServerState::WaitingForStation);
    assert(starts == 3 && stops == 3);
    mock::interfaceName = "st1";
    poll(WifiState::Connected, 6);
    settled(kServing);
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
    settled(kServing);
    assert(starts == 2 && stops == 1);
  } else if (scenario == "teardown-race") {
    blockStop = true;
    poll(WifiState::Connected, 4);
    settled(kServing);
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
    settled(kServing);
    assert(starts == 2 && stops == 1);
  } else if (scenario == "stop-failure" || scenario == "registration-cleanup-failure") {
    failStop = true;
    failRoute = scenario == "registration-cleanup-failure";
    poll(WifiState::Connected, 4);
    if (!failRoute) {
      settled(kServing);
      poll(WifiState::Disconnected);
    }
    settled(HttpServerState::StopFailed);
    poll(WifiState::Connected, 5);
    settled(HttpServerState::StopFailed);
    assert(starts == 1 && stops == 1 && occupied);
    httpd_req_t stale;
    expectReply(stale, "");
  } else if (scenario == "auth" || scenario == "expiry" || scenario == "capacity" || scenario == "limits" ||
             scenario == "malformed" || scenario == "credential-races" || scenario == "client-disconnect") {
    poll(WifiState::Connected, 4);
    settled(kServing);
    assertAuth(scenario);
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
    settled(kServing);
    assert(starts == 2);
  }
  finish();
  std::cout << "PASS http-" << scenario << '\n';
}
