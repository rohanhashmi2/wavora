#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "RequestScheduler.h"

namespace wavora {

enum class WorkerHealth : uint8_t { Starting, Ready, RadioInitFailed, StartFailed, InternalFault };

struct LightingSnapshot {
  EstimatedLightingState devices[kDeviceCount]{};
  TemperaturePreference preference = TemperaturePreference::Warm;
  RequestId lastFinished = kNoRequest;
};

struct WorkerStatus {
  WorkerHealth health = WorkerHealth::Starting;
  RequestScheduler::Status queue{};
  LightingSnapshot snapshot;
  RadioResult radioInit{};
  uint32_t initialFreeHeap = 0;
  uint32_t stackHeadroom = 0;
};

struct WorkerAdmission {
  bool available;
  AdmissionResult request;
};

// Only the Arduino loop calls the public methods. The worker exclusively owns
// the engine. The mutex publishes queue metadata and snapshots together.
class LightingWorker {
 public:
  void start();
  WorkerAdmission submit(const LightingRequest& request);
  bool consumeNext(FinishedRequest& result);
  WorkerStatus status();

 private:
  static void entry(void* context);
  void run();

  RequestScheduler scheduler_;
  WorkerStatus published_;
  StaticSemaphore_t mutexStorage_;
  SemaphoreHandle_t mutex_ = nullptr;
  TaskHandle_t task_ = nullptr;
};

}  // namespace wavora
