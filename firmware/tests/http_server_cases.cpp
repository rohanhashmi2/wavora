#include "http_server_mock.h"
#include "AdminAccess.h"
#include "BrowserAuth.h"
#include "HttpServer.h"
#include "RestRead.h"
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
bool credentialHeld;
using namespace wavora;
constexpr uint64_t kBoot = UINT64_C(0xfedcba9876543210);
LightingWorker worker;
LightingReadView lighting;
RequestScheduler scheduler;
CommandService service;
RadioOutcome sendOutcome = RadioOutcome::Sent;
unsigned workerReads;
unsigned workerSubmissions, rfSends, sendFailureAt;
bool mutationWorkerUnavailable, mutationIdsExhausted;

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
  wavora::pollHttpServer(wifi, worker);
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
  const bool post = request.method == HTTP_POST && std::strncmp(request.uri, "/api/v1/", 8) == 0;
  request.user_ctx = request.method == HTTP_GET ? route.user_ctx : post ? postRoute.user_ctx : nullptr;
  const auto result = request.method == HTTP_GET ? route.handler(&request) :
      post ? postRoute.handler(&request) :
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
  for (const char* path : {"/?setup", "/probe", "/api/v1/settings", "/settings"}) {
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
    assert(req.body == "{\"status\":\"ok\",\"lightingControl\":\"serial-and-http\"}\n");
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
    const auto username = page.body.find("id=\"username\"");
    const auto password = page.body.find("id=\"password\"");
    assert(username != std::string::npos && password != std::string::npos && username < password);
    const auto usernameTag = page.body.substr(username, password - username);
    assert(usernameTag.find("value=") == std::string::npos);
    assert(page.body.find("value=\"admin\"") == std::string::npos);
    const auto passwordTag = page.body.substr(password, page.body.find("</div>", password) - password);
    assert(passwordTag.find("value=") == std::string::npos);
    assert(page.body.find("class=\"spinner\" aria-hidden=\"true\"") != std::string::npos);
    assert(page.body.find("prefers-reduced-motion:reduce") != std::string::npos);
    assert(page.body.find("role=\"status\"") != std::string::npos && page.body.find("role=\"alert\"") != std::string::npos);
    assert(page.body.find("/dashboard.js") == std::string::npos);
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
    assert(signedIn.body.find("id=\"resync-dialog\"") != std::string::npos);
    assert(signedIn.body.find("id=\"scene-details\"") != std::string::npos);
    assert(signedIn.body.find("id=\"master-brightness\"") != std::string::npos);
    assert(signedIn.body.find(">Brightness <") != std::string::npos);
    assert(signedIn.body.find("Night light") == std::string::npos);
    assert(signedIn.body.find("id=\"initial-status\" role=\"status\">Loading dashboard") != std::string::npos);
    assert(signedIn.body.find("<h1 class=\"brand\">Wavora</h1>") != std::string::npos);
    assert(signedIn.body.find("class=\"spinner\" aria-hidden=\"true\"") != std::string::npos);
    assert(signedIn.body.find("id=\"logout\"") != std::string::npos);
    assert(signedIn.body.find("<script src=\"/auth.js\" defer></script>") != std::string::npos);
    assert(signedIn.body.find("<script src=\"/dashboard.js\" defer></script>") != std::string::npos);
    assert(signedIn.policy.find("script-src 'self'; style-src 'unsafe-inline'; connect-src 'self'") != std::string::npos);
    assert(signedIn.cache == "no-store");
    httpd_req_t dashboardScript;
    dashboardScript.uri = "/dashboard.js";
    expectReply(dashboardScript, "200 OK");
    assert(dashboardScript.type == "text/javascript; charset=utf-8");
    assert(dashboardScript.cache == "no-store");
    assert(dashboardScript.body.find("async function poll()") != std::string::npos);
    httpd_req_t wrongMethod;
    wrongMethod.uri = "/dashboard.js";
    wrongMethod.method = HTTP_POST;
    expectReply(wrongMethod, "405 Method Not Allowed");
    httpd_req_t wrongHost;
    wrongHost.uri = "/dashboard.js";
    wrongHost.host = "other.local";
    expectReply(wrongHost, "400 Bad Request");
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
httpd_req_t restGet(const char* path, const std::string& cookie, const char* status, bool failedSend = false) {
  httpd_req_t req;
  req.uri = path;
  req.cookie = cookie.empty() ? nullptr : cookie.c_str();
  req.failSend = failedSend;
  expectReply(req, status);
  assert(req.type == "application/json" && req.setCookie.empty());
  if (std::strcmp(status, "200 OK") == 0) {
    assert(req.chunkEnded != failedSend);
    assert(req.chunkCalls > 0);
  } else {
    assert(req.chunkCalls == 0);
  }
  return req;
}

void emit(const char* key, const std::string& json) {
  std::cout << "JSON " << key << ' ' << json;
}

void restAuth() {
  constexpr const char* paths[] = {"/api/v1/devices", "/api/v1/state", "/api/v1/scenes",
      "/api/v1/jobs", "/api/v1/jobs/fedcba9876543210-00000001", "/api/v1/jobs/malformed"};
  provisioned = true;
  const auto cookie = logIn(1);
  for (const char* path : paths) {
    assert(restGet(path, "", "401 Unauthorized").body == "{\"error\":{\"code\":\"session_required\"}}\n");
    httpd_req_t req;
    req.uri = path;
    req.host = "other.local";
    req.cookie = cookie.c_str();
    expectReply(req, "400 Bad Request");
    req.host = "wavora.local";
    req.method = HTTP_POST;
    expectReply(req, "405 Method Not Allowed");
    assert(req.allow == "GET");
  }
  storageFailure = true;
  for (const char* path : paths) restGet(path, cookie, "401 Unauthorized");
  storageFailure = false;
  const auto fresh = logIn(2);
  const auto csrf = sessionGet(fresh, "200 OK");
  logout(fresh, csrf.c_str(), "200 OK");
  for (const char* path : paths) restGet(path, fresh, "401 Unauthorized");
  const auto expires = logIn(3);
  mock::now += 7ULL * 24 * 60 * 60 * 1000;
  for (const char* path : paths) restGet(path, expires, "401 Unauthorized");
  assert(workerReads == 0);
}

void restSchema() {
  provisioned = true;
  const auto cookie = logIn(1);
  lighting.boot = kBoot;
  assert(!lighting.snapshot.settingsReady);
  const auto pendingDevices = restGet("/api/v1/devices", cookie, "200 OK").body;
  const auto pendingState = restGet("/api/v1/state", cookie, "200 OK").body;
  assert(pendingDevices.find("\"configuration\":\"unavailable\"") != std::string::npos);
  assert(pendingState.find("\"configuration\":\"unavailable\"") != std::string::npos);
  assert(pendingDevices.find("\"enabled\":null") != std::string::npos);
  assert(pendingState.find("\"enabled\":null") != std::string::npos);
  assert(pendingDevices.find("\"enabled\":true") == std::string::npos);
  assert(pendingState.find("\"configuration\":\"ok\"") == std::string::npos);
  lighting.snapshot.settingsReady = true;
  const auto devices = restGet("/api/v1/devices", cookie, "200 OK");
  assert(devices.chunkCalls > 1);
  emit("devices", devices.body);
  emit("scenes", restGet("/api/v1/scenes", cookie, "200 OK").body);
  emit("initial", restGet("/api/v1/state", cookie, "200 OK").body);
  lighting.active = true;  // A new execution does not publish intermediate estimates.
  emit("active", restGet("/api/v1/state", cookie, "200 OK").body);
  lighting.snapshot.lastFinished = 1;
  lighting.snapshot.preference = TemperaturePreference::Cool;
  lighting.snapshot.devices[0] = {EstimatedPower::On, EstimatedMode::Normal, 0, 3};
  lighting.snapshot.devices[1].power = EstimatedPower::Off;
  lighting.snapshot.devices[3].temperature = 11;  // Out of range is unknown.
  lighting.active = false;
  emit("finished", restGet("/api/v1/state", cookie, "200 OK").body);
  const auto failed = restGet("/api/v1/devices", cookie, "200 OK", true);
  assert(failed.chunkCalls == 1);  // No later chunk or success terminator after a send failure.
  assert(restGet("/api/v1/devices", cookie, "200 OK").body == devices.body);

  std::string escaped;
  web::JsonWriter writer([](void* context, const char* data, size_t size) {
    if (size) static_cast<std::string*>(context)->append(data, size);
    return true;
  }, &escaped);
  writer.string("quote\" backslash\\ control\x01 tab\t café");
  writer.finish();
  emit("escaped", escaped);
}

void restJobs() {
  provisioned = true;
  const auto cookie = logIn(1);
  scheduler.setBootEpoch(kBoot);
  const auto on = LightingRequest::individual(DeviceId::Light01, Action::On);
  ScheduledRequest work{};
  auto start = [&](RequestId id) {
    assert(scheduler.startNext(work) == StartStatus::Started && work.id == id);
  };
  auto complete = [&] {
    assert(scheduler.finish(work.id, executeLightingRequest(service, work.request),
                            service.temperaturePreference(), mock::now * 1000));
  };
  assert(scheduler.submit(on).id == 1);
  start(1); complete();
  assert(scheduler.submitHttp(on).id.sequence == 2);
  start(2); complete();
  assert(scheduler.submitHttp(LightingRequest::all(Action::Off)).id.sequence == 3);
  start(3);
  sendOutcome = RadioOutcome::Uncertain;
  complete();
  sendOutcome = RadioOutcome::Sent;
  assert(scheduler.submitHttp(on).id.sequence == 4);
  start(4);
  assert(scheduler.submit(on).id == 5);
  assert(scheduler.submitHttp(on).id.sequence == 6);

  emit("list", restGet("/api/v1/jobs", cookie, "200 OK").body);
  emit("executing", restGet("/api/v1/jobs/fedcba9876543210-00000004", cookie, "200 OK").body);
  emit("pending", restGet("/api/v1/jobs/fedcba9876543210-00000006", cookie, "200 OK").body);
  const char* donePath = "/api/v1/jobs/fedcba9876543210-00000002";
  auto done = restGet(donePath, cookie, "200 OK").body;
  assert(restGet(donePath, cookie, "200 OK").body == done);
  emit("done", done);
  emit("failed", restGet("/api/v1/jobs/fedcba9876543210-00000003", cookie, "200 OK").body);
  for (const char* id : {"fedcba9876543210-00000001", "fedcba9876543210-00000005",
                         "1111111111111111-00000002", "ffffffffffffffff-ffffffff"}) {
    const std::string path = std::string("/api/v1/jobs/") + id;
    assert(restGet(path.c_str(), cookie, "404 Not Found").body == "{\"error\":{\"code\":\"job_unavailable\"}}\n");
  }
  for (const char* id : {"", "1", "FEDCBA9876543210-00000002", "fedcba9876543210-0000000g",
                         "fedcba9876543210-00000000", "0000000000000000-00000001", "fedcba9876543210/00000002",
                         "fedcba9876543210-00000002?x=1", "fedcba9876543210-00000002/extra",
                         "fedcba9876543210-0000000%32", "1fedcba9876543210-00000002", "fedcba9876543210-100000002"}) {
    const std::string path = std::string("/api/v1/jobs/") + id;
    assert(restGet(path.c_str(), cookie, "400 Bad Request").body == "{\"error\":{\"code\":\"invalid_job_id\"}}\n");
  }
  mock::now += RequestScheduler::kHttpRetentionUs / 1000 - 1;
  assert(restGet(donePath, cookie, "200 OK").body == done);
  ++mock::now;
  assert(restGet(donePath, cookie, "410 Gone").body == "{\"error\":{\"code\":\"job_expired\"}}\n");
  emit("empty", restGet("/api/v1/jobs", cookie, "200 OK").body);
  FinishedRequest serial{};
  assert(scheduler.consumeOldest(serial) && serial.id == 1);  // No REST read consumed this result.
  complete(); start(5); complete(); start(6); complete();
  assert(scheduler.submitHttp(LightingRequest::target(DeviceId::Light03, LightingDimension::Brightness, 50)).id.sequence == 7);
  start(7); complete();
  emit("preflight", restGet("/api/v1/jobs/fedcba9876543210-00000007", cookie, "200 OK").body);
  for (RequestId id : {8u, 9u}) {
    assert(scheduler.submitHttp(on).id.sequence == id);
    start(id); complete();
  }
  assert(restGet("/api/v1/jobs/fedcba9876543210-00000004", cookie, "410 Gone").body ==
         "{\"error\":{\"code\":\"job_expired\"}}\n");
  assert(scheduler.submitHttp(LightingRequest::selectedTargets(
      DeviceSelection::all(), LightingDimension::Brightness, 50)).id.sequence == 10);
  start(10); complete();
  emit("batch", restGet("/api/v1/jobs/fedcba9876543210-0000000a", cookie, "200 OK").body);
  const auto movie = LightingRequest::scene(SceneId::Movie);
  assert(scheduler.submitHttp(movie).id.sequence == 11);
  start(11); complete();
  assert(scheduler.submitHttp(movie).id.sequence == 12);
  start(12); complete();
  emit("scene", restGet("/api/v1/jobs/fedcba9876543210-0000000c", cookie, "200 OK").body);
}

constexpr char kKeyA[] = "11111111111111111111111111111111";
constexpr char kKeyB[] = "22222222222222222222222222222222";
constexpr char kKeyC[] = "33333333333333333333333333333333";
constexpr char kActionPath[] = "/api/v1/devices/light-01/actions";
constexpr char kOn[] = "{\"action\":\"on\"}";

httpd_req_t mutation(const char* path, const char* json, const std::string& cookie, const char* csrf,
                     const char* key = kKeyA) {
  httpd_req_t req;
  req.method = HTTP_POST;
  req.uri = path;
  req.input = json;
  req.media = "application/json";
  req.origin = "http://wavora.local";
  req.cookie = cookie.empty() ? nullptr : cookie.c_str();
  req.csrf = csrf;
  req.submissionKey = key;
  return req;
}

void postMutation(httpd_req_t& req, const char* expected) {
  req.content_len = req.input.size();
  const auto length = std::to_string(req.content_len);
  req.length = length.c_str();
  expectReply(req, expected);
  req.length = nullptr;
  const bool accepted = std::strcmp(expected, "202 Accepted") == 0 || std::strcmp(expected, "200 OK") == 0;
  assert(req.setCookie.empty() && accepted == !req.location.empty());
  if (accepted) assert(req.body.find(req.location.substr(sizeof("/api/v1/jobs/") - 1)) != std::string::npos);
}

void startMock(ScheduledRequest& work, RequestId expected, RequestOrigin origin) {
  assert(scheduler.startNext(work) == StartStatus::Started && work.id == expected && work.origin == origin);
}

void finishMock(const ScheduledRequest& work) {
  assert(scheduler.finish(work.id, executeLightingRequest(service, work.request),
                          service.temperaturePreference(), mock::now * 1000));
}

void publishLightingFromService() {
  lighting.snapshot.settingsReady = true;
  lighting.snapshot.configuration = service.configurationStatus();
  lighting.snapshot.preference = service.temperaturePreference();
  for (const auto& device : kDevices) {
    const auto index = static_cast<size_t>(device.id);
    lighting.snapshot.devices[index] = *service.estimatedState(device.id);
    lighting.snapshot.enabled[index] = service.deviceEnabled(device.id);
  }
}

class FakeSettingsStore final : public DeviceSettingsStore {
 public:
  SettingsRead read(uint8_t*, size_t&) override { return SettingsRead::Missing; }
  SettingsWrite write(const uint8_t*, size_t) override { return writeResult; }
  SettingsWrite writeResult = SettingsWrite::Saved;
};

void restSparse() {
  provisioned = true;
  const auto cookie = logIn(1);
  emit("scenes", restGet("/api/v1/scenes", cookie, "200 OK").body);
}

void mutationSparse() {
  provisioned = true;
  scheduler.setBootEpoch(kBoot);
  const auto cookie = logIn(1);
  const auto csrf = sessionGet(cookie, "200 OK");
  auto on = mutation("/api/v1/devices/light-03/actions", kOn, cookie, csrf.c_str(), kKeyA);
  postMutation(on, "202 Accepted");
  ScheduledRequest work{};
  startMock(work, 1, RequestOrigin::Http);
  finishMock(work);
  assert(service.estimatedState(DeviceId::Light03)->power == EstimatedPower::On);
  const auto before = rfSends;
  auto activate = mutation("/api/v1/scenes/cozy/activate", "{}", cookie, csrf.c_str(), kKeyB);
  postMutation(activate, "202 Accepted");
  startMock(work, 2, RequestOrigin::Http);
  finishMock(work);
  assert(rfSends > before);
  emit("scene", restGet(activate.location.c_str(), cookie, "200 OK").body);
  assert(service.estimatedState(DeviceId::Light01)->power == EstimatedPower::On);
  assert(service.estimatedState(DeviceId::Light01)->brightness == 5);
  assert(service.estimatedState(DeviceId::Light03)->power == EstimatedPower::On);
  assert(service.estimatedState(DeviceId::Light02)->power == EstimatedPower::Unknown);
  assert(service.estimatedState(DeviceId::Light04)->power == EstimatedPower::Unknown);
}

void mutationRoutes() {
  provisioned = true;
  scheduler.setBootEpoch(kBoot);
  const auto cookie = logIn(1);
  const auto csrf = sessionGet(cookie, "200 OK");
  struct Case { const char* path; const char* json; RequestKind kind; };
  constexpr Case cases[] = {
    {kActionPath, kOn, RequestKind::Individual},
    {"/api/v1/devices/light-01/calibrations", "{\"kind\":\"full\"}", RequestKind::Calibration},
    {"/api/v1/devices/light-01/targets", "{\"percent\":50,\"dimension\":\"brightness\"}", RequestKind::Target},
    {"/api/v1/targets", "{\"deviceIds\":[\"light-02\",\"light-01\"],\"dimension\":\"brightness\",\"percent\":100}",
     RequestKind::SelectedTargets},
    {"/api/v1/temperature-preference", "{\"preference\":\"neutral\",\"deviceIds\":[\"light-01\"]}",
     RequestKind::TemperaturePreference},
    {"/api/v1/scenes/movie/activate", "{}", RequestKind::Scene},
    {"/api/v1/master/power", "{\"power\":\"off\"}", RequestKind::All},
  };
  RequestId id = 0;
  for (const auto& test : cases) {
    const auto key = std::string(32, static_cast<char>('1' + id));
    auto req = mutation(test.path, test.json, cookie, csrf.c_str(), key.c_str());
    const auto before = rfSends;
    postMutation(req, "202 Accepted");
    assert(rfSends == before && req.body.find("\"status\":\"pending\"") != std::string::npos);
    ScheduledRequest work{};
    startMock(work, ++id, RequestOrigin::Http);
    assert(work.request.kind() == test.kind);
    finishMock(work);
    assert(rfSends > before);
    const auto result = restGet(req.location.c_str(), cookie, "200 OK").body;
    assert(result.find("\"status\":\"completed\"") != std::string::npos);
    assert(result == restGet(req.location.c_str(), cookie, "200 OK").body);
  }
  assert(service.temperaturePreference() == TemperaturePreference::Neutral);
  for (const auto& item : kDevices) assert(service.estimatedState(item.id)->power == EstimatedPower::Off);
}

void mutationEnabled() {
  provisioned = true;
  scheduler.setBootEpoch(kBoot);
  const auto cookie = logIn(1);
  const auto csrf = sessionGet(cookie, "200 OK");
  publishLightingFromService();
  auto reject = [&](const char* path, const char* body) {
    auto req = mutation(path, body, cookie, csrf.c_str());
    postMutation(req, "400 Bad Request");
  };
  reject("/api/v1/devices/light-01/enabled", "{\"enabled\":1}");
  reject("/api/v1/devices/light-01/enabled", "{\"enabled\":\"false\"}");
  reject("/api/v1/devices/recovery", "{\"confirm\":true}");
  reject("/api/v1/devices/recover", "{\"confirm\":true}");
  reject("/api/v1/recovery", "{\"confirm\":true}");
  auto denied = mutation("/api/v1/devices/light-01/enabled", "{\"enabled\":false}", cookie, nullptr);
  postMutation(denied, "403 Forbidden");

  const auto before = rfSends;
  auto disable = mutation("/api/v1/devices/light-01/enabled", "{\"enabled\":false}", cookie, csrf.c_str(), kKeyA);
  postMutation(disable, "202 Accepted");
  auto conflict = mutation("/api/v1/devices/light-01/enabled", "{\"enabled\":true}", cookie, csrf.c_str(), kKeyA);
  postMutation(conflict, "409 Conflict");
  assert(rfSends == before);
  ScheduledRequest work{};
  startMock(work, 1, RequestOrigin::Http);
  assert(work.request.kind() == RequestKind::SetEnabled && !work.request.enabled());
  finishMock(work);
  publishLightingFromService();
  assert(rfSends == before);
  assert(!service.deviceEnabled(DeviceId::Light01));
  const auto disabled = restGet(disable.location.c_str(), cookie, "200 OK").body;
  assert(disabled.find("\"kind\":\"device_enabled\"") != std::string::npos);
  assert(disabled.find("\"status\":\"completed\"") != std::string::npos);
  const auto disabledState = restGet("/api/v1/state", cookie, "200 OK").body;
  assert(disabledState.find("\"id\":\"light-01\",\"enabled\":false") != std::string::npos);
  assert(disabledState.find("\"configuration\":\"ok\"") != std::string::npos);

  auto on = mutation("/api/v1/devices/light-01/actions", kOn, cookie, csrf.c_str(), kKeyB);
  postMutation(on, "202 Accepted");
  startMock(work, 2, RequestOrigin::Http);
  finishMock(work);
  assert(rfSends == before);
  const auto rejected = restGet(on.location.c_str(), cookie, "200 OK").body;
  assert(rejected.find("\"status\":\"failed\"") != std::string::npos);
  assert(rejected.find("device_disabled") != std::string::npos);

  auto enable = mutation("/api/v1/devices/light-01/enabled", "{\"enabled\":true}", cookie, csrf.c_str(), kKeyC);
  postMutation(enable, "202 Accepted");
  startMock(work, 3, RequestOrigin::Http);
  finishMock(work);
  publishLightingFromService();
  assert(rfSends == before);
  assert(service.deviceEnabled(DeviceId::Light01));
  assert(service.estimatedState(DeviceId::Light01)->power == EstimatedPower::Unknown);
  const auto enabledState = restGet("/api/v1/state", cookie, "200 OK").body;
  assert(enabledState.find("\"id\":\"light-01\",\"enabled\":true") != std::string::npos);

  FakeSettingsStore store;
  service.bindStore(&store);
  store.writeResult = SettingsWrite::Unchanged;
  constexpr char kKeyD[] = "44444444444444444444444444444444";
  auto failed = mutation("/api/v1/devices/light-02/enabled", "{\"enabled\":false}", cookie, csrf.c_str(), kKeyD);
  postMutation(failed, "202 Accepted");
  startMock(work, 4, RequestOrigin::Http);
  finishMock(work);
  publishLightingFromService();
  assert(service.deviceEnabled(DeviceId::Light02) && !service.configurationFault());
  const auto failedJob = restGet(failed.location.c_str(), cookie, "200 OK").body;
  assert(failedJob.find("\"status\":\"failed\"") != std::string::npos);
  assert(failedJob.find("storage_unchanged") != std::string::npos);
  assert(failedJob.find("\"status\":\"completed\"") == std::string::npos);
  const auto failedState = restGet("/api/v1/state", cookie, "200 OK").body;
  assert(failedState.find("\"id\":\"light-02\",\"enabled\":true") != std::string::npos);
}

void mutationDenied() {
  provisioned = true;
  scheduler.setBootEpoch(kBoot);
  const auto cookie = logIn(1), other = logIn(2);
  const auto csrf = sessionGet(cookie, "200 OK"), wrongCsrf = sessionGet(other, "200 OK");
  auto reject = [&](const char* path, const char* body) {
    auto req = mutation(path, body, cookie, csrf.c_str());
    postMutation(req, "400 Bad Request");
  };
  for (const char* body : {"{\"action\":\"raw\"}", "{\"action\":\"on\",\"word\":1}", "{\"action\":\"on\",\"action\":\"off\"}",
      "{\"action\":\"on\",}", "{\"action\":\"\\u006fn\"}", "{\"action\":true}", "[]", "{\"action\":\"on\"}[]"}) {
    reject(kActionPath, body);
  }
  for (const char* body : {"{\"dimension\":\"brightness\",\"percent\":-1}", "{\"dimension\":\"brightness\",\"percent\":101}",
      "{\"dimension\":\"brightness\",\"percent\":01}", "{\"dimension\":\"temperature\",\"percent\":1e2}",
      "{\"dimension\":\"color\",\"percent\":0}", "{\"dimension\":\"brightness\",\"percent\":50.0}"}) {
    reject("/api/v1/devices/light-01/targets", body);
  }
  for (const char* body : {"{\"dimension\":\"brightness\",\"percent\":50,\"deviceIds\":[]}",
      "{\"dimension\":\"brightness\",\"percent\":50,\"deviceIds\":[\"light-03\",\"light-03\"]}",
      "{\"dimension\":\"temperature\",\"percent\":0,\"deviceIds\":[\"unknown\"]}",
      "{\"dimension\":\"brightness\",\"percent\":0,\"deviceIds\":[[\"light-03\"]]}",
      "{\"dimension\":\"brightness\",\"percent\":0}"}) reject("/api/v1/targets", body);
  reject("/api/v1/devices/Light-01/actions", kOn);
  reject("/api/v1/devices/light%2d01/actions", kOn);
  for (const char* oldId : {"corner-right", "corner-left", "spiral", "led-strip"}) {
    const auto path = std::string("/api/v1/devices/") + oldId;
    reject((path + "/actions").c_str(), kOn);
    reject((path + "/calibrations").c_str(), "{\"kind\":\"full\"}");
    reject((path + "/targets").c_str(), "{\"dimension\":\"brightness\",\"percent\":50}");
    const auto selection = std::string("\"deviceIds\":[\"") + oldId + "\"]}";
    reject("/api/v1/targets", ("{\"dimension\":\"brightness\",\"percent\":50," + selection).c_str());
    reject("/api/v1/temperature-preference", ("{\"preference\":\"warm\"," + selection).c_str());
  }
  reject("/api/v1/master/power", "{\"power\":\"on\",\"deviceIds\":[\"light-03\"]}");
  reject("/api/v1/scenes/Cozy/activate", "{}");
  reject("/api/v1/scenes/cozy/activate", "{\"preference\":\"cool\"}");
  reject("/api/v1/temperature-preference", "{\"preference\":\"cool\",\"deviceIds\":[]}");
  reject("/api/v1/devices/light-03/calibrations", "{\"kind\":\"temperature\"}");
  auto req = mutation(kActionPath, kOn, "", csrf.c_str());
  postMutation(req, "401 Unauthorized");
  const std::string invalidCookie = "wavora_session=" + std::string(wavora::web::kTokenHex, 'f');
  req = mutation(kActionPath, kOn, invalidCookie, csrf.c_str());
  postMutation(req, "401 Unauthorized");
  req = mutation(kActionPath, kOn, cookie, nullptr);
  postMutation(req, "403 Forbidden");
  req = mutation(kActionPath, kOn, cookie, wrongCsrf.c_str());
  postMutation(req, "403 Forbidden");
  req = mutation(kActionPath, kOn, cookie, csrf.c_str());
  req.origin = "http://wavora.local:80";
  postMutation(req, "403 Forbidden");
  req.origin = "http://wavora.local";
  req.host = "other.local";
  postMutation(req, "400 Bad Request");
  for (const auto* key : {static_cast<const char*>(nullptr), "00000000000000000000000000000000",
                           "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", "11111111111111111111111111111111,second"}) {
    req = mutation(kActionPath, kOn, cookie, csrf.c_str(), key);
    postMutation(req, "400 Bad Request");
  }
  req = mutation(kActionPath, kOn, cookie, csrf.c_str());
  req.media = "text/plain";
  postMutation(req, "415 Unsupported Media Type");
  req.media = "application/json";
  req.encoding = "gzip";
  postMutation(req, "415 Unsupported Media Type");
  req.encoding = nullptr;
  req.transfer = "chunked";
  postMutation(req, "400 Bad Request");
  req.transfer = nullptr;
  req.input.assign(513, ' ');
  postMutation(req, "413 Payload Too Large");
  req = mutation(kActionPath, kOn, cookie, csrf.c_str());
  req.recvTimeout = true;
  postMutation(req, "408 Request Timeout");
  req = mutation(kActionPath, kOn, cookie, csrf.c_str());
  req.content_len = 100;
  req.length = "100";
  expectReply(req, "");  // Peer disconnected before the declared body was received.
  req = mutation(kActionPath, kOn, cookie, csrf.c_str());
  req.rotateDuringRead = true;
  postMutation(req, "401 Unauthorized");  // Credential epoch changed during body receipt.
  const auto expired = logIn(3), expiredCsrf = sessionGet(expired, "200 OK");
  mock::now += 7ULL * 24 * 60 * 60 * 1000;
  req = mutation(kActionPath, kOn, expired, expiredCsrf.c_str());
  postMutation(req, "401 Unauthorized");
  assert(workerSubmissions == 0 && rfSends == 0 && scheduler.status().pendingCount == 0);

  const auto fresh = logIn(4), freshCsrf = sessionGet(fresh, "200 OK");
  mutationWorkerUnavailable = true;
  req = mutation(kActionPath, kOn, fresh, freshCsrf.c_str());
  postMutation(req, "503 Service Unavailable");
  assert(req.body.find("worker_unavailable") != std::string::npos);
  mutationWorkerUnavailable = false;
  mutationIdsExhausted = true;
  req = mutation(kActionPath, kOn, fresh, freshCsrf.c_str());
  postMutation(req, "503 Service Unavailable");
  assert(req.body.find("request_ids_unavailable") != std::string::npos);
  assert(rfSends == 0 && scheduler.status().pendingCount == 0);
}

void mutationJobs() {
  provisioned = true;
  scheduler.setBootEpoch(kBoot);
  const auto cookie = logIn(1), csrf = sessionGet(cookie, "200 OK");
  const auto serial = LightingRequest::individual(DeviceId::Light03, Action::On);
  assert(scheduler.submit(serial).id == 1);
  auto a = mutation(kActionPath, kOn, cookie, csrf.c_str());
  postMutation(a, "202 Accepted");
  assert(scheduler.submit(serial).id == 3);
  constexpr char powerPath[] = "/api/v1/master/power";
  auto b = mutation(powerPath, "{\"power\":\"off\"}", cookie, csrf.c_str(), kKeyB);
  postMutation(b, "202 Accepted");
  auto overflow = mutation(kActionPath, kOn, cookie, csrf.c_str(), kKeyC);
  postMutation(overflow, "503 Service Unavailable");
  assert(overflow.body.find("queue_full") != std::string::npos);
  auto same = mutation(kActionPath, " { \"action\" : \"on\" } ", cookie, csrf.c_str());
  postMutation(same, "200 OK");
  assert(same.location == a.location && same.body == a.body);
  auto conflict = mutation(powerPath, "{\"power\":\"on\"}", cookie, csrf.c_str());
  postMutation(conflict, "409 Conflict");
  assert(conflict.body.find("submission_key_conflict") != std::string::npos);
  assert(rfSends == 0);
  ScheduledRequest work{};
  startMock(work, 1, RequestOrigin::Serial); finishMock(work);
  startMock(work, 2, RequestOrigin::Http);
  auto active = mutation(kActionPath, kOn, cookie, csrf.c_str());
  postMutation(active, "200 OK");
  assert(active.location == a.location && active.body.find("\"executing\"") != std::string::npos);
  finishMock(work);
  startMock(work, 3, RequestOrigin::Serial); finishMock(work);
  startMock(work, 4, RequestOrigin::Http);
  sendOutcome = RadioOutcome::Uncertain;
  sendFailureAt = rfSends + 2;
  finishMock(work);
  sendOutcome = RadioOutcome::Sent;
  const auto failed = restGet(b.location.c_str(), cookie, "200 OK").body;
  assert(failed.find("\"sent\"") != std::string::npos && failed.find("\"uncertain\"") != std::string::npos &&
         failed.find("\"not_attempted\"") != std::string::npos && failed.find("\"failed\"") != std::string::npos);
  assert(restGet(b.location.c_str(), cookie, "200 OK").body == failed);
  auto duplicateFailure = mutation(powerPath, "{\"power\":\"off\"}", cookie, csrf.c_str(), kKeyB);
  postMutation(duplicateFailure, "200 OK");
  assert(duplicateFailure.location == b.location && duplicateFailure.body.find("\"failed\"") != std::string::npos);
  assert(scheduler.status().pendingCount == 0 && rfSends == 5);

  // An admitted request isn't cancelled by a lost reply or a subsequent rotation.
  auto lost = mutation(kActionPath, kOn, cookie, csrf.c_str(), kKeyC);
  lost.failSend = true;
  rotateOnSend = true;  // The fake send asserts that the credential lease is already released.
  postMutation(lost, "202 Accepted");
  auto stale = mutation(kActionPath, kOn, cookie, csrf.c_str(), kKeyC);
  postMutation(stale, "401 Unauthorized");
  const auto fresh = logIn(2), freshCsrf = sessionGet(fresh, "200 OK");
  auto deliberateRepeat = mutation(kActionPath, kOn, fresh, freshCsrf.c_str(), kKeyC);
  postMutation(deliberateRepeat, "200 OK");
  assert(deliberateRepeat.location == lost.location && scheduler.status().pendingCount == 1);
  startMock(work, 5, RequestOrigin::Http); finishMock(work);
  mock::now += RequestScheduler::kHttpRetentionUs / 1000;
  auto expired = mutation(kActionPath, kOn, fresh, freshCsrf.c_str(), kKeyC);
  postMutation(expired, "202 Accepted");
  assert(expired.location != lost.location);
  restGet(lost.location.c_str(), fresh, "410 Gone");
  FinishedRequest serialResult{};
  assert(scheduler.consumeOldest(serialResult) && serialResult.id == 1);
  assert(scheduler.consumeOldest(serialResult) && serialResult.id == 3);
  assert(!scheduler.consumeOldest(serialResult));
}

}  // namespace

