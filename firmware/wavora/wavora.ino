#include <Arduino.h>

#include "AdminSerial.h"
#include "HttpServer.h"
#include "LightingWorker.h"
#include "SerialLineParser.h"
#include "WifiManager.h"

using namespace wavora;

static LightingWorker worker;
static WifiManager wifi;
static SerialLineParser serialParser;
static constexpr size_t kSerialBytesPerLoop = 16;

void reportRadioError(const wavora::RadioResult& result) {
  if (result.code != 0) {
    Serial.printf("Radio error: %d\n", result.code);
  }
  if (result.outcome == RadioOutcome::FailedBeforeEmission) {
    Serial.println("Command waveform not emitted.");
  } else if (result.outcome == RadioOutcome::Uncertain) {
    Serial.println("Transmission outcome uncertain; lamp state unknown.");
  }
  if (result.cleanupCode != 0) {
    Serial.printf("Radio cleanup error: %d\n", result.cleanupCode);
  }
  if (!result.available) {
    Serial.println("Radio unavailable; power-cycle controller and radio.");
  }
}

void reportCommand(const wavora::CommandResult& result) {
  switch (result.status) {
    case CommandStatus::Sent:
      Serial.printf("%s -> %s | 0x%06lX\n",
                    deviceDisplayName(result.device->id),
                    actionName(result.action),
                    static_cast<unsigned long>(result.word));
      return;
    case CommandStatus::UnknownDevice:
      Serial.println("Unknown device.");
      return;
    case CommandStatus::InvalidAction:
      Serial.println("Unknown action.");
      return;
    case CommandStatus::UnsupportedCommand:
      Serial.println("Unsupported command.");
      return;
    case CommandStatus::CycleUnknown:
      Serial.println("LED strip cycle unknown; use 4w, 4c, or 4n to reset it.");
      return;
    case CommandStatus::RadioError:
      reportRadioError(result.radio);
      return;
  }
}

void printMenu() {
  Serial.println("\n===== WAVORA =====");
  Serial.println("Atmosphere, engineered.");

  Serial.println("\nDEVICES:");
  for (const auto& device : kDevices) {
    Serial.printf("%c = %s\n", device.serialKey, deviceDisplayName(device.id));
  }
  Serial.println("a = All lights");

  Serial.println("\nACTIONS:");
  Serial.println("1 = ON");
  Serial.println("0 = OFF");
  Serial.println("+ = Brighter");
  Serial.println("- = Dimmer");
  Serial.println("w = Warmer");
  Serial.println("c = Cooler");
  Serial.println("t = Cycle temperature");
  Serial.println("n = Night light");

  Serial.println("\nExamples: 11, 10, 2+, 3-, 4w, a0");
  Serial.println("m = Show menu");
  Serial.println("=====================");
}

void setup() {
  prepareAdminSerial();  // Collect boot entropy before any Wi-Fi or RF initialization.
  Serial.begin(115200);
  delay(1500);
  worker.start();
  printMenu();
}

static void reportLevel(const char* label, uint8_t level, uint8_t levels) {
  uint8_t percent;
  if (nativeLevelToPercent(level, levels, percent)) {
    Serial.printf("%s: estimated %u%% (native %u/%u)\n", label,
                  static_cast<unsigned int>(percent), static_cast<unsigned int>(level),
                  static_cast<unsigned int>(levels - 1));
  } else {
    Serial.printf("%s: unknown\n", label);
  }
}

static void reportSnapshot(const WorkerStatus& status) {
  const auto lastFinished = static_cast<unsigned long>(status.snapshot.lastFinished);
  if (status.queue.activeId != kNoRequest) {
    Serial.printf("Last published snapshot (through request %lu); request %lu in progress.\n",
                  lastFinished, static_cast<unsigned long>(status.queue.activeId));
  } else {
    Serial.printf("Last published snapshot (through request %lu); no active request.\n", lastFinished);
  }
}

static void reportState(const wavora::Device& device) {
  const auto status = worker.status();
  reportSnapshot(status);
  const auto& state = status.snapshot.devices[static_cast<size_t>(device.id)];
  const char* power = state.power == EstimatedPower::On ? "estimated on"
    : state.power == EstimatedPower::Off ? "estimated off" : "unknown";
  const char* mode = state.mode == EstimatedMode::Normal ? "estimated normal"
    : state.mode == EstimatedMode::Night ? "estimated night" : "unknown";
  Serial.printf("%s state (not acknowledged)\nPower: %s\nMode: %s\n", deviceDisplayName(device.id), power, mode);
  reportLevel("Brightness", state.brightness, device.capabilities.brightnessLevels);
  reportLevel("Temperature", state.temperature, device.capabilities.temperatureLevels);
}

