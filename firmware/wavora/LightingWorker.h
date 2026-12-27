#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "DeviceSettings.h"
#include "RequestScheduler.h"

namespace wavora {

enum class WorkerHealth : uint8_t { Starting, Ready, RadioInitFailed, StartFailed, InternalFault };

struct LightingSnapshot {
  EstimatedLightingState devices[kDeviceCount]{};
  bool enabled[kDeviceCount]{true, true, true, true};
  ConfigurationStatus configuration = ConfigurationStatus::Ok;
  bool settingsReady = false;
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

struct WorkerHttpAdmission {
  bool available;
  HttpAdmission job;
};

struct HttpJobView {
  FinishedRequest result{};  // Populated only for Completed or Failed.
  LightingSnapshot snapshot;  // Latest published snapshot, not per-job history.
};

struct LightingReadView {
  LightingSnapshot snapshot;
  uint64_t boot = 0;
  bool active = false;
};

struct HttpJobsView {
  uint64_t boot = 0;
  bool workerReady = false;
  bool idsAvailable = false;
  size_t pendingAvailable = RequestScheduler::kPendingCapacity;
  size_t count = 0;
  HttpJobSummary jobs[RequestScheduler::kHttpSummaryCapacity]{};
};

// Start once before admitting work. The worker exclusively owns the engine;
// concurrent callers access queue metadata and snapshots through the mutex.
class LightingWorker {
 public:
  void start();
  WorkerAdmission submit(const LightingRequest& request);
  WorkerHttpAdmission submitHttp(const LightingRequest& request, const SubmissionKey& key = {});
  HttpJobState lookupHttp(HttpJobId id, HttpJobView& view);
  LightingReadView readLighting();
  HttpJobsView readHttpJobs();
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
  bool httpReady_ = false;
};

}  // namespace wavora
