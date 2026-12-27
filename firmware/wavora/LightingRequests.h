#pragma once

#include "CommandService.h"

namespace wavora {

enum class RequestKind : uint8_t {
  Invalid, Individual, All, Calibration, Target, SelectedTargets, Scene, TemperaturePreference,
  SetEnabled, RecoverSettings
};

class LightingRequest;
class LightingOutcome;
// Synchronous adapter. Call once per claimed request, from the sole owner of
// CommandService, with no scheduler/state snapshot locks held.
LightingOutcome executeLightingRequest(CommandService& service, const LightingRequest& request);

// Factories select a payload shape; admission validates the supplied values.
class LightingRequest {
 public:
  static LightingRequest individual(DeviceId id, Action action);
  static LightingRequest all(Action action);
  static LightingRequest calibration(DeviceId id, CalibrationKind kind);
  static LightingRequest target(DeviceId id, LightingDimension dimension, int percent);
  static LightingRequest selectedTargets(DeviceSelection selection, LightingDimension dimension, int percent);
  static LightingRequest scene(SceneId id);
  static LightingRequest temperature(TemperaturePreference preference, DeviceSelection selection);
  static LightingRequest setEnabled(DeviceId id, bool enabled);
  static LightingRequest recoverSettings();

  RequestKind kind() const { return kind_; }
  DeviceId deviceId() const { return device_; }  // Individual, calibration, target, or enable.
  SceneId sceneId() const { return scene_; }
  CalibrationKind calibrationKind() const { return calibration_; }
  bool enabled() const { return enabled_; }
  bool valid() const;
  bool sameAs(const LightingRequest& other) const;

 private:
  friend LightingOutcome executeLightingRequest(CommandService&, const LightingRequest&);

  RequestKind kind_ = RequestKind::Invalid;
  DeviceId device_ = DeviceId::Light01;
  Action action_ = Action::Count;
  CalibrationKind calibration_ = CalibrationKind::Full;
  LightingDimension dimension_ = LightingDimension::Brightness;
  DeviceSelection selection_;
  SceneId scene_ = SceneId::Invalid;
  TemperaturePreference temperature_ = TemperaturePreference::Warm;
  int percent_ = 0;
  bool enabled_ = true;
};

struct GroupCommandResult {
  size_t count;
  // Reports in execution order; missing devices were not attempted. A group
  // preflight refusal contains only the blocking device report, with no sends.
  CommandResult devices[kDeviceCount];
};

// One bounded, tagged outcome. Accessors return null for other shapes.
class LightingOutcome {
 public:
  LightingOutcome() = default;
  RequestKind kind() const { return kind_; }
  bool succeeded() const;
  const CommandResult* individual() const;
  const GroupCommandResult* group() const;
  const ExecutionResult* execution() const;
  const BatchResult* batch() const;
  const SceneResult* scene() const;
  const SettingsResult* settings() const;

 private:
  friend LightingOutcome executeLightingRequest(CommandService&, const LightingRequest&);
  explicit LightingOutcome(CommandResult value) : kind_(RequestKind::Individual), data_(value) {}
  explicit LightingOutcome(GroupCommandResult value) : kind_(RequestKind::All), data_(value) {}
  LightingOutcome(RequestKind kind, ExecutionResult value) : kind_(kind), data_(value) {}
  LightingOutcome(RequestKind kind, BatchResult value) : kind_(kind), data_(value) {}
  explicit LightingOutcome(SceneResult value) : kind_(RequestKind::Scene), data_(value) {}
  LightingOutcome(RequestKind kind, SettingsResult value) : kind_(kind), data_(value) {}

  RequestKind kind_ = RequestKind::Invalid;
  union Data {
    Data() : individual{} {}
    explicit Data(CommandResult value) : individual(value) {}
    explicit Data(GroupCommandResult value) : group(value) {}
    explicit Data(ExecutionResult value) : execution(value) {}
    explicit Data(BatchResult value) : batch(value) {}
    explicit Data(SceneResult value) : scene(value) {}
    explicit Data(SettingsResult value) : settings(value) {}

    CommandResult individual;
    GroupCommandResult group;
    ExecutionResult execution;
    BatchResult batch;
    SceneResult scene;
    SettingsResult settings;
  } data_;
};

}  // namespace wavora