static const char* refusalText(wavora::PlanStatus status) {
  switch (status) {
    case PlanStatus::UnsupportedCapability: return "unsupported capability";
    case PlanStatus::DeviceNotEstimatedOn: return "device is not estimated on";
    case PlanStatus::NormalModeNotEstablished: return "estimated normal mode is not established";
    case PlanStatus::UnknownCurrentLevel: return "estimated level is unknown; calibrate explicitly";
    default: return "invalid request";
  }
}

static void reportExecution(const char* operation, const wavora::ExecutionResult& result) {
  switch (result.status) {
    case ExecutionStatus::Completed:
      Serial.printf("%s complete (estimated; not acknowledged): %u commands sent.\n",
                    operation, static_cast<unsigned int>(result.sentCount));
      break;
    case ExecutionStatus::AlreadyAtTarget:
      Serial.println("Already at estimated target; no command sent.");
      break;
    case ExecutionStatus::UnknownDevice:
      Serial.println("Unknown device.");
      break;
    case ExecutionStatus::Rejected:
      Serial.printf("%s refused: %s.\n", operation, refusalText(result.refusal));
      break;
    case ExecutionStatus::CommandFailed:
      reportCommand(result.lastCommand);
      Serial.printf("%s failed after %u successful sends; sequence stopped.\n",
                    operation, static_cast<unsigned int>(result.sentCount));
      break;
    case ExecutionStatus::StateChanged:
      Serial.printf("%s stopped: estimate no longer matches the sequence.\n", operation);
      break;
  }
}

static void reportBatchDevices(const wavora::BatchResult& batch, const char* operation) {
  for (size_t i = 0; i < batch.count; ++i) {
    const auto& result = batch.devices[i];
    Serial.printf("%s: ", deviceDisplayName(result.id));
    switch (result.status) {
      case BatchDeviceStatus::NotAttempted: Serial.println("not attempted."); break;
      case BatchDeviceStatus::SkippedOff: Serial.println("skipped; estimated off."); break;
      case BatchDeviceStatus::SkippedUnknownPower: Serial.println("skipped; power unknown."); break;
      case BatchDeviceStatus::AlreadyAtTarget: Serial.println("already at estimated target; no command sent."); break;
      case BatchDeviceStatus::Rejected:
      case BatchDeviceStatus::Completed:
      case BatchDeviceStatus::Failed:
        reportExecution(operation, result.target);
        break;
    }
  }
}

static void reportBatch(const wavora::BatchResult& batch) {
  switch (batch.status) {
    case BatchStatus::InvalidRequest: Serial.println("Invalid selected target."); break;
    case BatchStatus::NoEligibleDevices: Serial.println("No selected devices estimated on."); break;
    case BatchStatus::PreflightRejected: Serial.println("Selected target refused in preflight; no commands sent."); break;
    case BatchStatus::Completed: Serial.println("Selected target complete (estimated; not acknowledged)."); break;
    case BatchStatus::Interrupted: Serial.println("Selected target interrupted; remaining commands stopped."); break;
  }
  reportBatchDevices(batch, "Target");
}

static void reportTemperaturePreference(TemperaturePreference preference) {
  const char* name = preference == TemperaturePreference::Warm ? "Warm"
    : preference == TemperaturePreference::Neutral ? "Neutral" : "Cool";
  Serial.printf("Selected temperature preference: %s (%u%%); not a lamp state.\n",
                name, static_cast<unsigned int>(preference));
}

static void reportTemperatureResult(const BatchResult& batch, TemperaturePreference preference) {
  switch (batch.status) {
    case BatchStatus::InvalidRequest: Serial.println("Invalid temperature preference request."); break;
    case BatchStatus::NoEligibleDevices: Serial.println("No selected devices estimated on; preference updated only."); break;
    case BatchStatus::PreflightRejected: Serial.println("Temperature refused in preflight; no commands sent."); break;
    case BatchStatus::Completed: Serial.println("Temperature request complete (estimated; not acknowledged)."); break;
    case BatchStatus::Interrupted: Serial.println("Temperature request interrupted; lamps may differ from preference."); break;
  }
  reportBatchDevices(batch, "Temperature");
  reportTemperaturePreference(preference);
}

