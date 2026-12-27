#include "RestWrite.h"

#include <cstring>

namespace wavora {
namespace web {
namespace {

struct Text {
  const char* data;
  size_t size;
  bool is(const char* value) const {
    return std::strlen(value) == size && std::memcmp(data, value, size) == 0;
  }
};

class Cursor {
 public:
  Cursor(const char* data, size_t size) : next_(data), end_(data + size) {}
  bool take(char c) {
    space();
    if (next_ == end_ || *next_ != c) return false;
    ++next_;
    return true;
  }
  bool end() { space(); return next_ == end_; }
  bool text(Text& result) {
    if (!take('"')) return false;
    const auto* start = next_;
    while (next_ != end_ && *next_ != '"') {
      const auto c = static_cast<unsigned char>(*next_++);
      if (c < 0x20 || c > 0x7e || c == '\\' || next_ - start > 24) return false;
    }
    if (next_ == end_) return false;
    result = {start, static_cast<size_t>(next_ - start)};
    ++next_;
    return true;
  }
  bool percent(int& result) {
    space();
    if (next_ == end_ || !digit(*next_)) return false;
    result = *next_++ - '0';
    if (result == 0) return next_ == end_ || !digit(*next_);
    while (next_ != end_ && digit(*next_)) {
      result = 10 * result + *next_++ - '0';
      if (result > 100) return false;
    }
    return true;
  }
  bool flag(bool& result) {
    space();
    if (end_ - next_ >= 4 && std::memcmp(next_, "true", 4) == 0) {
      next_ += 4;
      result = true;
      return true;
    }
    if (end_ - next_ >= 5 && std::memcmp(next_, "false", 5) == 0) {
      next_ += 5;
      result = false;
      return true;
    }
    return false;
  }

