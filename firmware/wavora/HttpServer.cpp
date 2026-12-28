#include "HttpServer.h"

#if defined(ARDUINO_ARCH_ESP32) && __has_include("arduino_secrets.h")
#include "arduino_secrets.h"
#endif

#if defined(ARDUINO_ARCH_ESP32) && defined(SECRET_SSID) && defined(SECRET_PASS)
#include <Arduino.h>
#include <WiFi.h>
#include <atomic>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <esp_http_server.h>
#include <esp_timer.h>
#include <freertos/queue.h>
#include <net/if.h>
#include <netinet/in.h>
#include <strings.h>
#include <sys/socket.h>

#include "BrowserAuth.h"
#include "BrowserPages.h"
#include "DashboardPage.h"
#include "DashboardScript.h"
#include "RestRead.h"
#include "RestWrite.h"
#include "WifiManager.h"

namespace wavora {
namespace {

constexpr uint32_t kPollMs = 100;
constexpr uint32_t kSupervisorStackBytes = 4096;
constexpr uint32_t kServerStackBytes = 6144;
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
web::Sessions sessions;
web::LoginLimit loginLimit;

struct Header {
  const char* text = nullptr;
  size_t size = 0;
  esp_err_t result = ESP_ERR_NOT_FOUND;
};

struct Wipe {
  void* data;
  size_t size;
  ~Wipe() { AdminAccess::clear(data, size); }
};

Header header(httpd_req_t* request, const char* name) {
  Header value;
  value.result = httpd_req_get_hdr_value_str_ptr(request, name, &value.text, &value.size);
  return value;
}

bool matches(Header value, const char* expected, bool insensitive = false) {
  return value.result == ESP_OK && value.size == std::strlen(expected) &&
         (insensitive ? strncasecmp(value.text, expected, value.size)
                      : std::memcmp(value.text, expected, value.size)) == 0;
}

bool allowedHost(httpd_req_t* request) {
  const auto host = header(request, "Host");
  return matches(host, "wavora.local", true) || matches(host, "wavora.local:80", true);
}

uint64_t timeMs() { return static_cast<uint64_t>(esp_timer_get_time()) / 1000; }

bool live(uint32_t generation) {
  return generation != 0 && generation == desiredGeneration.load();
}

constexpr char kJson[] = "application/json";
constexpr char kHtml[] = "text/html; charset=utf-8";
constexpr char kClearCookie[] = "wavora_session=; Path=/; HttpOnly; SameSite=Strict; Max-Age=0";

bool responseHeaders(httpd_req_t* request, const char* status, const char* type,
                     bool interactive = false, const char* cookie = nullptr) {
  httpd_resp_set_status(request, status);
  httpd_resp_set_type(request, type);
  return httpd_resp_set_hdr(request, "Connection", "close") == ESP_OK &&
         httpd_resp_set_hdr(request, "Cache-Control", "no-store") == ESP_OK &&
         httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff") == ESP_OK &&
         httpd_resp_set_hdr(request, "Referrer-Policy", "no-referrer") == ESP_OK &&
         httpd_resp_set_hdr(request, "Content-Security-Policy",
             interactive
             ? "default-src 'none'; script-src 'self'; style-src 'unsafe-inline'; connect-src 'self'; "
               "form-action 'self'; base-uri 'none'; frame-ancestors 'none'"
             : "default-src 'none'; style-src 'unsafe-inline'; frame-ancestors 'none'; base-uri 'none'") == ESP_OK &&
         (!cookie || httpd_resp_set_hdr(request, "Set-Cookie", cookie) == ESP_OK);
}

bool send(httpd_req_t* request, const char* status, const char* type, const char* body,
          const char* cookie = nullptr) {
  return responseHeaders(request, status, type, std::strcmp(type, kHtml) == 0 && body != web::kLockedPage, cookie) &&
         httpd_resp_sendstr(request, request->method == HTTP_HEAD ? "" : body) == ESP_OK;
}

esp_err_t reply(httpd_req_t* request, const char* status, const char* type, const char* body,
                const char* cookie = nullptr) {
  send(request, status, type, body, cookie);
  return ESP_FAIL;  // Always close: never reuse a socket with an unexpected unread body.
}

esp_err_t error(httpd_req_t* request, const char* status, const char* code) {
  char body[96];
  std::snprintf(body, sizeof(body), "{\"error\":{\"code\":\"%s\"}}\n", code);
  return reply(request, status, kJson, body);
}

bool validLength(httpd_req_t* request, bool required) {
  const auto length = header(request, "Content-Length");
  if (length.result == ESP_ERR_NOT_FOUND) return !required && request->content_len == 0;
  if (length.result != ESP_OK || length.size == 0 || length.size > 10) return false;
  size_t number = 0;
  for (size_t i = 0; i < length.size; ++i) {
    const char c = length.text[i];
    if (c < '0' || c > '9' || number > (SIZE_MAX - static_cast<unsigned>(c - '0')) / 10) return false;
    number = number * 10 + static_cast<unsigned>(c - '0');
  }
  return number == request->content_len && (required ? number > 0 : number == 0);
}

bool peerAddress(httpd_req_t* request, uint32_t& address) {
  sockaddr_storage peer{};
  socklen_t length = sizeof(peer);
  const int fd = httpd_req_to_sockfd(request);
  if (fd < 0 || getpeername(fd, reinterpret_cast<sockaddr*>(&peer), &length) != 0) return false;
  if (peer.ss_family == AF_INET && length >= sizeof(sockaddr_in)) {
    sockaddr_in ipv4{};
    std::memcpy(&ipv4, &peer, sizeof(ipv4));
    address = ipv4.sin_addr.s_addr;
    return true;
  }
  if (peer.ss_family == AF_INET6 && length >= sizeof(sockaddr_in6)) {
    sockaddr_in6 ipv6{};
    std::memcpy(&ipv6, &peer, sizeof(ipv6));
    if (IN6_IS_ADDR_V4MAPPED(&ipv6.sin6_addr)) {
      std::memcpy(&address, ipv6.sin6_addr.s6_addr + 12, sizeof(address));
      return true;
    }
  }
  return false;
}

esp_err_t login(httpd_req_t* request, uint32_t generation) {
  if (!matches(header(request, "Content-Type"), "application/json", true) ||
      header(request, "Content-Encoding").result != ESP_ERR_NOT_FOUND) {
    return error(request, "415 Unsupported Media Type", "content_type");
  }
  if (request->content_len > web::kLoginBodyMax) {
    return error(request, "413 Payload Too Large", "body_too_large");
  }
  uint32_t peer;
  if (!peerAddress(request, peer)) return ESP_FAIL;
  if (!loginLimit.admit(peer, timeMs())) {
    httpd_resp_set_hdr(request, "Retry-After", "60");
    return error(request, "429 Too Many Requests", "rate_limited");
  }
  web::Login loginInput{};
  const Wipe loginWipe{&loginInput, sizeof(loginInput)};
  {
    char body[web::kLoginBodyMax];
    const Wipe bodyWipe{body, sizeof(body)};
    const auto start = timeMs();
    size_t read = 0;
    while (read < request->content_len) {
      const auto remaining = request->content_len - read;
      const int count = httpd_req_recv(request, body + read, remaining);
      if (count == HTTPD_SOCK_ERR_TIMEOUT || (count > 0 && timeMs() - start >= 2000)) {
        return error(request, "408 Request Timeout", "request_timeout");
      }
      if (count <= 0 || static_cast<size_t>(count) > remaining) return ESP_FAIL;
      read += static_cast<size_t>(count);
    }
    if (!web::parseLogin(body, read, loginInput)) return error(request, "400 Bad Request", "invalid_json");
  }
  if (!live(generation)) return ESP_FAIL;

  web::Token session{};
  const Wipe sessionWipe{&session, sizeof(session)};
  enum class Decision { Busy, Denied, Full, Issued, Unavailable };
  Decision decision = Decision::Busy;
  {
    AdminAccess access;
    if (access) {
      const uint64_t now = timeMs();
      const auto result = access.verify(loginInput.key);
      sessions.refresh(now, access.generation(), generation);
      if (result.state != admin::CredentialState::Valid || result.result == admin::Result::CryptoFailure) {
        decision = Decision::Unavailable;
      } else if (!loginInput.admin || result.result != admin::Result::Verified) {
        decision = Decision::Denied;
      } else if (live(generation)) {
        const auto issued = sessions.issue(now, access, session);
        decision = issued == web::Sessions::Issue::Ok ? Decision::Issued :
                   issued == web::Sessions::Issue::Full ? Decision::Full : Decision::Unavailable;
      }
    }
  }
  AdminAccess::clear(&loginInput, sizeof(loginInput));
  if (!live(generation)) {
    if (decision == Decision::Issued) sessions.revoke(session);
    return ESP_FAIL;
  }
  if (decision == Decision::Denied) return error(request, "401 Unauthorized", "invalid_credentials");
  if (decision == Decision::Full) return error(request, "409 Conflict", "session_capacity");
  if (decision != Decision::Issued) return error(request, "503 Service Unavailable", "auth_unavailable");

  char encoded[web::kTokenHex + 1], cookie[160];
  const Wipe encodedWipe{encoded, sizeof(encoded)}, cookieWipe{cookie, sizeof(cookie)};
  web::encodeToken(session, encoded);
  const int written = std::snprintf(cookie, sizeof(cookie),
      "%s=%s; Path=/; HttpOnly; SameSite=Strict; Max-Age=%" PRIu64,
      web::kCookieName, encoded, web::kSessionLifetimeSeconds);
  if (written < 0 || static_cast<size_t>(written) >= sizeof(cookie)) {
    sessions.revoke(session);
    return error(request, "503 Service Unavailable", "auth_unavailable");
  }
  if (!send(request, "200 OK", kJson, "{\"authenticated\":true}\n", cookie)) sessions.revoke(session);
  return ESP_FAIL;
}

enum class Route { Root, Script, DashboardScript, Session, Health, Devices, State, Scenes, Jobs, Job, Unknown };
constexpr char kJobsPath[] = "/api/v1/jobs";
constexpr size_t kJobsPathLength = sizeof(kJobsPath) - 1;

Route classify(const char* uri) {
  if (std::strcmp(uri, "/") == 0) return Route::Root;
  if (std::strcmp(uri, "/auth.js") == 0) return Route::Script;
  if (std::strcmp(uri, "/dashboard.js") == 0) return Route::DashboardScript;
  if (std::strcmp(uri, "/api/v1/session") == 0) return Route::Session;
  if (std::strcmp(uri, "/api/v1/health") == 0) return Route::Health;
  if (std::strcmp(uri, "/api/v1/devices") == 0) return Route::Devices;
  if (std::strcmp(uri, "/api/v1/state") == 0) return Route::State;
  if (std::strcmp(uri, "/api/v1/scenes") == 0) return Route::Scenes;
  if (std::strncmp(uri, kJobsPath, kJobsPathLength) == 0) {
    if (uri[kJobsPathLength] == '\0') return Route::Jobs;
    if (uri[kJobsPathLength] == '/') return Route::Job;
  }
  return Route::Unknown;
}

struct RestStream {
  httpd_req_t* request;
  uint32_t generation;
  bool started;
};

bool sendRestChunk(void* context, const char* data, size_t size) {
  auto& stream = *static_cast<RestStream*>(context);
  if (!live(stream.generation)) return false;
  if (!stream.started) {
    if (!responseHeaders(stream.request, "200 OK", kJson)) return false;
    stream.started = true;
  }
  return httpd_resp_send_chunk(stream.request, data, size) == ESP_OK;
}

// Called only after the credential lease ends. The worker methods copy under
// their own short lock and return before the writer can perform any socket I/O.
esp_err_t readRest(httpd_req_t* request, Route route, uint32_t generation) {
  auto* worker = static_cast<LightingWorker*>(request->user_ctx);
  if (!worker) return error(request, "503 Service Unavailable", "worker_unavailable");
  RestStream stream{request, generation, false};
  web::JsonWriter json(sendRestChunk, &stream);
  switch (route) {
    case Route::Devices: web::writeDevices(json, worker->readLighting()); break;
    case Route::Scenes: web::writeScenes(json); break;
    case Route::State: web::writeLighting(json, worker->readLighting()); break;
    case Route::Jobs: web::writeJobs(json, worker->readHttpJobs()); break;
    case Route::Job: {
      HttpJobId id{};
      if (!web::parseJobId(request->uri + kJobsPathLength + 1, id)) {
        return error(request, "400 Bad Request", "invalid_job_id");
      }
      HttpJobView view;
      const auto status = worker->lookupHttp(id, view);
      if (!live(generation)) return ESP_FAIL;
      if (status == HttpJobState::Unknown) return error(request, "404 Not Found", "job_unavailable");
      if (status == HttpJobState::Expired) return error(request, "410 Gone", "job_expired");
      web::writeJob(json, id, status, view.result);
      break;
    }
    default: return ESP_FAIL;
  }
  json.finish();
  return ESP_FAIL;  // Close on both completed and interrupted responses.
}

esp_err_t readOrLogout(httpd_req_t* request, Route route, uint32_t generation) {
  web::Token token{}, csrf{};
  const Wipe tokenWipe{&token, sizeof(token)}, csrfWipe{&csrf, sizeof(csrf)};
  const auto cookie = header(request, "Cookie");
  const bool hasToken = cookie.result == ESP_OK && web::sessionCookie(cookie.text, cookie.size, token);
  if (route != Route::Root && !hasToken) return error(request, "401 Unauthorized", "session_required");
  const bool logout = request->method == HTTP_DELETE;
  const auto csrfHeader = logout ? header(request, "X-CSRF-Token") : Header{};
  const bool hasCsrf = csrfHeader.result == ESP_OK && web::decodeToken(csrfHeader.text, csrfHeader.size, csrf);
  bool available = false, authorized = false, loggedOut = false;
  {
    AdminAccess access;
    if (access && live(generation)) {
      available = access.available();
      const auto now = timeMs();
      sessions.refresh(now, access.generation(), generation);
      if (available && hasToken) {
        if (logout) {
          // A failed CSRF check must not refresh idle expiry.
          authorized = sessions.contains(token);
          loggedOut = authorized && hasCsrf && sessions.logout(token, csrf);
        } else {
          authorized = sessions.authorize(token, now, route == Route::Session ? &csrf : nullptr);
        }
      }
    }
  }
  if (!live(generation)) return ESP_FAIL;
  if (route == Route::Root) {
    const char* page = !available ? web::kLockedPage : authorized ? web::kDashboardPage : web::kLoginPage;
    return reply(request, "200 OK", kHtml, page);
  }
  if (logout) {
    if (loggedOut) return reply(request, "200 OK", kJson, "{\"authenticated\":false}\n", kClearCookie);
    return !authorized ? error(request, "401 Unauthorized", "session_required")
                       : error(request, "403 Forbidden", "logout_denied");
  }
  if (!authorized) return error(request, "401 Unauthorized", "session_required");
  if (route == Route::Health) {
    return reply(request, "200 OK", kJson, "{\"status\":\"ok\",\"lightingControl\":\"serial-and-http\"}\n");
  }
  if (route != Route::Session) return readRest(request, route, generation);
  char encoded[web::kTokenHex + 1], body[128];
  const Wipe encodedWipe{encoded, sizeof(encoded)}, bodyWipe{body, sizeof(body)};
  web::encodeToken(csrf, encoded);
  std::snprintf(body, sizeof(body), "{\"authenticated\":true,\"csrfToken\":\"%s\"}\n", encoded);
  return reply(request, "200 OK", kJson, body);
}

esp_err_t mutate(httpd_req_t* request, web::MutationRoute route, uint32_t generation) {
  web::Token token{}, csrf{};
  const Wipe tokenWipe{&token, sizeof(token)}, csrfWipe{&csrf, sizeof(csrf)};
  const auto cookie = header(request, "Cookie");
  if (cookie.result != ESP_OK || !web::sessionCookie(cookie.text, cookie.size, token)) {
    return error(request, "401 Unauthorized", "session_required");
  }
  if (!matches(header(request, "Content-Type"), "application/json", true) ||
      header(request, "Content-Encoding").result != ESP_ERR_NOT_FOUND) {
    return error(request, "415 Unsupported Media Type", "content_type");
  }
  if (request->content_len > web::kMutationBodyMax) {
    return error(request, "413 Payload Too Large", "body_too_large");
  }
  SubmissionKey key;
  const auto keyHeader = header(request, "Idempotency-Key");
  if (keyHeader.result != ESP_OK || !web::parseSubmissionKey(keyHeader.text, keyHeader.size, key)) {
    return error(request, "400 Bad Request", "invalid_submission_key");
  }
  const auto csrfHeader = header(request, "X-CSRF-Token");
  const bool hasCsrf = csrfHeader.result == ESP_OK && web::decodeToken(csrfHeader.text, csrfHeader.size, csrf);
  LightingRequest command;
  {
    char body[web::kMutationBodyMax];
    const uint64_t start = timeMs();
    size_t read = 0;
    while (read < request->content_len) {
      if (!live(generation)) return ESP_FAIL;
      const auto remaining = request->content_len - read;
      const int count = httpd_req_recv(request, body + read, remaining);
      if (count == HTTPD_SOCK_ERR_TIMEOUT || (count > 0 && timeMs() - start >= 2000)) {
        return error(request, "408 Request Timeout", "request_timeout");
      }
      if (count <= 0 || static_cast<size_t>(count) > remaining) return ESP_FAIL;
      read += static_cast<size_t>(count);
    }
    if (!web::parseMutation(route, body, read, command)) return error(request, "400 Bad Request", "invalid_request");
  }

  bool authenticated = false, authorized = false;
  WorkerHttpAdmission admission{false, {AdmissionStatus::InvalidRequest, {}}};
  {
    // Rotation takes this same lease. Validate the latest session generation
    // after receiving the body and hold the lease across the queue insertion.
    // The RF worker never takes the credential mutex or performs socket I/O.
    AdminAccess access;
    if (access && live(generation)) {
      const auto available = access.available();
      const auto now = timeMs();
      sessions.refresh(now, access.generation(), generation);
      authenticated = available && sessions.contains(token);
      authorized = authenticated && hasCsrf && sessions.authorizeWrite(token, csrf, now);
      auto* worker = static_cast<LightingWorker*>(request->user_ctx);
      if (authorized && worker && live(generation)) admission = worker->submitHttp(command, key);
    }
  }
  if (!live(generation)) return ESP_FAIL;
  if (!authenticated) return error(request, "401 Unauthorized", "session_required");
  if (!authorized) return error(request, "403 Forbidden", "invalid_csrf");
  if (!admission.available) return error(request, "503 Service Unavailable", "worker_unavailable");
  const auto& job = admission.job;
  if (job.conflict) return error(request, "409 Conflict", "submission_key_conflict");
  if (job.status == AdmissionStatus::QueueFull) return error(request, "503 Service Unavailable", "queue_full");
  if (job.status == AdmissionStatus::IdExhausted) {
    return error(request, "503 Service Unavailable", "request_ids_unavailable");
  }
  if (job.status != AdmissionStatus::Accepted) return error(request, "400 Bad Request", "invalid_request");

  constexpr char kLocationPrefix[] = "/api/v1/jobs/";
  char id[web::kJobIdLength + 1], location[sizeof(kLocationPrefix) + web::kJobIdLength], body[80];
  web::encodeJobId(job.id, id);
  std::memcpy(location, kLocationPrefix, sizeof(kLocationPrefix) - 1);
  std::memcpy(location + sizeof(kLocationPrefix) - 1, id, sizeof(id));
  const bool duplicate = job.existing != HttpJobState::Unknown;
  std::snprintf(body, sizeof(body), "{\"id\":\"%s\",\"status\":\"%s\"}\n", id,
                web::jobStateName(duplicate ? job.existing : HttpJobState::Pending));
  if (httpd_resp_set_hdr(request, "Location", location) != ESP_OK) return ESP_FAIL;
  return reply(request, duplicate ? "200 OK" : "202 Accepted", kJson, body);
}

esp_err_t handleRequest(httpd_req_t* request) {
  const auto generation = servingGeneration.load();
  if (!live(generation)) return ESP_FAIL;
  if (!allowedHost(request)) return error(request, "400 Bad Request", "invalid_host");
  const auto route = classify(request->uri);
  const auto mutation = route == Route::Unknown ? web::mutationRoute(request->uri) : web::MutationRoute{};
  const bool mutationPath = mutation.kind != web::MutationKind::None;
  const bool loginRequest = route == Route::Session && request->method == HTTP_POST;
  const bool logout = route == Route::Session && request->method == HTTP_DELETE;
  const bool mutationRequest = mutationPath && request->method == HTTP_POST;
  if (header(request, "Transfer-Encoding").result != ESP_ERR_NOT_FOUND ||
      header(request, "Expect").result != ESP_ERR_NOT_FOUND ||
      !validLength(request, loginRequest || mutationRequest)) {
    return error(request, "400 Bad Request", "invalid_framing");
  }
  if (route == Route::Unknown && !mutationPath) return error(request, "404 Not Found", "not_found");
  if (!loginRequest && !logout && !mutationRequest && (mutationPath || request->method != HTTP_GET)) {
    httpd_resp_set_hdr(request, "Allow", route == Route::Session ? "GET, POST, DELETE" : mutationPath ? "POST" : "GET");
    return error(request, "405 Method Not Allowed", "method_not_allowed");
  }
  if ((loginRequest || logout || mutationRequest) && !matches(header(request, "Origin"), web::kOrigin)) {
    return error(request, "403 Forbidden", "invalid_origin");
  }
  if (loginRequest) return login(request, generation);
  if (mutationRequest) return mutate(request, mutation, generation);
  if (route == Route::Script) return reply(request, "200 OK", "text/javascript; charset=utf-8", web::kScript);
  if (route == Route::DashboardScript) {
    return reply(request, "200 OK", "text/javascript; charset=utf-8", web::kDashboardScript);
  }
  return readOrLogout(request, route, generation);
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
  config.max_uri_handlers = 3;  // Grouped GET/POST routing and one exact DELETE.
  config.max_uri_len = 128;
  config.max_req_hdr_len = 1024;
  config.max_resp_headers = 8;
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

void supervise(void* worker) {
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
    route.user_ctx = worker;
    httpd_uri_t post = route;
    post.uri = "/api/v1/*";
    post.method = HTTP_POST;
    httpd_uri_t remove = post;
    remove.uri = "/api/v1/session";
    remove.method = HTTP_DELETE;
    if (httpd_register_uri_handler(listener, &route) != ESP_OK ||
        httpd_register_uri_handler(listener, &post) != ESP_OK ||
        httpd_register_uri_handler(listener, &remove) != ESP_OK ||
        httpd_register_err_handler(listener, HTTPD_405_METHOD_NOT_ALLOWED, rejectMethod) != ESP_OK) {
      if (stopListener(listener)) state.store(HttpServerState::StartFailed);
      continue;
    }
    if (target.generation == desiredGeneration.load()) {
      servingGeneration.store(target.generation);
      state.store(HttpServerState::Serving);
    } else if (stopListener(listener)) {
      state.store(HttpServerState::WaitingForStation);
    }
  }
}

}  // namespace

void pollHttpServer(const WifiManager& wifi, LightingWorker& worker) {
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
        xTaskCreatePinnedToCore(supervise, "wavora-http", kSupervisorStackBytes, &worker, 1, nullptr,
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
void pollHttpServer(const WifiManager&, LightingWorker&) {}
HttpServerState httpServerState() { return HttpServerState::WaitingForStation; }
}  // namespace wavora
#endif
