#pragma once
#include "FreeRTOS.h"

using StaticSemaphore_t = std::mutex;
using SemaphoreHandle_t = StaticSemaphore_t*;
inline SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t* storage) {
  return mock_rtos::task().failMutex ? nullptr : storage;
}
inline void xSemaphoreTake(SemaphoreHandle_t mutex, TickType_t timeout) {
  assert(timeout == portMAX_DELAY);
  mutex->lock();
}
inline void xSemaphoreGive(SemaphoreHandle_t mutex) { mutex->unlock(); }
