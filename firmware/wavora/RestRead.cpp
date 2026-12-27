#include "RestRead.h"

#include <cstring>

namespace wavora {
namespace web {
namespace {

constexpr char kHex[] = "0123456789abcdef";
constexpr size_t kEpochDigits = 16, kSequenceDigits = 8, kJobIdLength = kEpochDigits + 1 + kSequenceDigits;
constexpr size_t kMaxStringBytes = 64;  // Public labels are short, immutable UTF-8 strings.

void hex(uint64_t value, char* output, size_t digits) {
  for (size_t i = digits; i > 0; --i) {
    output[i - 1] = kHex[value & 15];
    value >>= 4;
  }
}

bool readHex(const char* text, size_t digits, uint64_t& value) {
  value = 0;
  for (size_t i = 0; i < digits; ++i) {
    const char c = text[i];
    if (c >= '0' && c <= '9') value = (value << 4) | static_cast<unsigned>(c - '0');
    else if (c >= 'a' && c <= 'f') value = (value << 4) | static_cast<unsigned>(c - 'a' + 10);
    else return false;
  }
  return value != 0;
}

void hexString(JsonWriter& json, uint64_t value, size_t digits) {
  if (!value) {
    json.raw("null");
    return;
  }
  char text[kEpochDigits + 1]{};
  hex(value, text, digits);
  json.string(text);
}

void jobId(JsonWriter& json, HttpJobId id) {
  char text[kJobIdLength + 1]{};
  hex(id.boot, text, kEpochDigits);
  text[kEpochDigits] = '-';
  hex(id.sequence, text + kEpochDigits + 1, kSequenceDigits);
  json.string(text);
}

template <typename Enum, size_t N>
const char* nameOf(Enum value, const char* const (&names)[N]) {
  const auto i = static_cast<size_t>(value);
  return i < N ? names[i] : "unknown";
}

const char* deviceId(DeviceId id) {
  // Explicit mapping, independent of registry order and user-facing labels.
  switch (id) {
    case DeviceId::CornerRight: return "corner-right";
    case DeviceId::CornerLeft: return "corner-left";
    case DeviceId::Spiral: return "spiral";
    case DeviceId::LedStrip: return "led-strip";
  }
  return "unknown";
}

const char* power(EstimatedPower state) {
  return state == EstimatedPower::On ? "on" : state == EstimatedPower::Off ? "off" : nullptr;
}

const char* mode(EstimatedMode state) {
  return state == EstimatedMode::Normal ? "normal" : state == EstimatedMode::Night ? "night" : nullptr;
}

void estimate(JsonWriter& json, const char* value) {
  json.raw("{\"quality\":");
  json.string(value ? "estimated" : "unknown");
  json.raw(",\"value\":");
  json.string(value);
  json.raw("}");
}

void levelEstimate(JsonWriter& json, uint8_t level, uint8_t levels) {
  uint8_t percent = 0;
  if (!nativeLevelToPercent(level, levels, percent)) {
    json.raw("{\"quality\":\"unknown\",\"native\":null,\"percent\":null}");
    return;
  }
  json.raw("{\"quality\":\"estimated\",\"native\":");
  json.number(level);
  json.raw(",\"percent\":");
  json.number(percent);
  json.raw("}");
}

void nativeRange(JsonWriter& json, uint8_t count) {
  json.raw("{\"min\":0,\"max\":");
  json.number(count - 1);
  json.raw("}");
}

const char* jobState(HttpJobState state) {
  static const char* const names[] = {"unknown", "expired", "pending", "executing", "completed", "failed"};
  return nameOf(state, names);
}

const char* commandStatus(CommandStatus status) {
  static const char* const names[] = {
    "sent", "unknown_device", "invalid_action", "unsupported_command", "cycle_unknown", "radio_error"
  };
  return nameOf(status, names);
}

const char* executionStatus(ExecutionStatus status) {
  static const char* const names[] = {
    "completed", "already_at_target", "unknown_device", "rejected", "command_failed", "state_changed"
  };
  return nameOf(status, names);
}

void radioFailure(JsonWriter& json, const CommandResult& command) {
  if (command.status != CommandStatus::RadioError) return;
  const char* reason = command.radio.outcome == RadioOutcome::Uncertain ? "uncertain" :
                       command.radio.outcome == RadioOutcome::FailedBeforeEmission ? "failed_before_emission" :
                       "unavailable";
  json.raw(",\"radioOutcome\":");
  json.string(reason);
}

void execution(JsonWriter& json, const ExecutionResult& result) {
  json.raw(",\"execution\":{\"status\":");
  json.string(executionStatus(result.status));
  json.raw(",\"sentCount\":");
  json.number(result.sentCount);
  if (result.status == ExecutionStatus::Rejected) {
    static const char* const reasons[] = {"ready", "already_at_target", "invalid_request",
        "unsupported_capability", "unknown_current_level", "device_not_estimated_on", "normal_mode_not_established"};
    json.raw(",\"reason\":");
    json.string(nameOf(result.refusal, reasons));
  } else if (result.status == ExecutionStatus::CommandFailed) {
    json.raw(",\"reason\":");
    json.string(commandStatus(result.lastCommand.status));
    radioFailure(json, result.lastCommand);
  }
  json.raw("}");
}

void deviceResult(JsonWriter& json, DeviceId id, const char* status) {
  json.raw("{\"deviceId\":");
  json.string(deviceId(id));
  json.raw(",\"status\":");
  json.string(status);
}

void resultStart(JsonWriter& json, const char* kind, const char* status) {
  json.raw(",\"result\":{\"kind\":");
  json.string(kind);
  json.raw(",\"status\":");
  json.string(status);
  json.raw(",\"devices\":[");
}

void terminalResult(JsonWriter& json, const FinishedRequest& job) {
  const auto& outcome = job.outcome;
  if (const auto* item = outcome.individual()) {
    resultStart(json, "individual", commandStatus(item->status));
    deviceResult(json, job.request.deviceId(), commandStatus(item->status));
    radioFailure(json, *item);
    json.raw("}");
  } else if (const auto* group = outcome.group()) {
    bool preflight = group->count == 1 && group->devices[0].status != CommandStatus::Sent &&
                     group->devices[0].status != CommandStatus::RadioError;
    resultStart(json, "all", job.state == RequestState::Completed ? "completed" :
                preflight ? "preflight_rejected" : "interrupted");
    for (size_t i = 0; i < kDeviceCount; ++i) {
      if (i) json.raw(",");
      const auto id = kDevices[i].id;
      const CommandResult* report = nullptr;
      for (size_t j = 0; j < group->count && j < kDeviceCount; ++j) {
        const auto& entry = group->devices[j];
        if (entry.device && entry.device->id == id) { report = &entry; break; }
      }
      deviceResult(json, id, report ? commandStatus(report->status) : "not_attempted");
      if (report) radioFailure(json, *report);
      json.raw("}");
    }
  } else if (const auto* single = outcome.execution()) {
    resultStart(json, job.request.kind() == RequestKind::Calibration ? "calibration" : "target",
                executionStatus(single->status));
    deviceResult(json, job.request.deviceId(), executionStatus(single->status));
    execution(json, *single);
    json.raw("}");
  } else if (const auto* batch = outcome.batch()) {
    static const char* const statuses[] = {
      "invalid_request", "no_eligible_devices", "preflight_rejected", "completed", "interrupted"
    };
    static const char* const deviceStatuses[] = {
      "not_attempted", "skipped_off", "skipped_unknown_power", "rejected", "already_at_target", "completed", "failed"
    };
    resultStart(json, job.request.kind() == RequestKind::SelectedTargets ? "selected_targets" :
                "temperature_preference", nameOf(batch->status, statuses));
    for (size_t i = 0; i < batch->count && i < kDeviceCount; ++i) {
      if (i) json.raw(",");
      const auto& entry = batch->devices[i];
      deviceResult(json, entry.id, nameOf(entry.status, deviceStatuses));
      if (entry.status == BatchDeviceStatus::Rejected || entry.status == BatchDeviceStatus::Completed ||
          entry.status == BatchDeviceStatus::Failed) execution(json, entry.target);
      json.raw("}");
    }
  } else if (const auto* scene = outcome.scene()) {
    static const char* const statuses[] = {"invalid_request", "completed", "interrupted"};
    static const char* const deviceStatuses[] = {"not_attempted", "skipped", "completed", "failed"};
    resultStart(json, "scene", nameOf(scene->status, statuses));
    if (scene->status != SceneStatus::InvalidRequest) {
      for (size_t i = 0; i < kDeviceCount; ++i) {
        if (i) json.raw(",");
        const auto& entry = scene->devices[i];
        deviceResult(json, entry.id, nameOf(entry.status, deviceStatuses));
        if (entry.status == SceneDeviceStatus::Completed || entry.status == SceneDeviceStatus::Failed) {
          execution(json, entry.execution);
        }
        json.raw("}");
      }
    }
  } else {
    resultStart(json, "unknown", "unknown");
  }
  json.raw("]}");
}

}  // namespace

void JsonWriter::flush() {
  if (ok_ && used_) {
    ok_ = sink_(context_, chunk_, used_);
    used_ = 0;
  }
}

void JsonWriter::put(char byte) {
  if (!ok_) return;
  chunk_[used_++] = byte;
  if (used_ == sizeof(chunk_)) flush();
}

void JsonWriter::raw(const char* literal) {
  while (*literal && ok_) put(*literal++);
}

void JsonWriter::string(const char* text) {
  if (!text) { raw("null"); return; }
  put('"');
  for (size_t i = 0; i <= kMaxStringBytes && ok_; ++i) {
    const auto c = static_cast<unsigned char>(text[i]);
    if (!c) { put('"'); return; }
    if (i == kMaxStringBytes) { ok_ = false; return; }
    if (c == '"' || c == '\\') {
      put('\\');
      put(static_cast<char>(c));
    } else if (c < 0x20) {
      raw("\\u00");
      put(kHex[c >> 4]);
      put(kHex[c & 15]);
    } else {
      put(static_cast<char>(c));
    }
  }
}

void JsonWriter::number(uint32_t value) {
  char digits[10];
  size_t i = sizeof(digits);
  do {
    digits[--i] = static_cast<char>('0' + value % 10);
    value /= 10;
  } while (value);
  while (i < sizeof(digits)) put(digits[i++]);
}

void JsonWriter::finish() {
  put('\n');
  flush();
  if (ok_) ok_ = sink_(context_, nullptr, 0);
}

bool parseJobId(const char* text, HttpJobId& id) {
  if (std::strlen(text) != kJobIdLength || text[kEpochDigits] != '-') return false;
  uint64_t epoch, sequence;
  if (!readHex(text, kEpochDigits, epoch) || !readHex(text + kEpochDigits + 1, kSequenceDigits, sequence)) return false;
  id = {epoch, static_cast<RequestId>(sequence)};
  return true;
}

void writeDevices(JsonWriter& json) {
  json.raw("{\"devices\":[");
  for (size_t i = 0; i < kDeviceCount; ++i) {
    if (i) json.raw(",");
    const auto& device = kDevices[i];
    const auto& caps = device.capabilities;
    json.raw("{\"id\":");
    json.string(deviceId(device.id));
    json.raw(",\"name\":");
    json.string(device.name);
    json.raw(",\"capabilities\":{\"power\":true,\"relativeBrightness\":");
    json.boolean(caps.relativeBrightness);
    json.raw(",\"relativeTemperature\":");
    json.boolean(caps.relativeTemperature);
    json.raw(",\"nightMode\":");
    json.boolean(caps.nightMode);
    json.raw(",\"temperatureCycle\":");
    json.string(caps.temperatureCycle == TemperatureCycle::Native ? "native" : "software_presets");
    json.raw(",\"temperaturePresetsKelvin\":[");
    for (size_t p = 0; p < caps.temperaturePresetCount; ++p) {
      if (p) json.raw(",");
      json.number(caps.temperaturePresets[p].nominalKelvin);
    }
    json.raw("]},\"nativeRanges\":{\"brightness\":");
    nativeRange(json, caps.brightnessLevels);
    json.raw(",\"temperature\":");
    nativeRange(json, caps.temperatureLevels);
    json.raw("}}");
  }
  json.raw("]}");
}

void writeScenes(JsonWriter& json) {
  json.raw("{\"scenes\":[");
  for (size_t i = 0; i < kSceneCount; ++i) {
    if (i) json.raw(",");
    const auto& scene = kScenes[i];
    json.raw("{\"id\":");
    json.string(scene.key);
    json.raw(",\"name\":");
    json.string(scene.name);
    json.raw(",\"targets\":[");
    for (size_t j = 0; j < kDeviceCount; ++j) {
      if (j) json.raw(",");
      const auto id = kDevices[j].id;
      const auto& target = scene.targets[static_cast<size_t>(id)];
      json.raw("{\"deviceId\":");
      json.string(deviceId(id));
      json.raw(",\"power\":");
      json.string(target.on ? "on" : "off");
      json.raw(",\"brightnessPercent\":");
      if (target.on) json.number(target.brightnessPercent); else json.raw("null");
      json.raw("}");
    }
    json.raw("]}");
  }
  json.raw("]}");
}

void writeLighting(JsonWriter& json, const LightingReadView& state) {
  json.raw("{\"bootId\":");
  hexString(json, state.boot, kEpochDigits);
  json.raw(",\"lastFinished\":");
  hexString(json, state.snapshot.lastFinished, kSequenceDigits);
  json.raw(",\"active\":");
  json.boolean(state.active);
  json.raw(",\"temperaturePreference\":");
  // This is the selected target, never a lamp's temperature estimate.
  const auto preference = state.snapshot.preference;
  json.string(preference == TemperaturePreference::Warm ? "warm" :
              preference == TemperaturePreference::Neutral ? "neutral" : "cool");
  json.raw(",\"devices\":[");
  for (size_t i = 0; i < kDeviceCount; ++i) {
    if (i) json.raw(",");
    const auto& device = kDevices[i];
    const auto& estimateState = state.snapshot.devices[static_cast<size_t>(device.id)];
    json.raw("{\"id\":");
    json.string(deviceId(device.id));
    json.raw(",\"power\":");
    estimate(json, power(estimateState.power));
    json.raw(",\"mode\":");
    estimate(json, mode(estimateState.mode));
    json.raw(",\"brightness\":");
    levelEstimate(json, estimateState.brightness, device.capabilities.brightnessLevels);
    json.raw(",\"temperature\":");
    levelEstimate(json, estimateState.temperature, device.capabilities.temperatureLevels);
    json.raw("}");
  }
  json.raw("]}");
}

void writeJobs(JsonWriter& json, const HttpJobsView& view) {
  json.raw("{\"queue\":{\"pendingCapacity\":");
  json.number(RequestScheduler::kPendingCapacity);
  json.raw(",\"pendingAvailable\":");
  json.number(view.pendingAvailable);
  json.raw(",\"workerReady\":");
  json.boolean(view.workerReady);
  json.raw(",\"idsAvailable\":");
  json.boolean(view.idsAvailable);
  json.raw(",\"networkAdmission\":false},\"jobs\":[");
  for (size_t i = 0; i < view.count; ++i) {
    if (i) json.raw(",");
    const auto& item = view.jobs[i];
    json.raw("{\"id\":");
    jobId(json, {view.boot, item.sequence});
    json.raw(",\"status\":");
    json.string(jobState(item.state));
    json.raw("}");
  }
  json.raw("]}");
}

void writeJob(JsonWriter& json, HttpJobId id, HttpJobState state, const FinishedRequest& result) {
  json.raw("{\"id\":");
  jobId(json, id);
  json.raw(",\"status\":");
  json.string(jobState(state));
  if (state == HttpJobState::Completed || state == HttpJobState::Failed) terminalResult(json, result);
  json.raw("}");
}

}  // namespace web
}  // namespace wavora
