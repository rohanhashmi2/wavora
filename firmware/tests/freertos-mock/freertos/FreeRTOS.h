#pragma once

#include <cassert>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>

using BaseType_t = int;
using UBaseType_t = unsigned int;
using TickType_t = uint32_t;
constexpr BaseType_t pdTRUE = 1, pdPASS = 1, tskNO_AFFINITY = -1;
constexpr TickType_t portMAX_DELAY = UINT32_MAX;
#define configNUMBER_OF_CORES 2

inline BaseType_t xPortGetCoreID() { return 1; }

namespace mock_rtos {

// Run the actual production task until it blocks; the driver chooses when to
// advance it. The notification credit still behaves as a counting semaphore.
struct Stop {};
struct Task {
  std::mutex mutex;
  std::condition_variable cv;
  std::thread thread;
  uint32_t credits = 0;
  bool permitted = false;
  bool waiting = false;
  bool paused = false;
  bool stop = false;
  bool failCreate = false;
  bool failMutex = false;

  void pump() {
    if (!thread.joinable()) return;
    std::unique_lock<std::mutex> lock(mutex);
    if (waiting && credits == 0) return;
    if (waiting) waiting = false;
    paused = false;
    permitted = true;
    cv.notify_all();
    cv.wait(lock, [&] { return waiting || paused; });
  }

  void pauseDuringExecution() {
    std::unique_lock<std::mutex> lock(mutex);
    paused = true;
    permitted = false;
    cv.notify_all();
    cv.wait(lock, [&] { return permitted || stop; });
    if (stop) throw Stop{};
  }

  ~Task() {
    if (!thread.joinable()) return;
    {
      std::lock_guard<std::mutex> lock(mutex);
      stop = true;
      cv.notify_all();
    }
    thread.join();
  }
};

inline Task& task() {
  static Task instance;
  return instance;
}

}  // namespace mock_rtos
