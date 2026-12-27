#include "BrowserAuth.h"

#if defined(ARDUINO_ARCH_ESP32) && __has_include("arduino_secrets.h")
#include "arduino_secrets.h"
#endif

#if defined(ARDUINO_ARCH_ESP32) && defined(SECRET_SSID) && defined(SECRET_PASS)
#include <cstring>

namespace wavora {
namespace web {
namespace {

constexpr uint64_t kIdleMs = UINT64_C(7) * 24 * 60 * 60 * 1000;
constexpr uint64_t kLifetimeMs = kSessionLifetimeSeconds * UINT64_C(1000);
constexpr uint64_t kWindowMs = 60 * 1000;

int hexDigit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

bool same(const char* text, size_t size, const char* expected) {
  return size == std::strlen(expected) && std::memcmp(text, expected, size) == 0;
}

struct Json {
  const char* cursor;
  const char* end;

  void space() {
    while (cursor != end && (*cursor == ' ' || *cursor == '\t' || *cursor == '\n' || *cursor == '\r')) {
      ++cursor;
    }
  }
  bool take(char c) {
    space();
    if (cursor == end || *cursor != c) return false;
    ++cursor;
    return true;
  }
  // This schema accepts canonical unescaped ASCII strings only.
  bool string(const char*& start, size_t& size) {
    if (!take('"')) return false;
    start = cursor;
    while (cursor != end && *cursor != '"') {
      if (*cursor < ' ' || *cursor > '~' || *cursor == '\\') return false;
      ++cursor;
    }
    size = static_cast<size_t>(cursor - start);
    if (cursor == end) return false;
    ++cursor;
    return true;
  }
};

}  // namespace

bool decodeToken(const char* text, size_t size, Token& token) {
  AdminAccess::clear(&token, sizeof(token));
  if (size != kTokenHex) return false;
  for (size_t i = 0; i < kTokenBytes; ++i) {
    const int high = hexDigit(text[2 * i]), low = hexDigit(text[2 * i + 1]);
    if (high < 0 || low < 0) {
      AdminAccess::clear(&token, sizeof(token));
      return false;
    }
    token.bytes[i] = static_cast<uint8_t>((high << 4) | low);
  }
  return true;
}

void encodeToken(const Token& token, char (&output)[kTokenHex + 1]) {
  constexpr char kHex[] = "0123456789abcdef";
  for (size_t i = 0; i < kTokenBytes; ++i) {
    output[2 * i] = kHex[token.bytes[i] >> 4];
    output[2 * i + 1] = kHex[token.bytes[i] & 15];
  }
  output[kTokenHex] = '\0';
}

bool parseLogin(const char* body, size_t size, Login& login) {
  AdminAccess::clear(&login, sizeof(login));
  if (size > kLoginBodyMax) return false;
  Json json{body, body + size};
  if (!json.take('{')) return false;
  bool user = false, password = false;
  const char* key = nullptr;
  size_t keySize = 0;
  for (int field = 0; field < 2; ++field) {
    const char* name;
    const char* value;
    size_t nameSize, valueSize;
    if ((field && !json.take(',')) || !json.string(name, nameSize) ||
        !json.take(':') || !json.string(value, valueSize)) return false;
    if (!user && same(name, nameSize, "username") && valueSize <= 32) {
      user = true;
      login.admin = same(value, valueSize, admin::kUsername);
    } else if (!password && same(name, nameSize, "password") && valueSize <= kTokenHex) {
      password = true;
      key = value;
      keySize = valueSize;
    } else {
      return false;
    }
  }
  if (!user || !password || !json.take('}')) return false;
  json.space();
  if (json.cursor != json.end) return false;
  Token decoded{};
  // Wrong credentials of valid JSON shape use the same generic denial.
  const bool validKey = decodeToken(key, keySize, decoded);
  static_assert(sizeof(login.key) == sizeof(decoded.bytes), "Access key width");
  std::memcpy(login.key, decoded.bytes, sizeof(login.key));
  AdminAccess::clear(&decoded, sizeof(decoded));
  login.admin = login.admin && validKey;
  return true;
}

bool sessionCookie(const char* text, size_t size, Token& token) {
  bool found = false;
  const char* value = nullptr;
  size_t valueSize = 0;
  while (size) {
    const auto* separator = static_cast<const char*>(std::memchr(text, ';', size));
    const auto length = separator ? static_cast<size_t>(separator - text) : size;
    const char* field = text;
    const char* end = field + length;
    while (field < end && (*field == ' ' || *field == '\t')) ++field;
    const auto* equals = static_cast<const char*>(std::memchr(field, '=', end - field));
    if (equals && same(field, equals - field, kCookieName)) {
      if (found) return false;
      found = true;
      value = equals + 1;
      valueSize = static_cast<size_t>(end - value);
    }
    if (!separator) break;
    text = separator + 1;
    size -= length + 1;
  }
  return found && decodeToken(value, valueSize, token);
}

void Sessions::refresh(uint64_t now, uint64_t credentialGeneration, uint32_t stationGeneration) {
  for (auto& entry : entries_) {
    if (credential_ != credentialGeneration || station_ != stationGeneration ||
        (entry.used && (now - entry.seen >= kIdleMs || now - entry.created >= kLifetimeMs))) {
      AdminAccess::clear(&entry, sizeof(entry));
    }
  }
  credential_ = credentialGeneration;
  station_ = stationGeneration;
}

Sessions::Entry* Sessions::find(Token const& token) {
  for (auto& entry : entries_) {
    if (entry.used && AdminAccess::equal(entry.token.bytes, token.bytes, kTokenBytes)) return &entry;
  }
  return nullptr;
}

bool Sessions::used(Token const& token) const {
  for (const auto& entry : entries_) {
    if (entry.used && (AdminAccess::equal(entry.token.bytes, token.bytes, kTokenBytes) ||
                       AdminAccess::equal(entry.csrf.bytes, token.bytes, kTokenBytes))) return true;
  }
  return false;
}

Sessions::Issue Sessions::issue(uint64_t now, const AdminAccess& access, Token& token) {
  for (auto& entry : entries_) {
    if (entry.used) continue;
    if (!access.random(token.bytes, sizeof(token.bytes)) || used(token) ||
        !access.random(entry.csrf.bytes, sizeof(entry.csrf.bytes)) || used(entry.csrf) ||
        AdminAccess::equal(token.bytes, entry.csrf.bytes, kTokenBytes)) {
      AdminAccess::clear(&entry, sizeof(entry));
      AdminAccess::clear(&token, sizeof(token));
      return Issue::Unavailable;
    }
    entry.token = token;
    entry.created = entry.seen = now;
    entry.used = true;
    return Issue::Ok;
  }
  return Issue::Full;
}

bool Sessions::authorize(Token const& token, uint64_t now, Token* csrf) {
  auto* entry = find(token);
  if (!entry) return false;
  entry->seen = now;
  if (csrf) *csrf = entry->csrf;
  return true;
}

bool Sessions::authorizeWrite(Token const& token, Token const& csrf, uint64_t now) {
  auto* entry = find(token);
  if (!entry || !AdminAccess::equal(entry->csrf.bytes, csrf.bytes, kTokenBytes)) return false;
  entry->seen = now;
  return true;
}

bool Sessions::logout(Token const& token, Token const& csrf) {
  auto* entry = find(token);
  if (!entry || !AdminAccess::equal(entry->csrf.bytes, csrf.bytes, kTokenBytes)) return false;
  AdminAccess::clear(entry, sizeof(*entry));
  return true;
}

void Sessions::revoke(Token const& token) {
  if (auto* entry = find(token)) AdminAccess::clear(entry, sizeof(*entry));
}

bool LoginLimit::admit(uint32_t source, uint64_t now) {
  if (now - device_.start >= kWindowMs) device_ = {now, 0, 0};
  if (device_.count >= 12) return false;
  Window* vacant = nullptr;
  for (auto& window : sources_) {
    if (!window.count || now - window.start >= kWindowMs) {
      if (!vacant) vacant = &window;
    } else if (window.source == source) {
      if (window.count >= 4) return false;
      ++window.count;
      ++device_.count;
      return true;
    }
  }
  if (!vacant) return false;
  *vacant = {now, source, 1};
  ++device_.count;
  return true;
}

}  // namespace web
}  // namespace wavora
#endif
