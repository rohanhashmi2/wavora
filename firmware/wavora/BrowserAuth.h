#pragma once

#include "AdminAccess.h"

namespace wavora {
namespace web {

constexpr size_t kTokenBytes = 32;
constexpr size_t kTokenHex = 2 * kTokenBytes;
constexpr size_t kLoginBodyMax = 128;
constexpr uint64_t kSessionLifetimeSeconds = UINT64_C(30) * 24 * 60 * 60;
constexpr char kCookieName[] = "wavora_session";
constexpr char kOrigin[] = "http://wavora.local";

struct Token { uint8_t bytes[kTokenBytes]; };
struct Login {
  bool admin;
  uint8_t key[admin::kAccessKeyBytes];
};

bool parseLogin(const char* body, size_t size, Login& login);
bool decodeToken(const char* text, size_t size, Token& token);
void encodeToken(const Token& token, char (&output)[kTokenHex + 1]);
bool sessionCookie(const char* text, size_t size, Token& token);

class Sessions {
 public:
  enum class Issue { Ok, Full, Unavailable };
  void refresh(uint64_t now, uint64_t credentialGeneration, uint32_t stationGeneration);
  Issue issue(uint64_t now, const AdminAccess& access, Token& token);
  bool contains(Token const& token) { return find(token) != nullptr; }
  bool authorize(Token const& token, uint64_t now, Token* csrf);
  bool authorizeWrite(Token const& token, Token const& csrf, uint64_t now);
  bool logout(Token const& token, Token const& csrf);
  void revoke(Token const& token);

 private:
  struct Entry {
    bool used;
    Token token, csrf;
    uint64_t created, seen;
  };
  Entry* find(Token const& token);
  bool used(Token const& token) const;
  Entry entries_[4]{};
  uint64_t credential_{};
  uint32_t station_{};
};

class LoginLimit {
 public:
  bool admit(uint32_t source, uint64_t now);

 private:
  struct Window {
    uint64_t start;
    uint32_t source;
    unsigned count;
  };
  Window device_{}, sources_[8]{};
};

}  // namespace web
}  // namespace wavora
