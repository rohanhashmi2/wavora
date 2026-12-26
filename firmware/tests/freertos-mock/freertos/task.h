#pragma once
#include "FreeRTOS.h"

using TaskHandle_t = mock_rtos::Task*;
inline BaseType_t xTaskCreatePinnedToCore(void (*entry)(void*), const char*, uint32_t stack,
                                        void* context, UBaseType_t priority, TaskHandle_t* handle,
                                        BaseType_t core) {
  auto& task = mock_rtos::task();
  assert(stack == 8192 && priority == 1 && core == 0);
  if (task.failCreate) return 0;
  assert(!task.thread.joinable());
  *handle = &task;
  task.thread = std::thread([&task, entry, context] {
    try {
      {
        std::unique_lock<std::mutex> lock(task.mutex);
        task.cv.wait(lock, [&] { return task.permitted || task.stop; });
        if (task.stop) return;
      }
      entry(context);
      assert(false && "worker task must not return");
    } catch (const mock_rtos::Stop&) {
    }
  });
  return pdPASS;
}

inline void xTaskNotifyGive(TaskHandle_t task) {
  std::lock_guard<std::mutex> lock(task->mutex);
  ++task->credits;
}

inline uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t timeout) {
  assert(clear == pdTRUE && timeout == portMAX_DELAY);
  auto& task = mock_rtos::task();
  std::unique_lock<std::mutex> lock(task.mutex);
  if (task.credits == 0) {
    task.permitted = false;
    task.waiting = true;
    task.cv.notify_all();
    task.cv.wait(lock, [&] { return task.permitted || task.stop; });
  }
  if (task.stop) throw mock_rtos::Stop{};
  const auto credits = task.credits;
  task.credits = 0;
  return credits;
}

inline UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t task) {
  assert(task == nullptr);
  return 4096;
}