static void submitRequest(const LightingRequest& request) {
  const auto admission = worker.submit(request);
  if (!admission.available) {
    Serial.println("Request rejected: lighting worker unavailable.");
    return;
  }
  switch (admission.request.status) {
    case AdmissionStatus::Accepted:
      Serial.printf("Request %lu accepted.\n", static_cast<unsigned long>(admission.request.id));
      break;
    case AdmissionStatus::InvalidRequest: Serial.println("Request rejected: invalid request."); break;
    case AdmissionStatus::QueueFull: Serial.println("Request rejected: pending queue full."); break;
    case AdmissionStatus::IdExhausted: Serial.println("Request rejected: request IDs exhausted."); break;
  }
}

static void handleLightingRequest(const wavora::SerialLine& line) {
  if (line.device == 'a' &&
      (line.kind == SerialLineKind::SetBrightness || line.kind == SerialLineKind::SetTemperature)) {
    const auto dimension = line.kind == SerialLineKind::SetBrightness
      ? LightingDimension::Brightness : LightingDimension::Temperature;
    submitRequest(LightingRequest::selectedTargets(line.selection, dimension, line.percent));
    return;
  }
  const Device* device = findDeviceBySerialKey(line.device);
  if (device == nullptr) {
    Serial.println("Use an individual device key: 1, 2, 3, or 4.");
    return;
  }
  switch (line.kind) {
    case SerialLineKind::State:
      reportState(*device);
      break;
    case SerialLineKind::Calibrate:
      submitRequest(LightingRequest::calibration(device->id, CalibrationKind::Full));
      break;
    case SerialLineKind::CalibrateBrightness:
      submitRequest(LightingRequest::calibration(device->id, CalibrationKind::BrightnessOnly));
      break;
    case SerialLineKind::SetBrightness:
    case SerialLineKind::SetTemperature: {
      const auto dimension = line.kind == SerialLineKind::SetBrightness
        ? LightingDimension::Brightness : LightingDimension::Temperature;
      submitRequest(LightingRequest::target(device->id, dimension, line.percent));
      break;
    }
    default:
      break;
  }
}

static void reportScene(wavora::SceneId id, const SceneResult& result) {
  if (result.status == SceneStatus::InvalidRequest) {
    Serial.println("Invalid scene request.");
    return;
  }
  Serial.printf("Scene %s %s.\n", findScene(id)->name,
                result.status == SceneStatus::Completed ? "complete (estimated; not acknowledged)" : "interrupted");
  for (size_t i = 0; i < result.count; ++i) {
    const auto& device = result.devices[i];
    Serial.printf("%s: ", deviceDisplayName(device.id));
    switch (device.status) {
      case SceneDeviceStatus::Skipped: Serial.println("skipped; estimated at scene target."); break;
      case SceneDeviceStatus::NotAttempted: Serial.println("not attempted."); break;
      case SceneDeviceStatus::Completed:
      case SceneDeviceStatus::Failed:
        reportExecution("Scene target", device.execution);
        break;
    }
  }
}

static const char* healthName(WorkerHealth health) {
  switch (health) {
    case WorkerHealth::Starting: return "starting";
    case WorkerHealth::Ready: return "ready";
    case WorkerHealth::RadioInitFailed: return "running; radio initialization failed";
    case WorkerHealth::StartFailed: return "unavailable; worker initialization failed";
    case WorkerHealth::InternalFault: return "unavailable; result publication failed";
  }
  return "unknown";
}

static void reportJobs() {
  const auto status = worker.status();
  const auto& queue = status.queue;
  Serial.printf("Lighting worker: %s.\n", healthName(status.health));
  if (queue.activeId == kNoRequest) Serial.println("Active: none.");
  else Serial.printf("Active: %lu.\n", static_cast<unsigned long>(queue.activeId));
  Serial.printf("Pending: %u/%u%s", static_cast<unsigned int>(queue.pendingCount),
                static_cast<unsigned int>(RequestScheduler::kPendingCapacity),
                queue.pendingCount == RequestScheduler::kPendingCapacity ? " (full)" : "");
  for (size_t i = 0; i < queue.pendingCount; ++i) {
    Serial.printf(" %lu", static_cast<unsigned long>(queue.pending[i]));
  }
  Serial.println(".");
  Serial.printf("Retained results: %u/%u%s.\n", static_cast<unsigned int>(queue.resultCount),
                static_cast<unsigned int>(RequestScheduler::kResultCapacity),
                queue.resultCount == RequestScheduler::kResultCapacity ? " (worker waits for drain)" : "");
  Serial.printf("Heap free: %lu bytes (before worker: %lu); last sampled worker stack minimum free: %lu bytes%s.\n",
                static_cast<unsigned long>(ESP.getFreeHeap()), static_cast<unsigned long>(status.initialFreeHeap),
                static_cast<unsigned long>(status.stackHeadroom),
                status.health == WorkerHealth::Starting || status.health == WorkerHealth::StartFailed
                  ? " (not sampled)" : "");
}

