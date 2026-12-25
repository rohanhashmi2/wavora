#include <Arduino.h>

#include "CommandService.h"
#include "RfTransmitter.h"
#include "SerialLineParser.h"

using namespace wavora;

static CommandService commands;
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
                    result.device->name,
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
      Serial.println("LED strip cycle unknown; use tw, tc, or tn to reset it.");
      return;
    case CommandStatus::RadioError:
      reportRadioError(result.radio);
      return;
  }
}

void printMenu() {
  Serial.println("\n===== WAVORA V2 =====");
  Serial.println("Atmosphere, engineered.");

  Serial.println("\nDEVICES:");
  Serial.println("r = Corner Right");
  Serial.println("l = Corner Left");
  Serial.println("s = Spiral Lamp");
  Serial.println("t = LED Strip");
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

  Serial.println("\nExamples: r+, lw, s0, t1");
  Serial.println("m = Show menu");
  Serial.println("=====================");
}

void setup() {
  Serial.begin(115200);
  delay(1500);

  const RadioResult radio = rf::begin();
  if (radio.outcome != RadioOutcome::Ready) reportRadioError(radio);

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

static void reportState(const wavora::Device& device) {
  const auto& state = *commands.estimatedState(device.id);
  const char* power = state.power == EstimatedPower::On ? "estimated on"
    : state.power == EstimatedPower::Off ? "estimated off" : "unknown";
  const char* mode = state.mode == EstimatedMode::Normal ? "estimated normal"
    : state.mode == EstimatedMode::Night ? "estimated night" : "unknown";
  Serial.printf("%s state (not acknowledged)\nPower: %s\nMode: %s\n", device.name, power, mode);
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
    Serial.printf("%s: ", findDeviceById(result.id)->name);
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

static void reportTemperaturePreference() {
  const auto preference = commands.temperaturePreference();
  const char* name = preference == TemperaturePreference::Warm ? "Warm"
    : preference == TemperaturePreference::Neutral ? "Neutral" : "Cool";
  Serial.printf("Selected temperature preference: %s (%u%%); not a lamp state.\n",
                name, static_cast<unsigned int>(preference));
}

static void handleTemperaturePreference(const wavora::SerialLine& line) {
  const auto batch = commands.setTemperaturePreference(line.temperature, line.selection);
  switch (batch.status) {
    case BatchStatus::InvalidRequest: Serial.println("Invalid temperature preference request."); break;
    case BatchStatus::NoEligibleDevices: Serial.println("No selected devices estimated on; preference updated only."); break;
    case BatchStatus::PreflightRejected: Serial.println("Temperature refused in preflight; no commands sent."); break;
    case BatchStatus::Completed: Serial.println("Temperature request complete (estimated; not acknowledged)."); break;
    case BatchStatus::Interrupted: Serial.println("Temperature request interrupted; lamps may differ from preference."); break;
  }
  reportBatchDevices(batch, "Temperature");
  reportTemperaturePreference();
}

static void handleLightingRequest(const wavora::SerialLine& line) {
  if (line.device == 'a' &&
      (line.kind == SerialLineKind::SetBrightness || line.kind == SerialLineKind::SetTemperature)) {
    const auto dimension = line.kind == SerialLineKind::SetBrightness
      ? LightingDimension::Brightness : LightingDimension::Temperature;
    reportBatch(commands.executeSelectedTargets(line.selection, dimension, line.percent));
    return;
  }
  const Device* device = findDeviceBySerialKey(line.device);
  if (device == nullptr) {
    Serial.println("Use an individual device key: r, l, s, or t.");
    return;
  }
  switch (line.kind) {
    case SerialLineKind::State:
      reportState(*device);
      break;
    case SerialLineKind::Calibrate:
      reportExecution("Calibration", commands.calibrate(device->id, CalibrationKind::Full));
      break;
    case SerialLineKind::CalibrateBrightness:
      reportExecution("Brightness calibration", commands.calibrate(device->id, CalibrationKind::BrightnessOnly));
      break;
    case SerialLineKind::SetBrightness:
    case SerialLineKind::SetTemperature: {
      const auto dimension = line.kind == SerialLineKind::SetBrightness
        ? LightingDimension::Brightness : LightingDimension::Temperature;
      reportExecution("Target", commands.executeTarget(device->id, dimension, line.percent));
      break;
    }
    default:
      break;
  }
}

static void handleScene(wavora::SceneId id) {
  const auto result = commands.activateScene(id);
  if (result.status == SceneStatus::InvalidRequest) {
    Serial.println("Invalid scene request.");
    return;
  }
  Serial.printf("Scene %s %s.\n", findScene(id)->name,
                result.status == SceneStatus::Completed ? "complete (estimated; not acknowledged)" : "interrupted");
  for (const auto& device : result.devices) {
    Serial.printf("%s: ", findDeviceById(device.id)->name);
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

static void handleSerialLine(const SerialLine& line) {
  switch (line.kind) {
    case SerialLineKind::Pending:
      return;
    case SerialLineKind::Menu:
      printMenu();
      return;
    case SerialLineKind::Scene:
      handleScene(line.scene);
      return;
    case SerialLineKind::QueryTemperaturePreference:
      reportTemperaturePreference();
      return;
    case SerialLineKind::SetTemperaturePreference:
      handleTemperaturePreference(line);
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
    commands.executeAll(action, reportCommand);
    return;
  }
  const Device* light = findDeviceBySerialKey(line.device);
  if (light == nullptr) {
    Serial.println("Unknown device.");
    return;
  }
  reportCommand(commands.execute(light->id, action));
  delay(10);
}

void loop() {
  for (size_t readCount = 0; readCount < kSerialBytesPerLoop; ++readCount) {
    if (!Serial.available()) {
      delay(10);
      return;
    }
    const int byte = Serial.read();
    if (byte < 0) return;
    const SerialLine line = serialParser.push(static_cast<uint8_t>(byte));
    if (line.kind != SerialLineKind::Pending) {
      handleSerialLine(line);
      return;
    }
  }
}
