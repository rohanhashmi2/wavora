#include "LightingWorker.h"

#include <Arduino.h>

namespace wavora {
namespace {

constexpr uint32_t kWorkerStackBytes = 8192;
constexpr UBaseType_t kWorkerPriority = 1;

class Lock {
 public:
  explicit Lock(SemaphoreHandle_t mutex) : mutex_(mutex) { xSemaphoreTake(mutex_, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(mutex_); }
  Lock(const Lock&) = delete;
  Lock& operator=(const Lock&) = delete;
 private:
  SemaphoreHandle_t mutex_;
};

}  // namespace

void LightingWorker::start() {
  published_.initialFreeHeap = ESP.getFreeHeap();
  mutex_ = xSemaphoreCreateMutexStatic(&mutexStorage_);
  if (mutex_ == nullptr) {
    published_.health = WorkerHealth::StartFailed;
    return;
  }
  const BaseType_t core = configNUMBER_OF_CORES == 2 ? 1 - xPortGetCoreID() : tskNO_AFFINITY;
  if (xTaskCreatePinnedToCore(entry, "wavora-rf", kWorkerStackBytes, this,
                             kWorkerPriority, &task_, core) != pdPASS) {
    published_.health = WorkerHealth::StartFailed;
  }
}

WorkerAdmission LightingWorker::submit(const LightingRequest& request) {
  if (task_ == nullptr) return {false, {AdmissionStatus::InvalidRequest, kNoRequest}};
  AdmissionResult result;
  {
    const Lock lock(mutex_);
    if (published_.health == WorkerHealth::InternalFault) {
      return {false, {AdmissionStatus::InvalidRequest, kNoRequest}};
    }
    result = scheduler_.submit(request);
  }
  if (result.status == AdmissionStatus::Accepted) xTaskNotifyGive(task_);
  return {true, result};
}

bool LightingWorker::consumeNext(FinishedRequest& result) {
  if (task_ == nullptr) return false;
  bool consumed;
  {
    const Lock lock(mutex_);
    consumed = scheduler_.consumeOldest(result);
  }
  // A full result store may have prevented a pending request from starting.
  if (consumed) xTaskNotifyGive(task_);
  return consumed;
}

WorkerStatus LightingWorker::status() {
  if (mutex_ == nullptr) return published_;
  const Lock lock(mutex_);
  auto copy = published_;
  copy.queue = scheduler_.status();
  return copy;
}

void LightingWorker::entry(void* context) {
  static_cast<LightingWorker*>(context)->run();
}

void LightingWorker::run() {
  CommandService service;
  const auto radio = rf::begin();
  const auto initialHeadroom = uxTaskGetStackHighWaterMark(nullptr);
  {
    const Lock lock(mutex_);
    published_.radioInit = radio;
    published_.health = radio.outcome == RadioOutcome::Ready ? WorkerHealth::Ready : WorkerHealth::RadioInitFailed;
    published_.stackHeadroom = initialHeadroom;
  }

  for (;;) {
    ScheduledRequest work{};
    bool started;
    {
      const Lock lock(mutex_);
      started = published_.health != WorkerHealth::InternalFault
        && scheduler_.startNext(work) == StartStatus::Started;
    }
    if (!started) {
      // Notification credits survive an enqueue or result consumption between
      // the failed claim and this wait. The queue is always checked again.
      ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
      continue;
    }

    const auto outcome = executeLightingRequest(service, work.request);
    LightingSnapshot snapshot;
    for (const auto& device : kDevices) {
      snapshot.devices[static_cast<size_t>(device.id)] = *service.estimatedState(device.id);
    }
    snapshot.preference = service.temperaturePreference();
    snapshot.lastFinished = work.id;
    const auto headroom = uxTaskGetStackHighWaterMark(nullptr);
    {
      const Lock lock(mutex_);
      if (scheduler_.finish(work.id, outcome, snapshot.preference)) {
        published_.snapshot = snapshot;
      } else {
        // A claim reserves its result slot. If that invariant fails, stop
        // instead of executing another request or pretending this job finished.
        published_.health = WorkerHealth::InternalFault;
      }
      published_.stackHeadroom = headroom;
    }
  }
}

}  // namespace wavora