static const char* wifiStateName(WifiState state) {
  switch (state) {
    case WifiState::Disabled: return "disabled (no complete local configuration)";
    case WifiState::Starting: return "starting station";
    case WifiState::Connecting: return "connecting";
    case WifiState::Connected: return "connected";
    case WifiState::Failed: return "connection failed";
    case WifiState::TimedOut: return "connection timed out";
    case WifiState::Disconnected: return "disconnected";
  }
  return "unknown";
}

static void reportNetwork() {
  const auto status = wifi.status();
  Serial.printf("Wi-Fi: %s.\n", wifiStateName(status.state));
  if (status.state == WifiState::Connected) {
    if (status.ip[0] || status.ip[1] || status.ip[2] || status.ip[3]) {
      Serial.printf("Local IPv4: %u.%u.%u.%u\n",
                    static_cast<unsigned>(status.ip[0]), static_cast<unsigned>(status.ip[1]),
                    static_cast<unsigned>(status.ip[2]), static_cast<unsigned>(status.ip[3]));
    }
    if (status.rssi != 0) Serial.printf("Signal: %ld dBm\n", static_cast<long>(status.rssi));
    else Serial.println("Signal: unavailable.");
  }
  if (status.shutdownFailed) Serial.println("Wi-Fi station shutdown failed; automatic retries halted.");
  Serial.printf("Wi-Fi retry count: %lu.\n", static_cast<unsigned long>(status.retryCount));
  if (status.retryScheduled) {
    Serial.printf("Next Wi-Fi retry: %lu ms.\n", static_cast<unsigned long>(status.retryInMs));
  } else {
    Serial.println("Next Wi-Fi retry: not scheduled.");
  }
  const char* discovery = "inactive";
  if (status.discovery == DiscoveryState::Available) discovery = "available (registered locally)";
  if (status.discovery == DiscoveryState::Failed) discovery = "failed (retrying while connected)";
  Serial.printf("mDNS: %s.local — %s.\n", kDiscoveryHostname, discovery);
  switch (httpServerState()) {
    case HttpServerState::WaitingForStation:
      Serial.println(status.state == WifiState::Disabled ? "HTTP: disabled." : "HTTP: waiting for station IPv4.");
      break;
    case HttpServerState::Starting: Serial.println("HTTP: starting."); break;
    case HttpServerState::Serving: Serial.println("HTTP: listening."); break;
    case HttpServerState::StartFailed: Serial.println("HTTP: start failed; waiting for a new station address."); break;
    case HttpServerState::StopFailed: Serial.println("HTTP: stop failed; restart halted until reboot."); break;
    case HttpServerState::TaskFailed: Serial.println("HTTP: supervisor unavailable until reboot."); break;
  }
  if (status.state != WifiState::Disabled) {
    Serial.printf("Heap free: %lu bytes (before Wi-Fi: %lu).\n", static_cast<unsigned long>(ESP.getFreeHeap()),
                  static_cast<unsigned long>(status.heapBeforeStart));
  } else {
    Serial.printf("Heap free: %lu bytes.\n", static_cast<unsigned long>(ESP.getFreeHeap()));
  }
}

