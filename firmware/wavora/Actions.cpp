#include "Actions.h"

namespace wavora {
namespace {

struct ActionDefinition {
  char key;
  const char* name;
};

constexpr ActionDefinition kActions[] = {
  {'1', "ON"}, {'0', "OFF"}, {'+', "Brighter"}, {'-', "Dimmer"},
  {'w', "Warmer"}, {'c', "Cooler"}, {'t', "Cycle"}, {'n', "Night"},
};
static_assert(sizeof(kActions) / sizeof(kActions[0]) == kActionCount,
              "Each action needs a serial definition");

}  // namespace

bool parseAction(char key, Action& action) {
  for (size_t i = 0; i < kActionCount; ++i) {
    if (kActions[i].key == key) {
      action = static_cast<Action>(i);
      return true;
    }
  }
  return false;
}

const char* actionName(Action action) {
  return isValidAction(action) ? kActions[static_cast<size_t>(action)].name : "Unknown action";
}

}  // namespace wavora
