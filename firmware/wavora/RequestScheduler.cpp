#include "RequestScheduler.h"

namespace wavora {

constexpr size_t RequestScheduler::kPendingCapacity;
constexpr size_t RequestScheduler::kResultCapacity;

AdmissionResult RequestScheduler::submit(const LightingRequest& request) {
  if (!request.valid()) return {AdmissionStatus::InvalidRequest, kNoRequest};
  if (pendingCount_ == kPendingCapacity) return {AdmissionStatus::QueueFull, kNoRequest};
  // Never reuse an ID within this scheduler instance, even after consumption.
  if (nextId_ == kNoRequest) return {AdmissionStatus::IdExhausted, kNoRequest};
  const RequestId id = nextId_++;
  pending_[(head_ + pendingCount_) % kPendingCapacity] = {id, request};
  ++pendingCount_;
  return {AdmissionStatus::Accepted, id};
}

StartStatus RequestScheduler::startNext(ScheduledRequest& work) {
  if (activeId_ != kNoRequest) return StartStatus::Busy;
  if (pendingCount_ == 0) return StartStatus::Empty;
  // The single active request reserves the remaining result slot until finish.
  if (resultCount_ == kResultCapacity) return StartStatus::ResultsFull;
  work = pending_[head_];
  head_ = (head_ + 1) % kPendingCapacity;
  --pendingCount_;
  activeId_ = work.id;
  activeRequest_ = work.request;
  return StartStatus::Started;
}

bool RequestScheduler::finish(RequestId id, const LightingOutcome& outcome, TemperaturePreference preference) {
  if (id == kNoRequest || id != activeId_ || outcome.kind() != activeRequest_.kind()) return false;
  for (auto& result : results_) {
    if (result.id != kNoRequest) continue;
    result = {id, outcome.succeeded() ? RequestState::Completed : RequestState::Failed,
              outcome, activeRequest_, preference};
    ++resultCount_;
    activeId_ = kNoRequest;
    activeRequest_ = {};
    return true;
  }
  return false;
}

RequestState RequestScheduler::state(RequestId id) const {
  if (id == kNoRequest) return RequestState::Unknown;
  if (id == activeId_) return RequestState::Executing;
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
  Status value{activeId_, {}, pendingCount_, resultCount_};
  for (size_t i = 0; i < pendingCount_; ++i) {
    value.pending[i] = pending_[(head_ + i) % kPendingCapacity].id;
  }
  return value;
}

}  // namespace wavora
