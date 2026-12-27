#pragma once

#include "RequestScheduler.h"

namespace wavora {
namespace web {

enum class MutationKind : uint8_t { None, Action, Target, Targets, Power, Scene, Preference, Calibration, Enabled };

struct MutationRoute {
  MutationKind kind;
  const char* id;
  size_t idLength;
};

constexpr size_t kMutationBodyMax = 512;
MutationRoute mutationRoute(const char* uri);
bool parseMutation(MutationRoute route, const char* body, size_t size, LightingRequest& request);
bool parseSubmissionKey(const char* text, size_t size, SubmissionKey& key);

}  // namespace web
}  // namespace wavora
