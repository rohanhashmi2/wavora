#pragma once

#include "LightingWorker.h"

namespace wavora {
namespace web {

// Writes a bounded response in fixed chunks. The sink is called with size zero
// only for the final chunk and is never called again after a failed write.
class JsonWriter {
 public:
  using Sink = bool (*)(void*, const char*, size_t);
  static constexpr size_t kChunkBytes = 384;

  JsonWriter(Sink sink, void* context) : sink_(sink), context_(context) {}
  void raw(const char* literal);
  void string(const char* text);
  void number(uint32_t value);
  void boolean(bool value) { raw(value ? "true" : "false"); }
  void finish();

 private:
  void put(char byte);
  void flush();
  Sink sink_;
  void* context_;
  char chunk_[kChunkBytes];
  size_t used_ = 0;
  bool ok_ = true;
};

// Only the canonical 16-lowercase-hex epoch, hyphen, 8-lowercase-hex sequence
// representation is accepted. Neither component can be zero.
bool parseJobId(const char* text, HttpJobId& id);
constexpr size_t kJobIdLength = 25;
void encodeJobId(HttpJobId id, char (&text)[kJobIdLength + 1]);
const char* jobStateName(HttpJobState state);

void writeDevices(JsonWriter& json, const LightingReadView& state);
void writeScenes(JsonWriter& json);
void writeLighting(JsonWriter& json, const LightingReadView& state);
void writeJobs(JsonWriter& json, const HttpJobsView& view);
void writeJob(JsonWriter& json, HttpJobId id, HttpJobState state, const FinishedRequest& result);

}  // namespace web
}  // namespace wavora
