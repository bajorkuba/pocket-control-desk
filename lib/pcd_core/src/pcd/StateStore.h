// Thread-safe store of backend entity states.
//
// Writers: network task (Home Assistant, MQTT, OBS), demo driver, local
// sensors. Reader: UI task. Every change bumps a per-entity revision and a
// global revision so the UI can redraw only widgets whose data changed.
//
// The store never invents data: an entity that was never reported is
// `known == false`; a disconnected backend marks its entities `online == false`
// (the last value is kept and shown as stale, never as live).
#pragma once

#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace pcd {

enum class Source : uint8_t { HomeAssistant, Mqtt, Obs, Local, Count };
Source sourceOf(const std::string& entityId);
const char* sourceName(Source s);

struct EntityState {
  std::string state;          // raw state string ("on", "23.4", "unavailable" ...)
  std::string attrs;          // compact JSON object with (trimmed) attributes
  std::string lastUpdated;    // ISO-8601 from the backend (if provided)
  int64_t updatedEpochMs = 0; // wall clock of the last backend report (0 = unknown)
  uint32_t receivedMs = 0;    // local millis() when received
  uint32_t rev = 0;
  bool known = false;         // ever received from a backend
  bool online = false;        // backend connection currently up
  bool tracked = false;
  // True when the backend itself reports the entity as unavailable/unknown.
  bool unavailable() const { return !known || state == "unavailable" || state == "unknown" || state.empty(); }
};

class StateStore {
 public:
  // Replace the set of entities that are kept (others are ignored to bound memory).
  void setTracked(const std::vector<std::string>& ids);
  std::vector<std::string> tracked(Source src) const;
  bool isTracked(const std::string& id) const;

  // Returns true when something visible changed.
  bool update(const std::string& id, const std::string& state, const std::string& attrsJson,
              const std::string& lastUpdated, int64_t epochMs, uint32_t nowMs);
  // Mark that the backend confirmed the entity does not exist (for capability checks).
  void markMissing(const std::string& id, uint32_t nowMs);
  void setSourceOnline(Source src, bool online);
  bool sourceOnline(Source src) const;

  bool get(const std::string& id, EntityState& out) const;
  uint32_t entityRev(const std::string& id) const;
  uint32_t revision() const;
  // Entities never reported AND confirmed missing by the backend.
  bool missing(const std::string& id) const;
  size_t size() const;

 private:
  mutable std::mutex mu_;
  std::map<std::string, EntityState> map_;
  std::map<std::string, bool> missing_;
  bool online_[(int)Source::Count] = {false, false, false, true};
  uint32_t rev_ = 1;
};

// Trim a Home Assistant attributes object to what widgets need: drops large or
// irrelevant keys (pictures, long lists) so a state never exceeds `maxBytes`.
std::string trimAttributes(const std::string& attrsJson, size_t maxBytes = 1024);

}  // namespace pcd
