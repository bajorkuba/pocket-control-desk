// Data-driven presentation rules shared by every widget type.
// Mirrored in web/js/render.js for the simulator (covered by parity tests).
#pragma once

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "pcd/Config.h"
#include "pcd/StateStore.h"

namespace pcd {

// Attribute helpers on the compact attribute JSON kept in the StateStore.
bool attrString(const std::string& attrsJson, const std::string& key, std::string& out);
bool attrNumber(const std::string& attrsJson, const std::string& key, float& out);
bool attrContains(const std::string& attrsJson, const std::string& key, const std::string& value);
std::vector<std::string> attrList(const std::string& attrsJson, const std::string& key);

// "on"-like states per domain (light on, cover open, media playing, vacuum cleaning ...).
bool isActiveState(const std::string& entityId, const std::string& state);

// Numeric value of a widget: the attribute if configured, otherwise the state.
bool widgetNumber(const Widget& w, const EntityState& st, float& out);
// The unit to display: configured unit, else unit_of_measurement attribute.
std::string widgetUnit(const Widget& w, const EntityState& st);
// Formatted value text ("23.4", "on", "—" when unavailable).
std::string widgetValueText(const Widget& w, const EntityState& st);
// Whether the widget renders as "active" (accent fill).
bool widgetActive(const Widget& w, const EntityState& st);

const Threshold* thresholdFor(const std::vector<Threshold>& t, float v);
const StateRule* matchRule(const std::vector<StateRule>& rules, const std::string& state, bool hasNumber, float number);

enum class Visibility : uint8_t { Visible, Disabled, Hidden };
// Capability checks: hide (or disable) controls the entity does not support.
// Entities that have not been synchronised yet are treated as visible so the
// layout does not jump while connecting.
Visibility evaluateVisibility(const Widget& w, const StateStore& store);

// Label templates: {state} {value} {unit} {name} {attr:key}
std::string expandTemplate(const std::string& tpl, const Widget& w, const EntityState* st);

// Implicit action for common widget/entity combinations when no action is
// configured (e.g. a toggle bound to light.kitchen -> light.toggle).
std::string defaultActionFor(const Widget& w);

// Placeholders inside action JSON string values:
//   "${value}"                  slider/stepper value (number)
//   "${group:NAME}"             selected chip values (JSON array)
//   "${group:NAME.segments}"    concatenated chip segment ids (JSON array of numbers)
//   "${option}"                 chosen select option value
//   "${<name>}"                 named string variables from `vars`, e.g. for NFC tag actions:
//                               ${uid} (tag UID, hex), ${nfc_type} (tag type), ${scan_id} (unique per scan)
// Secrets ("${secret:NAME}") are deliberately NOT expanded here; that happens
// in the network worker so secrets never pass through the UI or logs.
struct PlaceholderContext {
  bool hasValue = false;
  float value = 0;
  std::string option;
  std::function<bool(const std::string& group, bool segments, std::string& jsonArrayOut)> group;
  std::map<std::string, std::string> vars;  // named string variables (inserted as text)
};
bool expandActionPlaceholders(std::string& actionJson, const PlaceholderContext& ctx, std::string* error);

// Replace "${secret:NAME}" occurrences inside a string using `lookup`.
// Returns false (and sets missing) when a referenced secret is not set.
bool expandSecrets(std::string& s, const std::function<bool(const std::string&, std::string&)>& lookup,
                   std::string* missing);

// Quantise a raw slider position (0..1) to [min,max] respecting step.
float sliderValue(const Widget& w, float fraction);
float sliderFraction(const Widget& w, float value);

}  // namespace pcd
