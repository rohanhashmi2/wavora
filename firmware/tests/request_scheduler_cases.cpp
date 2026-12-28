#include <cassert>
#include <cstdio>
#include <vector>

#include "RequestScheduler.h"

using namespace wavora;

namespace {

struct Transmission {
  DeviceId device;
  uint32_t word;
};

std::vector<Transmission> sends;
std::vector<unsigned long> delays;
size_t failAt = 0;
RadioOutcome failure = RadioOutcome::Sent;

void resetRadio() {
  sends.clear();
  delays.clear();
  failure = RadioOutcome::Sent;
}

DeviceSelection only(DeviceId id) {
  DeviceSelection selection;
  assert(selection.add(id));
  return selection;
}

RequestId submit(RequestScheduler& scheduler, const LightingRequest& request) {
  const auto admission = scheduler.submit(request);
  assert(admission.status == AdmissionStatus::Accepted && admission.id != kNoRequest);
  assert(scheduler.state(admission.id) == RequestState::Pending);
  return admission.id;
}

ScheduledRequest start(RequestScheduler& scheduler, RequestId expectedId) {
  ScheduledRequest work{};
  assert(scheduler.startNext(work) == StartStatus::Started && work.id == expectedId);
  assert(scheduler.state(work.id) == RequestState::Executing);
  return work;
}

FinishedRequest consume(RequestScheduler& scheduler, RequestId id) {
  FinishedRequest result{};
  assert(scheduler.consume(id, result) && result.id == id);
  assert(result.state == (result.outcome.succeeded() ? RequestState::Completed : RequestState::Failed));
  assert(scheduler.state(id) == RequestState::Unknown && !scheduler.consume(id, result));
  return result;
}

FinishedRequest run(RequestScheduler& scheduler, CommandService& service, RequestId id) {
  const auto work = start(scheduler, id);
  assert(scheduler.finish(work.id, executeLightingRequest(service, work.request)));
  return consume(scheduler, id);
}

void invalidRequests() {
  CommandService service;
  RequestScheduler scheduler;
  const auto badDevice = static_cast<DeviceId>(255);
  const auto badDimension = static_cast<LightingDimension>(255);
  const auto brightness = LightingDimension::Brightness;
  const auto right = DeviceId::Light01;
  const auto selected = only(right);
  for (const auto& request : {
      LightingRequest{}, LightingRequest::individual(badDevice, Action::On),
      LightingRequest::individual(right, Action::Count), LightingRequest::all(static_cast<Action>(255)),
      LightingRequest::calibration(badDevice, CalibrationKind::Full),
      LightingRequest::calibration(right, static_cast<CalibrationKind>(255)),
      LightingRequest::target(badDevice, brightness, 0), LightingRequest::target(right, badDimension, 0),
      LightingRequest::target(right, brightness, -1), LightingRequest::target(right, brightness, 256),
      LightingRequest::selectedTargets({}, brightness, 50), LightingRequest::selectedTargets(selected, badDimension, 50),
      LightingRequest::selectedTargets(selected, brightness, 101), LightingRequest::scene(static_cast<SceneId>(123)),
      LightingRequest::temperature(static_cast<TemperaturePreference>(1), selected),
      LightingRequest::temperature(TemperaturePreference::Warm, {}),
  }) {
    const auto admission = scheduler.submit(request);
    assert(admission.status == AdmissionStatus::InvalidRequest && admission.id == kNoRequest);
    const auto outcome = executeLightingRequest(service, request);
    assert(outcome.kind() == RequestKind::Invalid && !outcome.succeeded());
  }
  ScheduledRequest work{};
  assert(scheduler.startNext(work) == StartStatus::Empty && work.id == kNoRequest);
  assert(scheduler.state(kNoRequest) == RequestState::Unknown && sends.empty());
  assert(submit(scheduler, LightingRequest::individual(right, Action::Off)) == 1);
}

void fifoAndBackpressure() {
  CommandService service;
  RequestScheduler scheduler;
  const auto right = DeviceId::Light01;
  const Action actions[] = {Action::On, Action::Off, Action::Brighter, Action::Dimmer,
                            Action::Warmer, Action::Cooler, Action::Cycle, Action::Night};
  const uint32_t words[] = {0x98CA41, 0x98CA1A, 0x98CA2F, 0x98CA3C, 0x98CA82, 0x98CA77, 0x98CA5E, 0x98CA65};

  for (RequestId id = 1; id <= 4; ++id) assert(submit(scheduler, LightingRequest::individual(right, actions[id - 1])) == id);
  auto refused = scheduler.submit(LightingRequest::individual(right, Action::Night));
  assert(refused.status == AdmissionStatus::QueueFull && refused.id == kNoRequest && sends.empty());
  auto work = start(scheduler, 1);
  assert(submit(scheduler, LightingRequest::individual(right, actions[4])) == 5);  // Reuse the wrapped pending slot.
  ScheduledRequest blocked{90, {}};
  FinishedRequest early{91, RequestState::Unknown, {}, {}, TemperaturePreference::Warm};
  assert(scheduler.startNext(blocked) == StartStatus::Busy && blocked.id == 90);
  assert(!scheduler.consume(1, early) && !scheduler.consume(2, early) && early.id == 91);
  assert(!scheduler.finish(1, {}) && !scheduler.finish(0, {}));
  const auto first = executeLightingRequest(service, work.request);
  assert(!scheduler.finish(2, first) && scheduler.state(1) == RequestState::Executing);
  assert(scheduler.finish(1, first) && !scheduler.finish(1, first));
  for (RequestId id = 2; id <= 4; ++id) {
    work = start(scheduler, id);
    assert(scheduler.finish(id, executeLightingRequest(service, work.request)));
  }
  for (RequestId id = 6; id <= 8; ++id) assert(submit(scheduler, LightingRequest::individual(right, actions[id - 1])) == id);
  assert(scheduler.submit(LightingRequest::individual(right, Action::On)).status == AdmissionStatus::QueueFull);
  assert(scheduler.startNext(blocked) == StartStatus::ResultsFull && blocked.id == 90);
  assert(sends.size() == 4 && scheduler.state(5) == RequestState::Pending);
  for (RequestId id = 1; id <= 4; ++id) assert(scheduler.state(id) == RequestState::Completed);
  assert(consume(scheduler, 3).outcome.individual()->word == words[2]);
  work = start(scheduler, 5);
  assert(scheduler.finish(5, executeLightingRequest(service, work.request)));
  assert(scheduler.startNext(blocked) == StartStatus::ResultsFull && scheduler.state(6) == RequestState::Pending);
  for (RequestId id : {4u, 1u, 2u, 5u}) assert(consume(scheduler, id).outcome.individual()->word == words[id - 1]);
  for (RequestId id = 6; id <= 8; ++id) assert(run(scheduler, service, id).state == RequestState::Completed);
  assert(scheduler.startNext(blocked) == StartStatus::Empty && sends.size() == 8);
  for (size_t i = 0; i < sends.size(); ++i) assert(sends[i].device == right && sends[i].word == words[i]);
  assert(submit(scheduler, LightingRequest::individual(right, Action::On)) == 9);
}

void executionUsesCurrentState() {
  CommandService service;
  RequestScheduler scheduler;
  const auto right = DeviceId::Light01;
  const auto brightness = LightingDimension::Brightness;
  const auto temperature = LightingDimension::Temperature;
  const auto selected = only(right);
  const auto turnOn = submit(scheduler, LightingRequest::individual(right, Action::On));
  const auto calibrate = submit(scheduler, LightingRequest::calibration(right, CalibrationKind::Full));
  const auto target = submit(scheduler, LightingRequest::target(right, brightness, 50));
  const auto sameTarget = submit(scheduler, LightingRequest::selectedTargets(selected, brightness, 50));
  assert(service.estimatedState(right)->power == EstimatedPower::Unknown && sends.empty());
  assert(run(scheduler, service, turnOn).outcome.individual()->status == CommandStatus::Sent);
  assert(run(scheduler, service, calibrate).outcome.execution()->sentCount == 13);
  assert(run(scheduler, service, target).outcome.execution()->sentCount == 3);
  auto result = run(scheduler, service, sameTarget);
  assert(result.outcome.batch()->devices[0].status == BatchDeviceStatus::AlreadyAtTarget && sends.size() == 17);
  result = run(scheduler, service, submit(scheduler, LightingRequest::selectedTargets(selected, temperature, 50)));
  assert(result.outcome.batch()->devices[0].target.sentCount == 3 && service.estimatedState(right)->temperature == 3);
  assert(service.estimatedState(right)->brightness == 3);
  result = run(scheduler, service, submit(scheduler, LightingRequest::calibration(right, CalibrationKind::BrightnessOnly)));
  assert(result.outcome.execution()->sentCount == 6 && service.estimatedState(right)->brightness == 0);
  result = run(scheduler, service, submit(scheduler, LightingRequest::target(right, temperature, 50)));
  assert(result.state == RequestState::Completed && result.outcome.execution()->status == ExecutionStatus::AlreadyAtTarget);

  const auto turnOff = submit(scheduler, LightingRequest::individual(right, Action::Off));
  const auto nowImpossible = submit(scheduler, LightingRequest::target(right, brightness, 100));
  const auto first = sends.size();
  assert(run(scheduler, service, turnOff).state == RequestState::Completed);
  result = run(scheduler, service, nowImpossible);
  assert(result.state == RequestState::Failed && result.outcome.execution()->status == ExecutionStatus::Rejected);
  assert(result.outcome.execution()->refusal == PlanStatus::DeviceNotEstimatedOn && sends.size() == first + 1);
}

void allActions() {
  CommandService service;
  RequestScheduler scheduler;
  for (size_t i = 0; i < kActionCount; ++i) {
    const auto action = static_cast<Action>(i);
    const auto first = sends.size();
    const auto pacing = delays.size();
    const auto result = run(scheduler, service, submit(scheduler, LightingRequest::all(action)));
    assert(result.state == RequestState::Completed && result.outcome.group()->count == kDeviceCount);
    assert(sends.size() == first + kDeviceCount && delays.size() == pacing + kDeviceCount);
    for (size_t index = 0; index < kDeviceCount; ++index) {
      const auto& item = result.outcome.group()->devices[index];
      assert(item.device->id == kDevices[index].id && item.action == action && item.status == CommandStatus::Sent);
      assert(item.word == sends[first + index].word && delays[pacing + index] == 50);
    }
  }
}

void queuedSceneAndPreference() {
  CommandService service;
  RequestScheduler scheduler;
  const auto all = DeviceSelection::all();
  const auto preference = submit(scheduler, LightingRequest::temperature(TemperaturePreference::Neutral, all));
  const auto scene = submit(scheduler, LightingRequest::scene(SceneId::Movie));
  const auto noOp = submit(scheduler, LightingRequest::scene(SceneId::Movie));
  assert(service.temperaturePreference() == TemperaturePreference::Warm && sends.empty());
  auto result = run(scheduler, service, preference);
  assert(result.state == RequestState::Completed && result.outcome.batch()->status == BatchStatus::NoEligibleDevices);
  assert(service.temperaturePreference() == TemperaturePreference::Neutral && sends.empty());
  result = run(scheduler, service, scene);
  assert(result.state == RequestState::Completed && result.outcome.scene()->devices[3].execution.sentCount == 32);
  assert(sends.size() == 35 && service.estimatedState(DeviceId::Light04)->temperature == 5);
  result = run(scheduler, service, noOp);
  assert(result.state == RequestState::Completed && sends.size() == 35);
  assert(result.outcome.scene()->count == 4);
  for (size_t i = 0; i < result.outcome.scene()->count; ++i) {
    assert(result.outcome.scene()->devices[i].status == SceneDeviceStatus::Skipped);
  }
}

void partialResults() {
  CommandService service;
  RequestScheduler scheduler;
  const auto master = submit(scheduler, LightingRequest::all(Action::On));
  const auto right = DeviceId::Light01;
  const auto turnOff = submit(scheduler, LightingRequest::individual(right, Action::Off));
  failAt = sends.size() + 1;
  failure = RadioOutcome::Uncertain;
  const auto group = run(scheduler, service, master);
  const auto* report = group.outcome.group();
  assert(group.state == RequestState::Failed && report->count == 2 && sends.size() == 2);
  assert(report->devices[0].device->id == right && report->devices[0].status == CommandStatus::Sent);
  assert(report->devices[1].device->id == DeviceId::Light02 && report->devices[1].status == CommandStatus::RadioError);
  assert(report->devices[1].radio.outcome == RadioOutcome::Uncertain && report->devices[1].radio.code == -64);
  assert(service.estimatedState(DeviceId::Light03)->power == EstimatedPower::Unknown);
  assert(scheduler.state(turnOff) == RequestState::Pending);
  failure = RadioOutcome::Sent;
  assert(run(scheduler, service, turnOff).state == RequestState::Completed);

  // A queued broadcast can fail preflight because an earlier request made the strip cycle unknown.
  const auto cycle = submit(scheduler, LightingRequest::individual(DeviceId::Light04, Action::Cycle));
  const auto groupCycle = submit(scheduler, LightingRequest::all(Action::Cycle));
  failAt = sends.size();
  failure = RadioOutcome::Uncertain;
  const auto uncertain = run(scheduler, service, cycle);
  assert(uncertain.state == RequestState::Failed && uncertain.outcome.individual()->radio.outcome == RadioOutcome::Uncertain);
  const auto first = sends.size();
  const auto refused = run(scheduler, service, groupCycle);
  assert(refused.state == RequestState::Failed && refused.outcome.group()->count == 1);
  assert(refused.outcome.group()->devices[0].device->id == DeviceId::Light04);
  assert(refused.outcome.group()->devices[0].status == CommandStatus::CycleUnknown && sends.size() == first);
}

void partialSceneAndBatch() {
  CommandService service;
  RequestScheduler scheduler;
  const auto right = DeviceId::Light01;
  const auto left = DeviceId::Light02;
  const auto all = DeviceSelection::all();
  failAt = sends.size() + 1;
  failure = RadioOutcome::FailedBeforeEmission;
  auto result = run(scheduler, service, submit(scheduler, LightingRequest::scene(SceneId::Cozy)));
  assert(result.state == RequestState::Failed && result.outcome.scene()->status == SceneStatus::Interrupted);
  const auto* lamps = result.outcome.scene()->devices;
  assert(result.outcome.scene()->count == 4);
  assert(lamps[0].status == SceneDeviceStatus::Failed && lamps[0].execution.sentCount == 1);
  assert(lamps[0].execution.lastCommand.radio.outcome == RadioOutcome::FailedBeforeEmission);
  assert(lamps[1].status == SceneDeviceStatus::NotAttempted && lamps[3].status == SceneDeviceStatus::NotAttempted);

  failure = RadioOutcome::Sent;
  for (auto id : {right, left}) {
    assert(run(scheduler, service, submit(scheduler, LightingRequest::individual(id, Action::On))).state == RequestState::Completed);
    assert(run(scheduler, service, submit(scheduler, LightingRequest::calibration(id, CalibrationKind::Full))).state ==
           RequestState::Completed);
  }
  failAt = sends.size() + 4;  // Right reaches 50%; left fails on step two.
  failure = RadioOutcome::Uncertain;
  result = run(scheduler, service, submit(scheduler, LightingRequest::selectedTargets(all, LightingDimension::Brightness, 50)));
  assert(result.state == RequestState::Failed && result.outcome.batch()->status == BatchStatus::Interrupted);
  const auto* batch = result.outcome.batch()->devices;
  assert(batch[0].status == BatchDeviceStatus::Completed && batch[0].target.sentCount == 3);
  assert(batch[1].status == BatchDeviceStatus::Failed && batch[1].target.sentCount == 1);
  assert(batch[1].target.lastCommand.radio.outcome == RadioOutcome::Uncertain);
  assert(batch[2].status == BatchDeviceStatus::SkippedUnknownPower && batch[3].status == BatchDeviceStatus::SkippedUnknownPower);
  assert(service.estimatedState(right)->brightness == 3 && service.estimatedState(left)->power == EstimatedPower::Unknown);
  assert(sends.size() == failAt + 1);
}

void mixedTransport() {
  CommandService service;
  RequestScheduler scheduler;
  scheduler.setBootEpoch(41);
  const auto right = DeviceId::Light01;
  const auto on = LightingRequest::individual(right, Action::On);
  const auto off = LightingRequest::individual(right, Action::Off);
  const auto first = scheduler.submitHttp(on).id;
  assert(first.boot == 41 && first.sequence == 1);
  assert(submit(scheduler, off) == 2);
  const auto third = scheduler.submitHttp(on).id;
  assert(submit(scheduler, off) == 4);
  const auto rejected = scheduler.submitHttp(off);
  assert(rejected.status == AdmissionStatus::QueueFull && rejected.id.boot == 0 && rejected.id.sequence == 0);

  ScheduledRequest work{};
  FinishedRequest result{};
  const auto later = RequestScheduler::kHttpRetentionUs * 2;
  assert(scheduler.lookupHttp(third, later, result) == HttpJobState::Pending);
  assert(scheduler.startNext(work) == StartStatus::Started && work.id == first.sequence);
  assert(work.origin == RequestOrigin::Http);
  assert(scheduler.lookupHttp(first, later, result) == HttpJobState::Executing);
  const auto fifth = scheduler.submitHttp(on).id;
  assert(fifth.sequence == 5 && scheduler.status().pendingCount == 4);
  assert(scheduler.finish(work.id, executeLightingRequest(service, work.request), TemperaturePreference::Cool, later));
  assert(!scheduler.consume(first.sequence, result) && !scheduler.consumeOldest(result));
  for (int i = 0; i < 2; ++i) {
    assert(scheduler.lookupHttp(first, later, result) == HttpJobState::Completed);
    assert(result.id == first.sequence && result.preference == TemperaturePreference::Cool);
    assert(result.outcome.individual()->word == 0x98CA41);
  }
  assert(scheduler.lookupHttp({41, 2}, later, result) == HttpJobState::Unknown && result.id == first.sequence);
  for (RequestId id = 2; id <= 5; ++id) {
    assert(scheduler.startNext(work) == StartStatus::Started && work.id == id);
    if (id == 3) {
      failAt = sends.size();
      failure = RadioOutcome::Uncertain;
    }
    assert(scheduler.finish(id, executeLightingRequest(service, work.request), TemperaturePreference::Warm, later));
    failure = RadioOutcome::Sent;
  }
  assert(scheduler.lookupHttp(third, later, result) == HttpJobState::Failed);
  assert(result.outcome.individual()->radio.outcome == RadioOutcome::Uncertain);
  assert(scheduler.consumeOldest(result) && result.id == 2);
  assert(scheduler.consumeOldest(result) && result.id == 4);
  assert(!scheduler.consumeOldest(result));
  assert(sends.size() == 5);
  for (size_t i = 0; i < sends.size(); ++i) assert(sends[i].word == (i % 2 ? 0x98CA1A : 0x98CA41));
}

void httpRetention() {
  CommandService service;
  RequestScheduler scheduler;
  scheduler.setBootEpoch(52);
  const auto request = LightingRequest::individual(DeviceId::Light01, Action::On);
  FinishedRequest result{};
  ScheduledRequest work{};
  auto complete = [&](uint64_t time) {
    const auto job = scheduler.submitHttp(request);
    assert(job.status == AdmissionStatus::Accepted);
    assert(scheduler.startNext(work) == StartStatus::Started && work.id == job.id.sequence);
    assert(scheduler.finish(work.id, executeLightingRequest(service, work.request), TemperaturePreference::Warm, time));
    return job.id;
  };
  // Keep the Serial mailbox full throughout a series of abandoned HTTP jobs.
  for (size_t i = 0; i < RequestScheduler::kResultCapacity; ++i) {
    const auto id = submit(scheduler, request);
    const auto serial = start(scheduler, id);
    assert(scheduler.finish(id, executeLightingRequest(service, serial.request)));
  }
  // A blocked Serial head cannot be bypassed by HTTP behind it.
  const auto head = submit(scheduler, request);
  const auto waiting = scheduler.submitHttp(request).id;
  assert(scheduler.startNext(work) == StartStatus::ResultsFull);
  assert(scheduler.lookupHttp(waiting, 0, result) == HttpJobState::Pending);
  assert(scheduler.consumeOldest(result));
  assert(scheduler.startNext(work) == StartStatus::Started && work.id == head);
  assert(scheduler.finish(head, executeLightingRequest(service, work.request)));
  assert(scheduler.startNext(work) == StartStatus::Started && work.id == waiting.sequence);
  assert(scheduler.finish(work.id, executeLightingRequest(service, work.request), TemperaturePreference::Warm, 1));

  const uint64_t ttl = RequestScheduler::kHttpRetentionUs;
  const auto second = complete(2);
  const auto third = complete(3);
  const auto fourth = complete(4);
  assert(scheduler.lookupHttp(waiting, ttl, result) == HttpJobState::Completed);
  const auto fifth = complete(ttl + 1);  // Reclaim precisely the one expired entry before inserting.
  assert(scheduler.lookupHttp(waiting, ttl + 1, result) == HttpJobState::Expired);
  assert(scheduler.lookupHttp(second, ttl + 1, result) == HttpJobState::Completed);
  const auto sixth = complete(ttl + 1);  // Same timestamp; still evicts in completion order.
  assert(scheduler.lookupHttp(second, ttl + 1, result) == HttpJobState::Expired);
  assert(scheduler.lookupHttp(third, ttl + 1, result) == HttpJobState::Completed);
  assert(scheduler.lookupHttp(fourth, ttl + 1, result) == HttpJobState::Completed);
  assert(scheduler.lookupHttp(fifth, ttl + 1, result) == HttpJobState::Completed);
  assert(scheduler.lookupHttp(sixth, ttl + 1, result) == HttpJobState::Completed);
  for (size_t i = 0; i < RequestScheduler::kHttpRemovalCapacity; ++i) complete(ttl + 1);
  assert(scheduler.lookupHttp(waiting, ttl + 1, result) == HttpJobState::Unknown);
  assert(scheduler.lookupHttp(sixth, ttl + 1, result) == HttpJobState::Expired);
  assert(scheduler.status().resultCount == RequestScheduler::kResultCapacity);
}

void httpIdentityBoundaries() {
  CommandService service;
  RequestScheduler scheduler(UINT32_MAX - 1);
  const auto request = LightingRequest::individual(DeviceId::Light01, Action::On);
  assert(scheduler.submitHttp(request).id.sequence == 0);
  scheduler.setBootEpoch(61);
  scheduler.setBootEpoch(62);  // Cannot change the identity space after initialization.
  assert(submit(scheduler, request) == UINT32_MAX - 1);
  SubmissionKey key{};
  key.bytes[0] = 1;
  const auto last = scheduler.submitHttp(request, key);
  assert(last.status == AdmissionStatus::Accepted && last.id.boot == 61 && last.id.sequence == UINT32_MAX);
  assert(scheduler.submit(request).status == AdmissionStatus::IdExhausted);
  assert(scheduler.submitHttp(request).status == AdmissionStatus::IdExhausted);
  assert(scheduler.submitHttp(request, key).existing == HttpJobState::Pending);
  FinishedRequest result{};
  assert(scheduler.lookupHttp({61, UINT32_MAX - 1}, 0, result) == HttpJobState::Unknown);
  assert(scheduler.lookupHttp({61, 0}, 0, result) == HttpJobState::Unknown);
  assert(scheduler.lookupHttp({62, UINT32_MAX}, 0, result) == HttpJobState::Unknown);
  assert(run(scheduler, service, UINT32_MAX - 1).id == UINT32_MAX - 1);
  const auto work = start(scheduler, UINT32_MAX);
  const auto completedAt = UINT64_MAX - RequestScheduler::kHttpRetentionUs;
  assert(scheduler.finish(work.id, executeLightingRequest(service, work.request), TemperaturePreference::Warm, completedAt));
  assert(scheduler.lookupHttp(last.id, UINT64_MAX - 1, result) == HttpJobState::Completed);
  assert(scheduler.submitHttp(request, key, UINT64_MAX - 1).existing == HttpJobState::Completed);
  assert(scheduler.submitHttp(request, key, UINT64_MAX).status == AdmissionStatus::IdExhausted);
  assert(scheduler.lookupHttp(last.id, UINT64_MAX, result) == HttpJobState::Expired);
  RequestScheduler rebooted(UINT32_MAX);
  rebooted.setBootEpoch(62);
  assert(rebooted.submitHttp(request).id.sequence == last.id.sequence);
  assert(rebooted.lookupHttp(last.id, 0, result) == HttpJobState::Unknown);
}

void keyedEviction() {
  CommandService service;
  RequestScheduler scheduler;
  scheduler.setBootEpoch(72);
  const auto on = LightingRequest::individual(DeviceId::Light01, Action::On);
  DeviceSelection one, two;
  assert(one.add(DeviceId::Light01) && one.add(DeviceId::Light02));
  assert(two.add(DeviceId::Light02) && two.add(DeviceId::Light01));
  const auto target = LightingRequest::selectedTargets(one, LightingDimension::Brightness, 50);
  const auto reordered = LightingRequest::selectedTargets(two, LightingDimension::Brightness, 50);
  auto finish = [&](RequestId id) {
    const auto work = start(scheduler, id);
    assert(scheduler.finish(id, executeLightingRequest(service, work.request)));
  };
  SubmissionKey original{};
  original.bytes[0] = 1;
  const auto first = scheduler.submitHttp(target, original, 1);
  assert(first.status == AdmissionStatus::Accepted && first.existing == HttpJobState::Unknown);
  assert(scheduler.submitHttp(reordered, original, 1).id.sequence == first.id.sequence);
  finish(first.id.sequence);
  for (size_t i = 0; i < RequestScheduler::kHttpHistoryCapacity; ++i) {
    SubmissionKey extra{};
    extra.bytes[0] = static_cast<uint8_t>(i + 2);
    const auto admission = scheduler.submitHttp(on, extra);
    assert(admission.status == AdmissionStatus::Accepted);
    finish(admission.id.sequence);
  }
  FinishedRequest view{};
  assert(scheduler.lookupHttp(first.id, 1, view) == HttpJobState::Expired);
  const auto reused = scheduler.submitHttp(reordered, original, 1);
  assert(reused.status == AdmissionStatus::Accepted && reused.existing == HttpJobState::Unknown &&
         reused.id.sequence != first.id.sequence);
}

void httpSummaryCapacity() {
  CommandService service;
  RequestScheduler scheduler;
  scheduler.setBootEpoch(71);
  const auto request = LightingRequest::individual(DeviceId::Light01, Action::On);
  ScheduledRequest work{};
  for (size_t i = 0; i < RequestScheduler::kHttpHistoryCapacity; ++i) {
    const auto admission = scheduler.submitHttp(request);
    assert(admission.status == AdmissionStatus::Accepted && admission.id.sequence == i + 1);
    assert(scheduler.startNext(work) == StartStatus::Started);
    assert(scheduler.finish(work.id, executeLightingRequest(service, work.request), TemperaturePreference::Warm, 1));
  }
  const auto active = scheduler.submitHttp(request).id;
  assert(scheduler.startNext(work) == StartStatus::Started && work.id == active.sequence);
  for (size_t i = 0; i < RequestScheduler::kPendingCapacity; ++i) {
    assert(scheduler.submitHttp(request).status == AdmissionStatus::Accepted);
  }
  HttpJobSummary items[RequestScheduler::kHttpSummaryCapacity]{};
  const auto count = scheduler.summarizeHttp(RequestScheduler::kHttpRetentionUs, items);
  assert(count == RequestScheduler::kHttpSummaryCapacity && scheduler.pendingAvailable() == 0);
  assert(items[0].sequence == active.sequence && items[0].state == HttpJobState::Executing);
  for (size_t i = 1; i <= RequestScheduler::kPendingCapacity; ++i) {
    assert(items[i].state == HttpJobState::Pending && items[i].sequence == active.sequence + i);
  }
  for (size_t i = 0; i < RequestScheduler::kHttpHistoryCapacity; ++i) {
    const auto item = items[1 + RequestScheduler::kPendingCapacity + i];
    assert(item.state == HttpJobState::Completed && item.sequence == i + 1);
  }
  assert(scheduler.summarizeHttp(RequestScheduler::kHttpRetentionUs + 1, items) == 1 + RequestScheduler::kPendingCapacity);
  FinishedRequest result{};
  assert(scheduler.lookupHttp({71, 1}, RequestScheduler::kHttpRetentionUs + 1, result) == HttpJobState::Expired);
}

void enableDisableFifo() {
  CommandService service;
  RequestScheduler scheduler;
  const auto right = DeviceId::Light01;
  const auto on = submit(scheduler, LightingRequest::individual(right, Action::On));
  const auto disable = submit(scheduler, LightingRequest::setEnabled(right, false));
  const auto blocked = submit(scheduler, LightingRequest::individual(right, Action::On));
  auto result = run(scheduler, service, on);
  assert(result.state == RequestState::Completed && sends.size() == 1);
  result = run(scheduler, service, disable);
  assert(result.state == RequestState::Completed && result.outcome.settings()->status == SettingsStatus::Completed);
  assert(!service.deviceEnabled(right) && sends.size() == 1);
  assert(service.estimatedState(right)->power == EstimatedPower::Unknown);
  result = run(scheduler, service, blocked);
  assert(result.state == RequestState::Failed && result.outcome.individual()->status == CommandStatus::DeviceDisabled);
  assert(sends.size() == 1);

  const auto enable = submit(scheduler, LightingRequest::setEnabled(right, true));
  const auto later = submit(scheduler, LightingRequest::individual(right, Action::On));
  result = run(scheduler, service, enable);
  assert(result.state == RequestState::Completed && sends.size() == 1);
  assert(service.estimatedState(right)->power == EstimatedPower::Unknown);
  result = run(scheduler, service, later);
  assert(result.state == RequestState::Completed && sends.size() == 2);
}

void settingsBoundaries() {
  CommandService service;
  RequestScheduler scheduler;
  const auto disable = LightingRequest::setEnabled(DeviceId::Light01, false);
  const auto enable = LightingRequest::setEnabled(DeviceId::Light01, true);
  assert(!disable.sameAs(enable) && disable.sameAs(LightingRequest::setEnabled(DeviceId::Light01, false)));

  SubmissionKey key{};
  key.bytes[0] = 1;
  scheduler.setBootEpoch(7);
  const auto first = scheduler.submitHttp(disable, key, 1);
  assert(first.status == AdmissionStatus::Accepted && !first.conflict);
  const auto conflict = scheduler.submitHttp(enable, key, 1);
  assert(conflict.conflict && conflict.status == AdmissionStatus::InvalidRequest);
  const auto replay = scheduler.submitHttp(disable, key, 1);
  assert(!replay.conflict && replay.existing == HttpJobState::Pending);

  ScheduledRequest work{};
  assert(scheduler.startNext(work) == StartStatus::Started && work.id == first.id.sequence);
  assert(scheduler.finish(work.id, executeLightingRequest(service, work.request),
                          TemperaturePreference::Warm, 1));
  FinishedRequest httpResult{};
  assert(scheduler.lookupHttp(first.id, 1, httpResult) == HttpJobState::Completed);
  assert(!service.deviceEnabled(DeviceId::Light01) && sends.empty());

  const auto recovery = scheduler.submit(LightingRequest::recoverSettings());
  assert(recovery.status == AdmissionStatus::Accepted);
  const auto result = run(scheduler, service, recovery.id);
  assert(result.state == RequestState::Failed);
  assert(result.outcome.settings()->status == SettingsStatus::RecoveryNotAllowed);
  assert(!service.configurationFault() && !service.deviceEnabled(DeviceId::Light01));
}

}  // namespace

void delay(unsigned long ms) { delays.push_back(ms); }

namespace wavora {
namespace rf {

RadioResult transmit(const Device& device, uint32_t word) {
  const auto index = sends.size();
  sends.push_back({device.id, word});
  if (index == failAt && failure != RadioOutcome::Sent) return {failure, -64, 0, true};
  return {RadioOutcome::Sent, 0, 0, true};
}

}  // namespace rf
}  // namespace wavora

int main() {
  for (auto test : {invalidRequests, fifoAndBackpressure, executionUsesCurrentState, allActions,
                    queuedSceneAndPreference, partialResults, partialSceneAndBatch,
                    mixedTransport, httpRetention, httpIdentityBoundaries, keyedEviction, httpSummaryCapacity,
                    enableDisableFifo, settingsBoundaries}) {
    resetRadio();
    test();
  }
  std::printf("Request scheduler checks passed: 14 scenarios; scheduler %zu bytes, request %zu, outcome %zu (host ABI)\n",
              sizeof(RequestScheduler), sizeof(LightingRequest), sizeof(LightingOutcome));
}