static void reportFinished(const FinishedRequest& finished) {
  Serial.printf("Request %lu %s.\n", static_cast<unsigned long>(finished.id),
                finished.state == RequestState::Completed ? "completed" : "failed");
  const auto& outcome = finished.outcome;
  switch (outcome.kind()) {
    case RequestKind::Individual: reportCommand(*outcome.individual()); break;
    case RequestKind::All: {
      const auto& group = *outcome.group();
      for (size_t i = 0; i < group.count; ++i) reportCommand(group.devices[i]);
      for (const auto& device : kDevices) {
        bool reported = false;
        for (size_t i = 0; i < group.count; ++i) reported |= group.devices[i].device == &device;
        if (!reported) Serial.printf("%s: not attempted.\n", deviceDisplayName(device.id));
      }
      break;
    }
    case RequestKind::Calibration:
      reportExecution(finished.request.calibrationKind() == CalibrationKind::Full ? "Calibration"
                      : "Brightness calibration", *outcome.execution());
      break;
    case RequestKind::Target: reportExecution("Target", *outcome.execution()); break;
    case RequestKind::SelectedTargets: reportBatch(*outcome.batch()); break;
    case RequestKind::Scene: reportScene(finished.request.sceneId(), *outcome.scene()); break;
    case RequestKind::TemperaturePreference: reportTemperatureResult(*outcome.batch(), finished.preference); break;
    case RequestKind::Invalid: break;
  }
}

static void serviceWorkerOutput() {
  static auto lastHealth = WorkerHealth::Starting;
  const auto status = worker.status();
  if (status.health != lastHealth) {
    if (status.health == WorkerHealth::RadioInitFailed) reportRadioError(status.radioInit);
    if (status.health == WorkerHealth::StartFailed || status.health == WorkerHealth::InternalFault) {
      Serial.printf("Lighting worker: %s.\n", healthName(status.health));
    }
    lastHealth = status.health;
  }
  FinishedRequest finished{};
  // Limit output work per pass, even if the worker refills results immediately.
  for (size_t i = 0; i < RequestScheduler::kResultCapacity && worker.consumeNext(finished); ++i) {
    reportFinished(finished);
  }
}

static void handleSerialLine(const SerialLine& line) {
  switch (line.kind) {
    case SerialLineKind::Pending:
      return;
    case SerialLineKind::Menu:
      printMenu();
      return;
    case SerialLineKind::Scene:
      submitRequest(LightingRequest::scene(line.scene));
      return;
    case SerialLineKind::QueryTemperaturePreference: {
      const auto status = worker.status();
      reportSnapshot(status);
      reportTemperaturePreference(status.snapshot.preference);
      return;
    }
    case SerialLineKind::Jobs:
      reportJobs();
      return;
    case SerialLineKind::Net:
      reportNetwork();
      return;
    case SerialLineKind::Admin:
      startAdminCommand(static_cast<admin::Operation>(line.action));
      return;
    case SerialLineKind::SetTemperaturePreference:
      submitRequest(LightingRequest::temperature(line.temperature, line.selection));
      return;
    case SerialLineKind::InvalidLength:
      Serial.println("Enter a two-character command.");
      return;
    case SerialLineKind::InvalidByte:
      Serial.println("Invalid character in command.");
      return;
    case SerialLineKind::InvalidExtended:
      Serial.println("Invalid lighting request.");
      return;
    case SerialLineKind::TooLong:
      Serial.println("Command line too long.");
      return;
    case SerialLineKind::Command:
      break;
    case SerialLineKind::State:
    case SerialLineKind::Calibrate:
    case SerialLineKind::CalibrateBrightness:
    case SerialLineKind::SetBrightness:
    case SerialLineKind::SetTemperature:
      handleLightingRequest(line);
      return;
  }

  Action action;
  if (!parseAction(line.action, action)) {
    Serial.println("Unknown action.");
    return;
  }
  if (line.device == 'a') {
    submitRequest(LightingRequest::all(action));
    return;
  }
  const Device* light = findDeviceBySerialKey(line.device);
  if (light == nullptr) {
    Serial.println("Unknown device.");
    return;
  }
  submitRequest(LightingRequest::individual(light->id, action));
}

void loop() {
  wifi.poll();
  pollHttpServer(wifi, worker);
  serviceWorkerOutput();
  pollAdminSerial();
  for (size_t readCount = 0; readCount < kSerialBytesPerLoop; ++readCount) {
    if (!Serial.available()) {
      delay(10);
      return;
    }
    const int byte = Serial.read();
    if (byte < 0) return;
    if (consumeAdminByte(static_cast<uint8_t>(byte))) {
      if (byte == '\n') return;
      continue;
    }
    const SerialLine line = serialParser.push(static_cast<uint8_t>(byte));
    if (line.kind != SerialLineKind::Pending) {
      handleSerialLine(line);
      return;
    }
  }
}
