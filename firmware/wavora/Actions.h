#pragma once

#include <stddef.h>
#include <stdint.h>

namespace wavora {

// Ordering is shared by the action definitions and each device's command bytes.
enum class Action : uint8_t {
  On, Off, Brighter, Dimmer, Warmer, Cooler, Cycle, Night, Count
};

constexpr size_t kActionCount = static_cast<size_t>(Action::Count);

constexpr bool isValidAction(Action action) {
  return static_cast<size_t>(action) < kActionCount;
}

bool parseAction(char key, Action& action);
const char* actionName(Action action);

}  // namespace wavora
