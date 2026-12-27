#pragma once

#include <type_traits>

#include "Devices.h"
#include "Scenes.h"

namespace wavora {
namespace household {

struct DeviceLabels {
  template <size_t NameSize, size_t RoomSize>
  constexpr DeviceLabels(DeviceId device, const char (&name)[NameSize], const char (&room)[RoomSize])
      : id(device), displayName(name), roomName(room), displayBytes(NameSize - 1), roomBytes(RoomSize - 1) {}

  DeviceId id;
  const char* displayName;
  const char* roomName;
  size_t displayBytes;
  size_t roomBytes;
};

// Edit labels/rooms here. Keep one row per ID; row order does not affect execution.
// Each string must be 1–48 UTF-8 bytes with no control characters.
constexpr DeviceLabels kLabels[] = {
  {DeviceId::Light01, "Corner Right", "Living Room"},
  {DeviceId::Light02, "Corner Left", "Living Room"},
  {DeviceId::Light03, "Spiral Lamp", "Living Room"},
  {DeviceId::Light04, "LED Strip", "Living Room"},
};

template <typename T>
struct IsBrightnessPercent {
  static constexpr bool value = std::is_integral<T>::value && !std::is_same<T, bool>::value;
};

template <typename T>
constexpr typename std::enable_if<IsBrightnessPercent<T>::value, bool>::type brightnessInRange(T value) {
  return value >= 0 && value <= 100;
}

template <typename T>
constexpr typename std::enable_if<IsBrightnessPercent<T>::value, int>::type storedBrightness(T value) {
  return brightnessInRange(value) ? static_cast<int>(value) : -1;
}

// Editor-facing scene targets. Brightness must be a genuine integer, not bool
// or a floating value, and is range-checked before it is stored.
struct SceneTarget {
  constexpr SceneTarget() : id(static_cast<DeviceId>(255)), powerOn(false), percent(-1) {}

  template <typename Percent>
  constexpr SceneTarget(DeviceId device, bool on, Percent brightnessPercent,
                        typename std::enable_if<IsBrightnessPercent<Percent>::value, int>::type = 0)
      : id(device), powerOn(on), percent(storedBrightness(brightnessPercent)) {}

  DeviceId id;
  bool powerOn;
  int percent;
};

template <typename Percent>
constexpr typename std::enable_if<IsBrightnessPercent<Percent>::value, SceneTarget>::type
On(DeviceId device, Percent brightnessPercent) {
  return SceneTarget(device, true, brightnessPercent);
}

constexpr SceneTarget Off(DeviceId device) {
  return SceneTarget(device, false, 0);
}

struct SceneDefinition {
  template <size_t KeySize, size_t NameSize>
  constexpr SceneDefinition(SceneId scene, const char (&keyText)[KeySize], const char (&nameText)[NameSize],
                            SceneTarget first)
      : id(scene), key(keyText), name(nameText), keyBytes(KeySize - 1), nameBytes(NameSize - 1),
        targetCount(1), targets{first, SceneTarget{}, SceneTarget{}, SceneTarget{}} {}

  template <size_t KeySize, size_t NameSize>
  constexpr SceneDefinition(SceneId scene, const char (&keyText)[KeySize], const char (&nameText)[NameSize],
                            SceneTarget first, SceneTarget second)
      : id(scene), key(keyText), name(nameText), keyBytes(KeySize - 1), nameBytes(NameSize - 1),
        targetCount(2), targets{first, second, SceneTarget{}, SceneTarget{}} {}

  template <size_t KeySize, size_t NameSize>
  constexpr SceneDefinition(SceneId scene, const char (&keyText)[KeySize], const char (&nameText)[NameSize],
                            SceneTarget first, SceneTarget second, SceneTarget third)
      : id(scene), key(keyText), name(nameText), keyBytes(KeySize - 1), nameBytes(NameSize - 1),
        targetCount(3), targets{first, second, third, SceneTarget{}} {}

  template <size_t KeySize, size_t NameSize>
  constexpr SceneDefinition(SceneId scene, const char (&keyText)[KeySize], const char (&nameText)[NameSize],
                            SceneTarget first, SceneTarget second, SceneTarget third, SceneTarget fourth)
      : id(scene), key(keyText), name(nameText), keyBytes(KeySize - 1), nameBytes(NameSize - 1),
        targetCount(4), targets{first, second, third, fourth} {}

  SceneId id;
  const char* key;
  const char* name;
  size_t keyBytes;
  size_t nameBytes;
  size_t targetCount;
  SceneTarget targets[kDeviceCount];
};

// Edit scene names and targets here. Keep the six identities, REST keys and
// catalog order. Each scene lists one to four devices. Omitted devices are left
// unchanged. Target declaration order does not affect dispatch. Off is explicit
// power-off; On(device, 0) is minimum brightness.
constexpr SceneDefinition kScenes[] = {
  {SceneId::Cozy, "cozy", "Cozy",
    On(DeviceId::Light01, 75), On(DeviceId::Light02, 75), On(DeviceId::Light03, 50), Off(DeviceId::Light04)},
  {SceneId::Movie, "movie", "Movie",
    Off(DeviceId::Light01), Off(DeviceId::Light02), Off(DeviceId::Light03), On(DeviceId::Light04, 50)},
  {SceneId::Gaming, "gaming", "Gaming",
    On(DeviceId::Light01, 75), On(DeviceId::Light02, 75), Off(DeviceId::Light03), On(DeviceId::Light04, 75)},
  {SceneId::Hangout, "hangout", "Hangout",
    On(DeviceId::Light01, 100), On(DeviceId::Light02, 100), On(DeviceId::Light03, 50), On(DeviceId::Light04, 50)},
  {SceneId::LateNight, "late-night", "Late Night",
    On(DeviceId::Light01, 30), On(DeviceId::Light02, 30), Off(DeviceId::Light03), Off(DeviceId::Light04)},
  {SceneId::Ambient, "ambient", "Ambient",
    Off(DeviceId::Light01), Off(DeviceId::Light02), On(DeviceId::Light03, 30), On(DeviceId::Light04, 30)},
};

}  // namespace household
}  // namespace wavora
