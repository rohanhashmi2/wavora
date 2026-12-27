#pragma once

#include "Devices.h"

namespace wavora {

enum class SceneId : uint8_t {
  Cozy = 0, Movie = 1, Gaming = 2, Hangout = 3, LateNight = 4, Ambient = 5, Invalid = 255
};
enum class TemperaturePreference : uint8_t { Warm = 0, Neutral = 50, Cool = 100 };

struct SceneTarget {
  bool included;  // False means omitted: leave the device unchanged.
  bool on;
  uint8_t brightnessPercent;  // Inactive when omitted or off; 0% with on=true means minimum light.
};

struct Scene {
  SceneId id;
  const char* key;
  const char* name;
  SceneTarget targets[kDeviceCount];  // Indexed by stable DeviceId, not dispatch order.
};

constexpr size_t kSceneCount = 6;
extern const Scene kScenes[kSceneCount];
const Scene* findScene(SceneId id);
const Scene* findSceneByKey(const uint8_t* key, size_t length);

}  // namespace wavora
