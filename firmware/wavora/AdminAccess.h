#pragma once

#include "AdminCredentials.h"

namespace wavora {

// Task-only lease shared with the USB credential worker. Release before socket I/O.
class AdminAccess {
 public:
  AdminAccess();
  ~AdminAccess();
  AdminAccess(const AdminAccess&) = delete;
  AdminAccess& operator=(const AdminAccess&) = delete;
  explicit operator bool() const { return locked_; }

  bool available() const;
  admin::Outcome verify(const uint8_t* key) const;
  uint64_t generation() const;
  bool random(uint8_t* output, size_t size) const;
  static bool equal(const uint8_t* a, const uint8_t* b, size_t size);
  static void clear(void* bytes, size_t size);

 private:
  bool locked_;
};

}  // namespace wavora
