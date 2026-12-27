#include "RequestScheduler.h"

#include <cstring>

namespace wavora {

constexpr size_t RequestScheduler::kPendingCapacity;
constexpr size_t RequestScheduler::kResultCapacity;

bool SubmissionKey::present() const {
  for (const auto byte : bytes) if (byte != 0) return true;
  return false;
}

bool SubmissionKey::operator==(const SubmissionKey& other) const {
  return std::memcmp(bytes, other.bytes, sizeof(bytes)) == 0;
}

AdmissionResult RequestScheduler::submit(const LightingRequest& request) {
  return enqueue(request, RequestOrigin::Serial, {});
}

void RequestScheduler::setBootEpoch(uint64_t boot) {
  if (boot_ == 0) boot_ = boot;
}

HttpAdmission RequestScheduler::submitHttp(const LightingRequest& request, const SubmissionKey& key, uint64_t nowUs) {
  if (boot_ == 0 || !request.valid()) return {AdmissionStatus::InvalidRequest, {}};
  if (key.present()) {
    expireHttp(nowUs);
    auto match = [&](RequestId id, const LightingRequest& prior, HttpJobState state) -> HttpAdmission {
      if (!request.sameAs(prior)) return {AdmissionStatus::InvalidRequest, {}, HttpJobState::Unknown, true};
      return {AdmissionStatus::Accepted, {boot_, id}, state};
    };
    if (active_.id != kNoRequest && active_.key == key) {
      return match(active_.id, active_.request, HttpJobState::Executing);
    }
    for (size_t offset = 0; offset < pendingCount_; ++offset) {
      const auto& job = pending_[(head_ + offset) % kPendingCapacity];
      if (job.key == key) return match(job.id, job.request, HttpJobState::Pending);
    }
    for (size_t offset = 0; offset < httpCount_; ++offset) {
      const auto slot = (httpHead_ + offset) % kHttpHistoryCapacity;
      const auto& job = httpHistory_[slot];
      if (httpKeys_[slot] == key) {
        return match(job.id, job.request,
                     job.state == RequestState::Completed ? HttpJobState::Completed : HttpJobState::Failed);
      }
    }
  }
  const auto admission = enqueue(request, RequestOrigin::Http, key);
  return {admission.status, {admission.id == kNoRequest ? 0 : boot_, admission.id}};
}

AdmissionResult RequestScheduler::enqueue(const LightingRequest& request, RequestOrigin origin,
                                         const SubmissionKey& key) {
  if (!request.valid()) return {AdmissionStatus::InvalidRequest, kNoRequest};
  if (pendingCount_ == kPendingCapacity) return {AdmissionStatus::QueueFull, kNoRequest};
  // Never reuse an ID within this scheduler instance, even after consumption.
  if (nextId_ == kNoRequest) return {AdmissionStatus::IdExhausted, kNoRequest};
  const RequestId id = nextId_++;
  auto& slot = pending_[(head_ + pendingCount_) % kPendingCapacity];
  slot = {id, request, origin};
  slot.key = key;
  ++pendingCount_;
  return {AdmissionStatus::Accepted, id};
}

StartStatus RequestScheduler::startNext(ScheduledRequest& work) {
  if (active_.id != kNoRequest) return StartStatus::Busy;
  if (pendingCount_ == 0) return StartStatus::Empty;
  // Serial keeps its existing reservation; HTTP never waits for a reader.
  // Do not skip a blocked Serial head: execution order is shared FIFO.
  if (pending_[head_].origin == RequestOrigin::Serial && resultCount_ == kResultCapacity) {
    return StartStatus::ResultsFull;
  }
  work = pending_[head_];
  head_ = (head_ + 1) % kPendingCapacity;
  --pendingCount_;
  active_ = work;
  return StartStatus::Started;
}

bool RequestScheduler::finish(RequestId id, const LightingOutcome& outcome,
                              TemperaturePreference preference, uint64_t nowUs) {
  if (id == kNoRequest || id != active_.id || outcome.kind() != active_.request.kind()) return false;
  const auto state = outcome.succeeded() ? RequestState::Completed : RequestState::Failed;
  if (active_.origin == RequestOrigin::Http) {
    expireHttp(nowUs);
    if (httpCount_ == kHttpHistoryCapacity) removeOldestHttp();
    const auto tail = (httpHead_ + httpCount_) % kHttpHistoryCapacity;
    httpHistory_[tail] = {id, state, outcome, active_.request, preference};
    httpKeys_[tail] = active_.key;
    httpCompletedAt_[tail] = nowUs;
    ++httpCount_;
    active_ = {};
    return true;
  }
  for (auto& result : results_) {
    if (result.id != kNoRequest) continue;
    result = {id, state, outcome, active_.request, preference};
    ++resultCount_;
    active_ = {};
    return true;
  }
  return false;
}

void RequestScheduler::removeOldestHttp() {
  httpRemoved_[httpRemovalNext_] = httpHistory_[httpHead_].id;
  httpKeys_[httpHead_] = {};
  httpRemovalNext_ = (httpRemovalNext_ + 1) % kHttpRemovalCapacity;
  httpHead_ = (httpHead_ + 1) % kHttpHistoryCapacity;
  --httpCount_;
}

void RequestScheduler::expireHttp(uint64_t nowUs) {
  while (httpCount_ != 0 && nowUs >= httpCompletedAt_[httpHead_] &&
         nowUs - httpCompletedAt_[httpHead_] >= kHttpRetentionUs) {
    removeOldestHttp();
  }
}

HttpJobState RequestScheduler::lookupHttp(HttpJobId id, uint64_t nowUs, FinishedRequest& output) {
  if (boot_ == 0 || id.boot != boot_ || id.sequence == kNoRequest) return HttpJobState::Unknown;
  expireHttp(nowUs);
  if (active_.origin == RequestOrigin::Http && active_.id == id.sequence) return HttpJobState::Executing;
  for (size_t offset = 0; offset < pendingCount_; ++offset) {
    const auto& job = pending_[(head_ + offset) % kPendingCapacity];
    if (job.origin == RequestOrigin::Http && job.id == id.sequence) return HttpJobState::Pending;
  }
  for (size_t offset = 0; offset < httpCount_; ++offset) {
    const auto& result = httpHistory_[(httpHead_ + offset) % kHttpHistoryCapacity];
    if (result.id != id.sequence) continue;
    output = result;
    return result.state == RequestState::Completed ? HttpJobState::Completed : HttpJobState::Failed;
  }
  for (const auto removed : httpRemoved_) {
    if (removed == id.sequence) return HttpJobState::Expired;
  }
  return HttpJobState::Unknown;
}

size_t RequestScheduler::summarizeHttp(uint64_t nowUs, HttpJobSummary (&output)[kHttpSummaryCapacity]) {
  expireHttp(nowUs);
  size_t count = 0;
  if (active_.id != kNoRequest && active_.origin == RequestOrigin::Http) {
    output[count++] = {active_.id, HttpJobState::Executing};
  }
  for (size_t offset = 0; offset < pendingCount_; ++offset) {
    const auto& job = pending_[(head_ + offset) % kPendingCapacity];
    if (job.origin == RequestOrigin::Http) output[count++] = {job.id, HttpJobState::Pending};
  }
  for (size_t offset = 0; offset < httpCount_; ++offset) {
    const auto& result = httpHistory_[(httpHead_ + offset) % kHttpHistoryCapacity];
    output[count++] = {result.id, result.state == RequestState::Completed ? HttpJobState::Completed : HttpJobState::Failed};
  }
  return count;
}

RequestState RequestScheduler::state(RequestId id) const {
  if (id == kNoRequest) return RequestState::Unknown;
  if (id == active_.id) return RequestState::Executing;
  for (size_t offset = 0; offset < pendingCount_; ++offset) {
    if (pending_[(head_ + offset) % kPendingCapacity].id == id) return RequestState::Pending;
  }
  for (const auto& result : results_) {
    if (result.id == id) return result.state;
  }
  return RequestState::Unknown;
}

bool RequestScheduler::consume(RequestId id, FinishedRequest& output) {
  if (id == kNoRequest) return false;
  for (auto& result : results_) {
    if (result.id != id) continue;
    output = result;
    result.id = kNoRequest;
    --resultCount_;
    return true;
  }
  return false;
}

bool RequestScheduler::consumeOldest(FinishedRequest& output) {
  RequestId oldest = kNoRequest;
  for (const auto& result : results_) {
    if (result.id != kNoRequest && (oldest == kNoRequest || result.id < oldest)) oldest = result.id;
  }
  return consume(oldest, output);
}

RequestScheduler::Status RequestScheduler::status() const {
  Status value{active_.id, {}, pendingCount_, resultCount_};
  for (size_t i = 0; i < pendingCount_; ++i) {
    value.pending[i] = pending_[(head_ + i) % kPendingCapacity].id;
  }
  return value;
}

}  // namespace wavora
