#include "Scenes.h"
#include "HouseholdConfig.h"

namespace wavora {

namespace {

using household::SceneDefinition;
using household::SceneTarget;
constexpr size_t kConfiguredSceneCount = sizeof(household::kScenes) / sizeof(household::kScenes[0]);
constexpr size_t kMaxLabelBytes = 48;

constexpr bool inRange(unsigned char value, unsigned char low, unsigned char high) {
  return value >= low && value <= high;
}

constexpr bool continuation(unsigned char value) { return inRange(value, 0x80, 0xbf); }

constexpr size_t labelWidth(const char* text, size_t remaining, unsigned char first) {
  return inRange(first, 0x20, 0x7e) ? 1 :
      inRange(first, 0xc2, 0xdf) && remaining >= 2 &&
          continuation(text[1]) && (first != 0xc2 || static_cast<unsigned char>(text[1]) >= 0xa0) ? 2 :
      inRange(first, 0xe0, 0xef) && remaining >= 3 &&
          continuation(text[1]) && continuation(text[2]) &&
          (first != 0xe0 || static_cast<unsigned char>(text[1]) >= 0xa0) &&
          (first != 0xed || static_cast<unsigned char>(text[1]) <= 0x9f) ? 3 :
      inRange(first, 0xf0, 0xf4) && remaining >= 4 &&
          continuation(text[1]) && continuation(text[2]) && continuation(text[3]) &&
          (first != 0xf0 || static_cast<unsigned char>(text[1]) >= 0x90) &&
          (first != 0xf4 || static_cast<unsigned char>(text[1]) <= 0x8f) ? 4 : 0;
}

constexpr bool validText(const char* text, size_t remaining);
constexpr bool validTail(const char* text, size_t remaining, size_t width) {
  return width != 0 && validText(text + width, remaining - width);
}
constexpr bool validText(const char* text, size_t remaining) {
  return remaining == 0 ? *text == '\0' : validTail(text, remaining, labelWidth(text, remaining, *text));
}
constexpr bool validLabel(const char* text, size_t size) {
  return size != 0 && size <= kMaxLabelBytes && text[0] != ' ' && text[size - 1] != ' ' && validText(text, size);
}

constexpr bool knownDevice(DeviceId id) {
  return id == DeviceId::Light01 || id == DeviceId::Light02 || id == DeviceId::Light03 || id == DeviceId::Light04;
}
constexpr bool validPercent(int percent) { return percent >= 0 && percent <= 100; }
constexpr bool validTarget(const SceneTarget& target) {
  return knownDevice(target.id) && (target.powerOn ? validPercent(target.percent) : target.percent == 0);
}
constexpr size_t targetOccurrences(const SceneDefinition& scene, DeviceId id, size_t i = 0) {
  return i == scene.targetCount ? 0 : (scene.targets[i].id == id ? 1 : 0) + targetOccurrences(scene, id, i + 1);
}
constexpr bool completeTargets(const SceneDefinition& scene, size_t i = 0) {
  return i == scene.targetCount || (validTarget(scene.targets[i]) && completeTargets(scene, i + 1));
}
constexpr bool uniqueMembership(const SceneDefinition& scene) {
  return scene.targetCount >= 1 && scene.targetCount <= kDeviceCount &&
         targetOccurrences(scene, DeviceId::Light01) <= 1 && targetOccurrences(scene, DeviceId::Light02) <= 1 &&
         targetOccurrences(scene, DeviceId::Light03) <= 1 && targetOccurrences(scene, DeviceId::Light04) <= 1 &&
         targetOccurrences(scene, DeviceId::Light01) + targetOccurrences(scene, DeviceId::Light02) +
             targetOccurrences(scene, DeviceId::Light03) + targetOccurrences(scene, DeviceId::Light04) ==
             scene.targetCount;
}
constexpr size_t textBytes(const char* text) {
  return *text == '\0' ? 0 : 1 + textBytes(text + 1);
}
constexpr bool sameBytes(const char* left, const char* right, size_t remaining) {
  return remaining == 0 || (*left == *right && *left != '\0' && sameBytes(left + 1, right + 1, remaining - 1));
}
constexpr const char* expectedKey(SceneId id) {
  return id == SceneId::Cozy ? "cozy" : id == SceneId::Movie ? "movie" : id == SceneId::Gaming ? "gaming" :
         id == SceneId::Hangout ? "hangout" : id == SceneId::LateNight ? "late-night" :
         id == SceneId::Ambient ? "ambient" : "";
}
constexpr bool validKey(const char* key, size_t keyBytes, const char* expected) {
  return keyBytes == textBytes(expected) && sameBytes(key, expected, keyBytes) && key[keyBytes] == '\0';
}
constexpr bool validScene(size_t i) {
  return i == kConfiguredSceneCount ||
      (household::kScenes[i].id == static_cast<SceneId>(i) &&
       validKey(household::kScenes[i].key, household::kScenes[i].keyBytes, expectedKey(household::kScenes[i].id)) &&
       validLabel(household::kScenes[i].name, household::kScenes[i].nameBytes) &&
       completeTargets(household::kScenes[i]) && uniqueMembership(household::kScenes[i]) && validScene(i + 1));
}

constexpr bool targetIncluded(const SceneDefinition& scene, DeviceId id, size_t i = 0) {
  return i != scene.targetCount && (scene.targets[i].id == id || targetIncluded(scene, id, i + 1));
}
constexpr bool targetOn(const SceneDefinition& scene, DeviceId id, size_t i = 0) {
  return i != scene.targetCount && (scene.targets[i].id == id ? scene.targets[i].powerOn : targetOn(scene, id, i + 1));
}
constexpr int targetPercent(const SceneDefinition& scene, DeviceId id, size_t i = 0) {
  return i == scene.targetCount ? -1 : scene.targets[i].id == id ? scene.targets[i].percent : targetPercent(scene, id, i + 1);
}
constexpr wavora::SceneTarget lowerTarget(const SceneDefinition& scene, DeviceId id) {
  return !targetIncluded(scene, id) ? wavora::SceneTarget{false, false, 0}
       : targetOn(scene, id) ? wavora::SceneTarget{true, true, static_cast<uint8_t>(targetPercent(scene, id))}
                             : wavora::SceneTarget{true, false, 0};
}
constexpr Scene lowerScene(size_t i) {
  return {household::kScenes[i].id, household::kScenes[i].key, household::kScenes[i].name, {
    lowerTarget(household::kScenes[i], DeviceId::Light01),
    lowerTarget(household::kScenes[i], DeviceId::Light02),
    lowerTarget(household::kScenes[i], DeviceId::Light03),
    lowerTarget(household::kScenes[i], DeviceId::Light04),
  }};
}

static_assert(kDeviceCount == 4 && static_cast<uint8_t>(DeviceId::Light01) == 0 &&
              static_cast<uint8_t>(DeviceId::Light02) == 1 && static_cast<uint8_t>(DeviceId::Light03) == 2 &&
              static_cast<uint8_t>(DeviceId::Light04) == 3, "Scene target order must match stable IDs");
static_assert(kConfiguredSceneCount == kSceneCount, "HouseholdConfig requires the six known scenes");
static_assert(validScene(0),
              "HouseholdConfig scenes require unique known IDs, stable keys, valid names, and one to four unique On/Off targets");

}  // namespace

const Scene kScenes[] = {
  lowerScene(0), lowerScene(1), lowerScene(2), lowerScene(3), lowerScene(4), lowerScene(5),
};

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
