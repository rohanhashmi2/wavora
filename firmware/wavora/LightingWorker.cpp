#include "LightingWorker.h"
#include "DeviceSettings.h"

#include <Arduino.h>

#if defined(ARDUINO_ARCH_ESP32)
#include <bootloader_random.h>
#include <esp_random.h>
#include <esp_timer.h>
#else
#include <chrono>
#endif

namespace wavora {
namespace {

constexpr uint32_t kWorkerStackBytes = 8192;
constexpr UBaseType_t kWorkerPriority = 1;

uint64_t monotonicUs() {
#if defined(ARDUINO_ARCH_ESP32)
  return static_cast<uint64_t>(esp_timer_get_time());
#else
  using namespace std::chrono;
  return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
#endif
}

uint64_t bootEpoch() {
#if defined(ARDUINO_ARCH_ESP32)
  // start() runs once before RF, Wi-Fi, or Bluetooth startup. Wavora has no
  // ADC/I2S user here; enable the documented boot entropy source briefly.
  uint64_t epoch = 0;
  bootloader_random_enable();
  esp_fill_random(&epoch, sizeof(epoch));
  bootloader_random_disable();
  return epoch;
#else
  return 1;  // A host worker test represents one boot.
#endif
}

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
  const auto epoch = bootEpoch();
  scheduler_.setBootEpoch(epoch);
  httpReady_ = epoch != 0;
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

WorkerHttpAdmission LightingWorker::submitHttp(const LightingRequest& request, const SubmissionKey& key) {
  if (task_ == nullptr) return {false, {AdmissionStatus::InvalidRequest, {}}};
  HttpAdmission result{AdmissionStatus::InvalidRequest, {}};
  {
    const Lock lock(mutex_);
    if (published_.health != WorkerHealth::Ready) {
      return {false, {AdmissionStatus::InvalidRequest, {}}};
    }
    if (!httpReady_) return {true, {AdmissionStatus::IdExhausted, {}}};
    result = scheduler_.submitHttp(request, key, monotonicUs());
  }
  if (result.status == AdmissionStatus::Accepted && result.existing == HttpJobState::Unknown) {
    xTaskNotifyGive(task_);
  }
  return {true, result};
}

HttpJobState LightingWorker::lookupHttp(HttpJobId id, HttpJobView& view) {
  if (task_ == nullptr || !httpReady_) return HttpJobState::Unknown;
  const Lock lock(mutex_);
  const auto state = scheduler_.lookupHttp(id, monotonicUs(), view.result);
  if (state != HttpJobState::Unknown && state != HttpJobState::Expired) view.snapshot = published_.snapshot;
  return state;
}

LightingReadView LightingWorker::readLighting() {
  LightingReadView view;
  if (mutex_ == nullptr) return view;
  const Lock lock(mutex_);
  view.snapshot = published_.snapshot;
  view.boot = scheduler_.bootEpoch();
  view.active = scheduler_.status().activeId != kNoRequest;
  return view;
}

HttpJobsView LightingWorker::readHttpJobs() {
  HttpJobsView view;
  if (mutex_ == nullptr) return view;
  const Lock lock(mutex_);
  view.boot = scheduler_.bootEpoch();
  view.workerReady = published_.health == WorkerHealth::Ready;
  view.idsAvailable = httpReady_ && scheduler_.hasRequestIds();
  view.pendingAvailable = scheduler_.pendingAvailable();
  view.count = scheduler_.summarizeHttp(monotonicUs(), view.jobs);
  return view;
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

void publishSnapshot(LightingSnapshot& snapshot, CommandService& service, RequestId lastFinished) {
  for (const auto& device : kDevices) {
    const auto index = static_cast<size_t>(device.id);
    snapshot.devices[index] = *service.estimatedState(device.id);
    snapshot.enabled[index] = service.deviceEnabled(device.id);
  }
  snapshot.configuration = service.configurationStatus();
  snapshot.settingsReady = true;
  snapshot.preference = service.temperaturePreference();
  snapshot.lastFinished = lastFinished;
}

void LightingWorker::run() {
  CommandService service;
  service.bindStore(&deviceSettingsStore());
  service.loadSettings();
  const auto radio = rf::begin();
  const auto initialHeadroom = uxTaskGetStackHighWaterMark(nullptr);
  {
    const Lock lock(mutex_);
    publishSnapshot(published_.snapshot, service, kNoRequest);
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
    publishSnapshot(snapshot, service, work.id);
    const auto headroom = uxTaskGetStackHighWaterMark(nullptr);
    {
      const Lock lock(mutex_);
      if (scheduler_.finish(work.id, outcome, snapshot.preference, monotonicUs())) {
        published_.snapshot = snapshot;
      } else {
        // A claimed job must always have a valid publication path. Stop
        // instead of executing another request or pretending this job finished.
        published_.health = WorkerHealth::InternalFault;
      }
      published_.stackHeadroom = headroom;
    }
  }
}

}  // namespace wavora
