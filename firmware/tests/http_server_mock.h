#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <net/if.h>
#include <string>

namespace mock {
extern uint64_t now;
extern std::string interfaceName;
}

inline uint32_t millis() { return static_cast<uint32_t>(mock::now); }
inline void delay(unsigned long) {}
inline int64_t esp_timer_get_time() { return static_cast<int64_t>(mock::now) * 1000; }
inline int xPortGetCoreID() { return 1; }
struct MockWifi {
  struct Station {
    std::string impl_name() const { return mock::interfaceName; }
  } STA;
};
extern MockWifi WiFi;

struct StaticQueue_t {};
using QueueHandle_t = StaticQueue_t*;
constexpr int pdTRUE = 1, pdPASS = 1;
constexpr uint32_t portMAX_DELAY = UINT32_MAX;
QueueHandle_t xQueueCreateStatic(size_t, size_t, uint8_t*, StaticQueue_t*);
int xQueueOverwrite(QueueHandle_t, const void*);
int xQueueReceive(QueueHandle_t, void*, uint32_t);
int xTaskCreatePinnedToCore(void (*)(void*), const char*, uint32_t, void*, int, void*, int);

using esp_err_t = int;
constexpr int ESP_OK = 0, ESP_FAIL = -1, ESP_ERR_NOT_FOUND = 0x105, HTTPD_SOCK_ERR_TIMEOUT = -3;
enum httpd_method_t { HTTP_GET, HTTP_POST, HTTP_HEAD, HTTP_OPTIONS, HTTP_DELETE };
enum httpd_err_code_t { HTTPD_405_METHOD_NOT_ALLOWED };
using httpd_handle_t = void*;
struct httpd_req_t {
  int method = HTTP_GET;
  const char* uri = "/";
  void* user_ctx = nullptr;
  size_t content_len = 0;
  const char* host = "wavora.local";
  const char* transfer = nullptr;
  const char* origin = nullptr;
  const char* length = nullptr;
  const char* media = nullptr;
  const char* cookie = nullptr;
  const char* csrf = nullptr;
  const char* submissionKey = nullptr;
  const char* expect = nullptr;
  const char* encoding = nullptr;
  uint32_t peer = 1;
  bool failSend = false;
  bool recvTimeout = false;
  bool rotateDuringRead = false;
  bool chunkEnded = false;
  size_t chunkCalls = 0;
  std::string input, setCookie, retry, location;
  std::string status, type, body, allow, connection, cache, policy;
};
struct httpd_uri_t {
  const char* uri;
  httpd_method_t method;
  esp_err_t (*handler)(httpd_req_t*);
  void* user_ctx;
};
struct httpd_config_t {
  struct ifreq* if_name;
  int core_id, stack_size, server_port, max_open_sockets, backlog_conn, max_uri_handlers,
      max_uri_len, max_req_hdr_len, max_resp_headers, recv_wait_timeout, send_wait_timeout;
  bool lru_purge_enable;
  bool (*uri_match_fn)(const char*, const char*, size_t);
};
#define HTTPD_DEFAULT_CONFIG() httpd_config_t{}

bool httpd_uri_match_wildcard(const char*, const char*, size_t);
esp_err_t httpd_start(httpd_handle_t*, const httpd_config_t*);
esp_err_t httpd_stop(httpd_handle_t);
esp_err_t httpd_register_uri_handler(httpd_handle_t, const httpd_uri_t*);
esp_err_t httpd_register_err_handler(httpd_handle_t, httpd_err_code_t,
                                    esp_err_t (*)(httpd_req_t*, httpd_err_code_t));
esp_err_t httpd_req_get_hdr_value_str_ptr(httpd_req_t*, const char*, const char**, size_t*);
int httpd_req_to_sockfd(httpd_req_t*);
int httpd_req_recv(httpd_req_t*, char*, size_t);
esp_err_t httpd_resp_set_status(httpd_req_t*, const char*);
esp_err_t httpd_resp_set_type(httpd_req_t*, const char*);
esp_err_t httpd_resp_set_hdr(httpd_req_t*, const char*, const char*);
esp_err_t httpd_resp_sendstr(httpd_req_t*, const char*);
esp_err_t httpd_resp_send_chunk(httpd_req_t*, const char*, size_t);
