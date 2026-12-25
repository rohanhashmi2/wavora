#include "Scenes.h"

namespace wavora {

namespace {
constexpr SceneTarget kOff{false, 0};
static_assert(kDeviceCount == 4 && static_cast<uint8_t>(DeviceId::CornerRight) == 0 &&
              static_cast<uint8_t>(DeviceId::CornerLeft) == 1 && static_cast<uint8_t>(DeviceId::Spiral) == 2 &&
              static_cast<uint8_t>(DeviceId::LedStrip) == 3, "Scene target order must match stable IDs");
constexpr Scene kScenes[] = {
  {SceneId::Cozy, "cozy", "Cozy", {{true, 75}, {true, 75}, {true, 50}, kOff}},
  {SceneId::Movie, "movie", "Movie", {kOff, kOff, kOff, {true, 50}}},
  {SceneId::Gaming, "gaming", "Gaming", {{true, 75}, {true, 75}, kOff, {true, 75}}},
  {SceneId::Hangout, "hangout", "Hangout", {{true, 100}, {true, 100}, {true, 50}, {true, 50}}},
  {SceneId::LateNight, "late-night", "Late Night", {{true, 30}, {true, 30}, kOff, kOff}},
  {SceneId::Ambient, "ambient", "Ambient", {kOff, kOff, {true, 30}, {true, 30}}},
};
}  // namespace

const Scene* findScene(SceneId id) {
  for (const auto& scene : kScenes) if (scene.id == id) return &scene;
  return nullptr;
}

const Scene* findSceneByKey(const uint8_t* key, size_t length) {
  if (key == nullptr || length == 0) return nullptr;
  for (const auto& scene : kScenes) {
    size_t i = 0;
    for (; i < length && scene.key[i] != '\0'; ++i) {
      const auto byte = key[i];
      const char lower = static_cast<char>(byte >= 'A' && byte <= 'Z' ? byte + ('a' - 'A') : byte);
      if (lower != scene.key[i]) break;
    }
    if (i == length && scene.key[i] == '\0') return &scene;
  }
  return nullptr;
}

}  // namespace wavora
