#pragma once

#include "LightingRequests.h"

namespace wavora {

using RequestId = uint32_t;
constexpr RequestId kNoRequest = 0;

enum class RequestState : uint8_t { Unknown, Pending, Executing, Completed, Failed };
enum class AdmissionStatus : uint8_t { Accepted, InvalidRequest, QueueFull, IdExhausted };
enum class StartStatus : uint8_t { Started, Empty, Busy, ResultsFull };

struct AdmissionResult {
  AdmissionStatus status;
  RequestId id;  // Zero unless accepted.
};

struct ScheduledRequest {
  RequestId id;
  LightingRequest request;
};

struct FinishedRequest {
  RequestId id;
  RequestState state;
  LightingOutcome outcome;
  LightingRequest request;
  TemperaturePreference preference;
};

// Externally serialized metadata only. In 4A.2, claim work under a scheduler
// lock, execute outside the lock, then publish the outcome under the lock.
class RequestScheduler {
 public:
  static constexpr size_t kPendingCapacity = 4;
  static constexpr size_t kResultCapacity = 4;

  RequestScheduler() = default;
  RequestScheduler(const RequestScheduler&) = delete;
  RequestScheduler& operator=(const RequestScheduler&) = delete;

  AdmissionResult submit(const LightingRequest& request);
  StartStatus startNext(ScheduledRequest& work);
  bool finish(RequestId id, const LightingOutcome& outcome,
              TemperaturePreference preference = TemperaturePreference::Warm);
  RequestState state(RequestId id) const;
  // Copies and removes a terminal result by ID. An absent, pending, or active
  // ID returns false and leaves output unchanged. A consumed ID becomes Unknown.
  bool consume(RequestId id, FinishedRequest& output);
  bool consumeOldest(FinishedRequest& output);

  struct Status {
    RequestId activeId;
    RequestId pending[kPendingCapacity];
    size_t pendingCount;
    size_t resultCount;
  };
  Status status() const;

 private:
  ScheduledRequest pending_[kPendingCapacity]{};
  FinishedRequest results_[kResultCapacity]{};
  RequestId nextId_ = 1;
  RequestId activeId_ = kNoRequest;
  LightingRequest activeRequest_;
  size_t head_ = 0;
  size_t pendingCount_ = 0;
  size_t resultCount_ = 0;
};

}  // namespace wavora
