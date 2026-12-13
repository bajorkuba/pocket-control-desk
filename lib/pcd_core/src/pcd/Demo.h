// Demo backend model: simulated Home Assistant entities, Companion keys, OBS,
// MQTT, battery and scripted connection faults. Used when demo mode is on, so
// the deck is fully usable without any external system.
//
// Isolation guarantee: in demo mode the firmware routes EVERY action to this
// model (see ActionRouter); nothing reaches the network.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "pcd/ActionQueue.h"

namespace pcd {

class DemoModel {
 public:
  struct Update {
    std::string id, state, attrs;
  };
  struct SatKey {
    std::string text;
    uint32_t color = 0x202530;
    uint32_t textColor = 0xFFFFFF;
    bool latched = false;
  };
  enum class Fault : uint8_t { None, BackendDown, WifiDown };

  explicit DemoModel(uint32_t seed = 0xC0FFEE) : rng_(seed ? seed : 1) {}

  // (Re)creates simulated entities for every referenced id.
  void setEntities(const std::vector<std::string>& ids, uint32_t nowMs, std::vector<Update>& out);
  // Advances the simulation; emits state changes.
  void tick(uint32_t nowMs, std::vector<Update>& out);
  // Executes an action (JSON). Returns the simulated result kind and schedules
  // state changes. `latencyMs` tells the caller when to report the result.
  ResultKind handle(const std::string& actionJson, ActionPhase phase, uint32_t nowMs, std::string& message,
                    uint32_t& latencyMs);

  void setFailures(bool on) { failures_ = on; }
  Fault fault(uint32_t nowMs) const;
  // Simulated battery level (used only if demo.simulate_battery is set).
  int battery(uint32_t nowMs) const;

  // Companion Satellite keys in demo mode (6 keys per connection by default).
  const std::vector<SatKey>& satKeys() const { return keys_; }
  void configureSatKeys(size_t n);
  bool satPress(size_t key, bool pressed);

 private:
  struct Ent {
    std::string id, state, attrs;
  };
  struct Pending {
    uint32_t at;
    std::string id, state, attrsPatch;  // attrsPatch: JSON object merged into attrs
  };
  uint32_t rand();
  float frand(float a, float b);
  Ent* find(const std::string& id);
  void synth(Ent& e);
  void schedule(uint32_t at, const std::string& id, const std::string& state, const std::string& patch = "");
  static std::string mergeAttrs(const std::string& attrs, const std::string& patch);
  ResultKind handleHa(const std::string& service, const std::string& actionJson, uint32_t now, std::string& msg);

  std::vector<Ent> ents_;
  std::vector<Pending> pending_;
  std::vector<SatKey> keys_;
  uint32_t rng_;
  uint32_t lastWalk_ = 0, start_ = 0;
  bool failures_ = true;
  // vacuum simulation
  std::string vacuumId_;
  uint32_t vacuumStarted_ = 0;
};

}  // namespace pcd
