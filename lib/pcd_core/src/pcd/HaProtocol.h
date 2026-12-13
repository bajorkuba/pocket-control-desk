// Home Assistant WebSocket/REST message layer (pure functions, host-tested).
//
// Verified against developers.home-assistant.io docs/api/websocket.md and
// docs/api/rest.md. Only documented commands are used:
//   auth, subscribe_trigger (platform: state), call_service, ping
//   REST: GET /api/states/<entity_id>, GET /api/states,
//         GET /api/history/period/<timestamp>?filter_entity_id=..&minimal_response&no_attributes
// `subscribe_entities` is NOT used because it is not part of the documented API.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace pcd {
namespace ha {

enum class MsgType : uint8_t { AuthRequired, AuthOk, AuthInvalid, Result, Event, Pong, Unknown, Invalid };

struct StateUpdate {
  std::string entityId, state, attrs, lastUpdated;
  bool removed = false;  // to_state == null (entity removed)
};

struct Incoming {
  MsgType type = MsgType::Invalid;
  uint32_t id = 0;
  bool success = false;
  std::string errorCode, errorMessage, haVersion;
  bool hasState = false;
  StateUpdate state;
};

// Parses one WebSocket text frame.
bool parseIncoming(const char* data, size_t len, Incoming& out);

std::string authMessage(const std::string& token);
std::string pingMessage(uint32_t id);
// One state trigger for a list of entities (fires on state AND attribute changes).
std::string subscribeTriggerMessage(uint32_t id, const std::vector<std::string>& entityIds);
std::string unsubscribeMessage(uint32_t id, uint32_t subscriptionId);
// Builds call_service from a validated action JSON of type ha / ha_script / ha_scene.
bool callServiceMessage(uint32_t id, const std::string& actionJson, std::string& out, std::string* error);

// Parses a state object (REST /api/states/<id> body or an event's to_state).
bool parseStateJson(const char* data, size_t len, StateUpdate& out);

// ISO-8601 with offset ("2022-01-09T10:33:04.391956+00:00") -> Unix ms. 0 on failure.
int64_t parseIsoTime(const std::string& s);
// Unix seconds -> "YYYY-MM-DDThh:mm:ss+00:00" (for the history endpoint).
std::string formatIsoUtc(int64_t epochSeconds);

// REST paths
std::string statePath(const std::string& entityId);
std::string historyPath(const std::string& entityId, int64_t startEpochS, int64_t endEpochS);

// ws(s)://host:port/api/websocket from the configured http(s) base URL.
bool websocketUrl(const std::string& baseUrl, std::string& host, uint16_t& port, bool& secure, std::string& path);

}  // namespace ha

// ---------------------------------------------------------------------------
// Streaming JSON array scanner: extracts one element at a time from a large
// array (e.g. GET /api/states or the history endpoint) so memory use stays
// bounded regardless of the response size.
class CharSource {
 public:
  virtual ~CharSource() = default;
  virtual int read() = 0;  // next byte or -1 at end / timeout
};

class StringSource : public CharSource {
 public:
  explicit StringSource(const std::string& s) : s_(s) {}
  int read() override { return i_ < s_.size() ? (unsigned char)s_[i_++] : -1; }

 private:
  const std::string& s_;
  size_t i_ = 0;
};

class JsonArrayScanner {
 public:
  explicit JsonArrayScanner(CharSource& src, size_t maxElement = 16384) : src_(src), max_(maxElement) {}
  // Consumes whitespace and the next '['. Call twice for [[ ... ]].
  bool enter();
  // Reads the raw text of the next element. Returns false at the closing ']'
  // of the current array, at EOF, or when an element exceeds maxElement
  // (oversized elements are skipped and counted).
  bool next(std::string& element);
  size_t skipped() const { return skipped_; }

 private:
  int peekNonSpace();
  CharSource& src_;
  size_t max_;
  int pending_ = -2;
  size_t skipped_ = 0;
};

// ---------------------------------------------------------------------------
// Fixed-size time-bucketed history for graph widgets (bounded memory).
class HistoryBuffer {
 public:
  HistoryBuffer(uint32_t periodS = 3600, uint16_t buckets = 60) { configure(periodS, buckets); }
  void configure(uint32_t periodS, uint16_t buckets);
  void clear();
  // Adds a sample at Unix time (seconds). Samples older than the window are ignored.
  void add(int64_t epochS, float value);
  // Bucket averages, oldest first, relative to `nowEpochS`. NaN = no data.
  std::vector<float> series(int64_t nowEpochS) const;
  bool minMax(int64_t nowEpochS, float& mn, float& mx) const;
  uint32_t periodS() const { return period_; }
  size_t sampleCount() const { return samples_; }

 private:
  struct Bucket {
    int64_t slot = -1;
    float sum = 0;
    uint16_t n = 0;
  };
  std::vector<Bucket> b_;
  uint32_t period_ = 3600, width_ = 60;
  size_t samples_ = 0;
};

}  // namespace pcd