 private:
  static bool digit(char c) { return c >= '0' && c <= '9'; }
  void space() {
    while (next_ != end_ && (*next_ == ' ' || *next_ == '\t' || *next_ == '\n' || *next_ == '\r')) ++next_;
  }
  const char* next_;
  const char* end_;
};

const Device* device(Text text) {
  for (const auto& entry : kDevices) if (text.is(deviceKey(entry.id))) return &entry;
  return nullptr;
}

bool selection(Cursor& json, DeviceSelection& devices) {
  if (!json.take('[')) return false;
  do {
    Text id{};
    if (!json.text(id)) return false;
    const auto* entry = device(id);
    if (!entry || !devices.add(entry->id)) return false;
  } while (json.take(','));
  return json.take(']');
}

bool supported(const Device& entry, Action action) {
  switch (action) {
    case Action::On:
    case Action::Off: return true;
    case Action::Brighter:
    case Action::Dimmer: return entry.capabilities.relativeBrightness;
    case Action::Warmer:
    case Action::Cooler: return entry.capabilities.relativeTemperature;
    case Action::Cycle: return entry.capabilities.temperatureCycle == TemperatureCycle::Native ||
                               entry.capabilities.temperaturePresetCount != 0;
    case Action::Night: return entry.capabilities.nightMode;
    default: return false;
  }
}

enum Field : uint8_t {
  ActionField = 1, Dimension = 2, Percent = 4, Devices = 8, Power = 16, Preference = 32, Kind = 64, Enabled = 128
};

uint8_t required(MutationKind kind) {
  switch (kind) {
    case MutationKind::Action: return ActionField;
    case MutationKind::Target: return Dimension | Percent;
    case MutationKind::Targets: return Dimension | Percent | Devices;
    case MutationKind::Power: return Power;
    case MutationKind::Preference: return Preference;
    case MutationKind::Calibration: return Kind;
    case MutationKind::Enabled: return Enabled;
    default: return 0;
  }
}

uint8_t field(Text name) {
  if (name.is("action")) return ActionField;
  if (name.is("dimension")) return Dimension;
  if (name.is("percent")) return Percent;
  if (name.is("deviceIds")) return Devices;
  if (name.is("power")) return Power;
  if (name.is("preference")) return Preference;
  if (name.is("kind")) return Kind;
  if (name.is("enabled")) return Enabled;
  return 0;
}

}  // namespace

MutationRoute mutationRoute(const char* uri) {
  if (std::strcmp(uri, "/api/v1/targets") == 0) return {MutationKind::Targets, nullptr, 0};
  if (std::strcmp(uri, "/api/v1/master/power") == 0) return {MutationKind::Power, nullptr, 0};
  if (std::strcmp(uri, "/api/v1/temperature-preference") == 0) return {MutationKind::Preference, nullptr, 0};
  constexpr char kDevicesPath[] = "/api/v1/devices/";
  constexpr char kScenesPath[] = "/api/v1/scenes/";
  const bool isDevice = std::strncmp(uri, kDevicesPath, sizeof(kDevicesPath) - 1) == 0;
  const bool isScene = std::strncmp(uri, kScenesPath, sizeof(kScenesPath) - 1) == 0;
  if (!isDevice && !isScene) return {MutationKind::None, nullptr, 0};
  const char* id = uri + (isDevice ? sizeof(kDevicesPath) - 1 : sizeof(kScenesPath) - 1);
  const char* suffix = std::strchr(id, '/');
  if (!suffix) return {MutationKind::None, nullptr, 0};
  MutationKind kind = MutationKind::None;
  if (isDevice) {
    if (std::strcmp(suffix, "/actions") == 0) kind = MutationKind::Action;
    else if (std::strcmp(suffix, "/targets") == 0) kind = MutationKind::Target;
    else if (std::strcmp(suffix, "/calibrations") == 0) kind = MutationKind::Calibration;
    else if (std::strcmp(suffix, "/enabled") == 0) kind = MutationKind::Enabled;
  } else if (std::strcmp(suffix, "/activate") == 0) {
    kind = MutationKind::Scene;
  }
  return {kind, id, static_cast<size_t>(suffix - id)};
}

bool parseMutation(MutationRoute route, const char* body, size_t size, LightingRequest& request) {
  if (!body || size == 0 || size > kMutationBodyMax) return false;
  Cursor json(body, size);
  if (!json.take('{')) return false;
  const auto mandatory = required(route.kind);
  const auto allowed = mandatory | (route.kind == MutationKind::Preference ? Devices : 0);
  uint8_t seen = 0;
  Text value{}, dimension{};
  int percent = 0;
  bool enabled = false;
  DeviceSelection devices;
  if (!json.take('}')) {
    do {
      Text key{};
      if (!json.text(key) || !json.take(':')) return false;
      const auto bit = field(key);
      if ((allowed & bit) == 0 || (seen & bit) != 0) return false;
      seen |= bit;
      if (bit == Devices) {
        if (!selection(json, devices)) return false;
      } else if (bit == Percent) {
        if (!json.percent(percent)) return false;
      } else if (bit == Enabled) {
        if (!json.flag(enabled)) return false;
      } else if (!json.text(bit == Dimension ? dimension : value)) return false;
    } while (json.take(','));
    if (!json.take('}')) return false;
  }
  if (!json.end() || (seen & mandatory) != mandatory) return false;

  const Text id{route.id, route.idLength};
  const auto* entry = route.kind == MutationKind::Action || route.kind == MutationKind::Target ||
                      route.kind == MutationKind::Calibration || route.kind == MutationKind::Enabled
    ? device(id) : nullptr;
  switch (route.kind) {
    case MutationKind::Action: {
      constexpr const char* kActions[] = {"on", "off", "brighter", "dimmer", "warmer", "cooler", "cycle", "night"};
      static_assert(sizeof(kActions) / sizeof(kActions[0]) == kActionCount, "Action mapping");
      for (size_t i = 0; entry && i < kActionCount; ++i) {
        if (value.is(kActions[i]) && supported(*entry, static_cast<Action>(i))) {
          request = LightingRequest::individual(entry->id, static_cast<Action>(i));
          return true;
        }
      }
      return false;
    }
    case MutationKind::Target:
    case MutationKind::Targets: {
      const bool brightness = dimension.is("brightness");
      if (!brightness && !dimension.is("temperature")) return false;
      const auto dim = brightness ? LightingDimension::Brightness : LightingDimension::Temperature;
      if (route.kind == MutationKind::Target) {
        if (!entry || !(brightness ? entry->capabilities.relativeBrightness : entry->capabilities.relativeTemperature)) {
          return false;
        }
        request = LightingRequest::target(entry->id, dim, percent);
      } else {
        for (const auto& selected : kDevices) {
          if (devices.contains(selected.id) &&
              !(brightness ? selected.capabilities.relativeBrightness : selected.capabilities.relativeTemperature)) return false;
        }
        request = LightingRequest::selectedTargets(devices, dim, percent);
      }
      return true;
    }
    case MutationKind::Power:
      if (!value.is("on") && !value.is("off")) return false;
      request = LightingRequest::all(value.is("on") ? Action::On : Action::Off);
      return true;
    case MutationKind::Scene:
      for (const auto& scene : kScenes) {
        if (id.is(scene.key)) { request = LightingRequest::scene(scene.id); return true; }
      }
      return false;
    case MutationKind::Preference: {
      const bool warm = value.is("warm"), neutral = value.is("neutral");
      if (!warm && !neutral && !value.is("cool")) return false;
      request = LightingRequest::temperature(warm ? TemperaturePreference::Warm :
                neutral ? TemperaturePreference::Neutral : TemperaturePreference::Cool,
                seen & Devices ? devices : DeviceSelection::all());
      return true;
    }
    case MutationKind::Calibration:
      if (!entry || (!value.is("full") && !value.is("brightness"))) return false;
      request = LightingRequest::calibration(entry->id, value.is("full") ? CalibrationKind::Full :
                                             CalibrationKind::BrightnessOnly);
      return true;
    case MutationKind::Enabled:
      if (!entry) return false;
      request = LightingRequest::setEnabled(entry->id, enabled);
      return true;
    default: return false;
  }
}

bool parseSubmissionKey(const char* text, size_t size, SubmissionKey& key) {
  if (size != 2 * SubmissionKey::kBytes) return false;
  SubmissionKey candidate;
  for (size_t i = 0; i < size; ++i) {
    const char c = text[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    const auto nibble = static_cast<uint8_t>(c <= '9' ? c - '0' : c - 'a' + 10);
    candidate.bytes[i / 2] |= static_cast<uint8_t>(nibble << (i % 2 == 0 ? 4 : 0));
  }
  if (!candidate.present()) return false;
  key = candidate;
  return true;
}

}  // namespace web
}  // namespace wavora
