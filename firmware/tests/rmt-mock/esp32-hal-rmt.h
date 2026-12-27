#pragma once

#include <stddef.h>
#include <stdint.h>

#include "Arduino.h"

typedef enum { RMT_RX_MODE = 0, RMT_TX_MODE = 1 } rmt_ch_dir_t;
typedef enum {
  RMT_MEM_NUM_BLOCKS_1 = 1,
  RMT_MEM_NUM_BLOCKS_2 = 2,
  RMT_MEM_NUM_BLOCKS_3 = 3
} rmt_reserve_memsize_t;
typedef union {
  struct {
    uint32_t duration0 : 15;
    uint32_t level0 : 1;
    uint32_t duration1 : 15;
    uint32_t level1 : 1;
  };
  uint32_t val;
} rmt_data_t;

inline bool rmtInit(int pin, rmt_ch_dir_t, rmt_reserve_memsize_t, uint32_t) {
  return pin == 4;
}
inline bool rmtSetEOT(int pin, uint8_t) { return pin == 4; }
inline bool rmtWrite(int pin, rmt_data_t* data, size_t count, uint32_t timeout_ms) {
  if (pin != 4 || data == nullptr || count == 0 || timeout_ms == 0 || timeout_ms == 0xFFFFFFFFu) {
    return false;
  }
  for (size_t i = 0; i < count; ++i) {
    digitalWrite(pin, data[i].level0 ? HIGH : LOW);
    delayMicroseconds(data[i].duration0);
    digitalWrite(pin, data[i].level1 ? HIGH : LOW);
    delayMicroseconds(data[i].duration1);
  }
  return true;
}
inline bool rmtTransmitCompleted(int pin) { return pin == 4; }
inline bool rmtDeinit(int pin) { return pin == 4; }