wavora::WifiStatus wavora::WifiManager::status() const { return wifiStatus; }

wavora::WorkerHttpAdmission wavora::LightingWorker::submitHttp(const LightingRequest& request,
                                                               const SubmissionKey& key) {
  assert(credentialHeld);
  ++workerSubmissions;
  if (mutationWorkerUnavailable) return {false, {AdmissionStatus::InvalidRequest, {}}};
  if (mutationIdsExhausted) return {true, {AdmissionStatus::IdExhausted, {}}};
  return {true, scheduler.submitHttp(request, key, mock::now * 1000)};
}

wavora::LightingReadView wavora::LightingWorker::readLighting() {
  assert(!credentialHeld);
  ++workerReads;
  return lighting;
}
wavora::HttpJobsView wavora::LightingWorker::readHttpJobs() {
  assert(!credentialHeld);
  ++workerReads;
  HttpJobsView result;
  result.boot = scheduler.bootEpoch();
  result.workerReady = true;
  result.idsAvailable = result.boot != 0 && scheduler.hasRequestIds();
  result.pendingAvailable = scheduler.pendingAvailable();
  result.count = scheduler.summarizeHttp(mock::now * 1000, result.jobs);
  return result;
}
wavora::HttpJobState wavora::LightingWorker::lookupHttp(HttpJobId id, HttpJobView& view) {
  assert(!credentialHeld);
  ++workerReads;
  return scheduler.lookupHttp(id, mock::now * 1000, view.result);
}
wavora::RadioResult wavora::rf::transmit(const Device&, uint32_t) {
  assert(!credentialHeld);
  ++rfSends;
  return {sendFailureAt == 0 || rfSends == sendFailureAt ? sendOutcome : RadioOutcome::Sent,
          -82, -79, true};  // Diagnostic codes must never reach REST.
}

