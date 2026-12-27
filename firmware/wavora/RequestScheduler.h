#pragma once

#include "LightingRequests.h"

namespace wavora {

using RequestId = uint32_t;
constexpr RequestId kNoRequest = 0;

enum class RequestState : uint8_t { Unknown, Pending, Executing, Completed, Failed };
enum class RequestOrigin : uint8_t { Serial, Http };
enum class AdmissionStatus : uint8_t { Accepted, InvalidRequest, QueueFull, IdExhausted };
enum class StartStatus : uint8_t { Started, Empty, Busy, ResultsFull };
enum class HttpJobState : uint8_t { Unknown, Expired, Pending, Executing, Completed, Failed };

struct SubmissionKey {
  static constexpr size_t kBytes = 16;
  uint8_t bytes[kBytes]{};
  bool present() const;
  bool operator==(const SubmissionKey& other) const;
};

struct AdmissionResult {
  AdmissionStatus status;
  RequestId id;  // Zero unless accepted.
};

struct ScheduledRequest {
  ScheduledRequest(RequestId id = kNoRequest, const LightingRequest& request = {},
                   RequestOrigin origin = RequestOrigin::Serial)
      : id(id), request(request), origin(origin) {}
  RequestId id;
  LightingRequest request;
  RequestOrigin origin;
  SubmissionKey key;
};

struct FinishedRequest {
  RequestId id;
  RequestState state;
  LightingOutcome outcome;
  LightingRequest request;
  TemperaturePreference preference;
};

struct HttpJobId {
  uint64_t boot;
  RequestId sequence;
};

struct HttpAdmission {
  HttpAdmission(AdmissionStatus status, HttpJobId id, HttpJobState existing = HttpJobState::Unknown,
                bool conflict = false) : status(status), id(id), existing(existing), conflict(conflict) {}
  AdmissionStatus status;
  HttpJobId id;  // Both fields zero unless accepted.
  HttpJobState existing;  // Set for a successful deduplication match, not a new job.
  bool conflict;
};

struct HttpJobSummary {
  RequestId sequence;
  HttpJobState state;
};

// Externally serialized metadata only. Claim under lock, execute outside it,
// and publish the outcome and lighting snapshot together under lock.
class RequestScheduler {
 public:
  static constexpr size_t kPendingCapacity = 4;
  static constexpr size_t kResultCapacity = 4;
  static constexpr size_t kHttpHistoryCapacity = 4;
  static constexpr size_t kHttpRemovalCapacity = 8;
  static constexpr size_t kHttpSummaryCapacity = kPendingCapacity + 1 + kHttpHistoryCapacity;
  static constexpr uint64_t kHttpRetentionUs = 120ULL * 1000 * 1000;

  // firstId is injectable for boundary tests; production starts at one.
  explicit RequestScheduler(RequestId firstId = 1) : nextId_(firstId) {}
  RequestScheduler(const RequestScheduler&) = delete;
  RequestScheduler& operator=(const RequestScheduler&) = delete;

  AdmissionResult submit(const LightingRequest& request);
  // Set once at boot. Zero leaves HTTP admission disabled.
  void setBootEpoch(uint64_t boot);
  HttpAdmission submitHttp(const LightingRequest& request, const SubmissionKey& key = {}, uint64_t nowUs = 0);
  StartStatus startNext(ScheduledRequest& work);
  // HTTP completion and lookup use the same monotonic microsecond clock.
  bool finish(RequestId id, const LightingOutcome& outcome,
              TemperaturePreference preference = TemperaturePreference::Warm,
              uint64_t nowUs = 0);
  RequestState state(RequestId id) const;
  // Only terminal states modify output. Expiry is lazy; an expired result can
  // never be returned, even if it is still resident before this lookup.
  HttpJobState lookupHttp(HttpJobId id, uint64_t nowUs, FinishedRequest& output);
  uint64_t bootEpoch() const { return boot_; }
  bool hasRequestIds() const { return nextId_ != kNoRequest; }
  size_t pendingAvailable() const { return kPendingCapacity - pendingCount_; }
  size_t summarizeHttp(uint64_t nowUs, HttpJobSummary (&output)[kHttpSummaryCapacity]);
  // Copies and removes a Serial terminal result by ID. An absent, pending, or active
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
  AdmissionResult enqueue(const LightingRequest& request, RequestOrigin origin, const SubmissionKey& key);
  void expireHttp(uint64_t nowUs);
  void removeOldestHttp();

  ScheduledRequest pending_[kPendingCapacity]{};
  FinishedRequest results_[kResultCapacity]{};
  FinishedRequest httpHistory_[kHttpHistoryCapacity]{};
  SubmissionKey httpKeys_[kHttpHistoryCapacity]{};
  uint64_t httpCompletedAt_[kHttpHistoryCapacity]{};
  RequestId httpRemoved_[kHttpRemovalCapacity]{};
  uint64_t boot_ = 0;
  RequestId nextId_;
  ScheduledRequest active_;
  size_t head_ = 0;
  size_t pendingCount_ = 0;
  size_t resultCount_ = 0;
  size_t httpHead_ = 0;
  size_t httpCount_ = 0;
  size_t httpRemovalNext_ = 0;
};

}  // namespace wavora