wavora::AdminAccess::AdminAccess() : locked_(!credentialBusy) {
  assert(!credentialHeld);
  credentialHeld = locked_;
}
wavora::AdminAccess::~AdminAccess() { if (locked_) credentialHeld = false; }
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
    assert(value->method == HTTP_POST || value->method == HTTP_DELETE);
    assert(std::strcmp(value->uri, value->method == HTTP_POST ? "/api/v1/*" : "/api/v1/session") == 0);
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
           headerName == "Idempotency-Key" ? req->submissionKey :
           headerName == "Content-Encoding" ? req->encoding : nullptr;
  if (!*value) return ESP_ERR_NOT_FOUND;
  *size = std::strlen(*value);
  return ESP_OK;
}

esp_err_t httpd_resp_set_status(httpd_req_t* req, const char* value) { req->status = value; return ESP_OK; }
esp_err_t httpd_resp_set_type(httpd_req_t* req, const char* value) { req->type = value; return ESP_OK; }
esp_err_t httpd_resp_sendstr(httpd_req_t* req, const char* value) {
  assert(!credentialHeld);
  if (rotateOnSend) {
    ++credentialGeneration;
    rotateOnSend = false;
  }
  req->body = value;
  return req->failSend ? ESP_FAIL : ESP_OK;
}
esp_err_t httpd_resp_send_chunk(httpd_req_t* req, const char* value, size_t size) {
  assert(!credentialHeld && !req->chunkEnded && size <= web::JsonWriter::kChunkBytes);
  ++req->chunkCalls;
  if (req->failSend) return ESP_FAIL;
  if (size) req->body.append(value, size);
  else req->chunkEnded = true;
  assert(req->body.size() < 4096);
  return ESP_OK;
}
esp_err_t httpd_resp_set_hdr(httpd_req_t* req, const char* name, const char* value) {
  assert(!credentialHeld);
  const std::string header(name);
  if (header == "Allow") req->allow = value;
  if (header == "Connection") req->connection = value;
  if (header == "Cache-Control") req->cache = value;
  if (header == "Content-Security-Policy") req->policy = value;
  if (header == "Set-Cookie") req->setCookie = value;
  if (header == "Retry-After") req->retry = value;
  if (header == "Location") req->location = value;
  return ESP_OK;
}

int httpd_req_recv(httpd_req_t* req, char* output, size_t size) {
  assert(!credentialHeld);
  if (req->rotateDuringRead) {
    ++credentialGeneration;
    req->rotateDuringRead = false;
  }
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
  } else if (scenario.find("mutation-") == 0) {
    poll(WifiState::Connected, 4);
    settled(kServing);
    if (scenario == "mutation-routes") mutationRoutes();
    else if (scenario == "mutation-denied") mutationDenied();
    else if (scenario == "mutation-jobs") mutationJobs();
    else if (scenario == "mutation-sparse") mutationSparse();
    else if (scenario == "mutation-enabled") mutationEnabled();
    else assert(false);
  } else if (scenario.find("rest-") == 0) {
    poll(WifiState::Connected, 4);
    settled(kServing);
    if (scenario == "rest-auth") restAuth();
    else if (scenario == "rest-schema") restSchema();
    else if (scenario == "rest-jobs") restJobs();
    else if (scenario == "rest-sparse") restSparse();
    else assert(false);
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
