// Pocket Control Deck configuration model (schema version 1).
//
// The JSON schema is documented in docs/CONFIGURATION_SCHEMA.md and mirrored by
// schema/pcd-config.schema.json and web/js/schema.js. Pages, widgets and
// actions are pure data: there is no hard-coded C++ screen per preset.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "pcd/Color.h"

namespace pcd {

constexpr int kSchemaVersion = 1;

// Limits keep memory bounded on the ESP32 (validated on load and in the web UI).
constexpr size_t kMaxProfiles = 8;
constexpr size_t kMaxPagesPerProfile = 16;
constexpr size_t kMaxWidgetsPerPage = 24;
constexpr size_t kMaxSequenceSteps = 16;
constexpr size_t kMaxLabelBytes = 48;
constexpr size_t kMaxStringBytes = 256;
constexpr size_t kMaxActionJsonBytes = 2048;
constexpr uint8_t kMaxGridCells = 6;

enum class WidgetType : uint8_t {
  Button,     // action button (optionally state-bound)
  Toggle,     // on/off entity with indicator
  Momentary,  // press/hold/release semantics
  Status,     // status indicator (dot + state)
  Sensor,     // numeric sensor with thresholds
  Text,       // text sensor
  Gauge,      // arc gauge
  Progress,   // progress bar
  Slider,     // draggable value
  Graph,      // history sparkline
  Select,     // option/scene selector (opens a picker)
  Nav,        // navigation button
  Clock,      // time and date
  Battery,    // device battery
  Stepper,    // -/+ numeric control (number, input_number, climate)
  Chip,       // selectable chip in a local selection group (e.g. rooms)
  SatKey,     // Companion Satellite key (image/colour/text from Companion)
  Spacer,     // empty cell
  Unknown
};

enum class ActionType : uint8_t {
  None,
  Ha,         // Home Assistant action (service call)
  HaScript,   // script.turn_on with variables
  HaScene,    // scene.turn_on
  HaEvent,    // fire a Home Assistant event (e.g. tag_scanned); needs an admin token
  Companion,  // Companion HTTP remote: /api/location/<page>/<row>/<column>/...
  Http,       // generic HTTP request
  Osc,        // OSC over UDP
  Mqtt,       // MQTT publish
  Tcp,        // raw TCP message
  Udp,        // raw UDP datagram
  Obs,        // obs-websocket v5 request
  Gateway,    // authenticated allow-list gateway command
  Nav,        // page/profile navigation (local)
  Local,      // local device command
  Sequence,   // ordered list of actions
  Delay       // only valid inside a sequence
};

enum class Guard : uint8_t { None, Confirm, Hold };
enum class PowerMode : uint8_t { Home, Event };
enum class PageKind : uint8_t { Grid, Settings, Satellite };

const char* widgetTypeName(WidgetType t);
WidgetType widgetTypeFromString(const std::string& s);
const char* actionTypeName(ActionType t);
ActionType actionTypeFromString(const std::string& s);
// True when an action never leaves the device (works in demo mode and offline).
bool isLocalAction(ActionType t);

struct Threshold {
  float max = 0;          // value <= max selects this band (bands sorted ascending)
  Rgb color;
  std::string label;
};

struct StateRule {
  std::string state;      // exact match, "a|b" alternatives, "*" = any; empty = numeric only
  bool hasAbove = false, hasBelow = false;
  float above = 0, below = 0;
  bool hasColor = false;
  Rgb color;
  std::string label, icon, text;
};

struct VisibilityRule {
  enum class Kind : uint8_t { Exists, Feature, AttrContains, StateIs, StateNot };
  Kind kind = Kind::Exists;
  std::string entity, attr, value;
  uint32_t bit = 0;
};

struct SelectOption {
  std::string label, value, icon;
  std::string action;     // optional action JSON for this option
};

struct Widget {
  std::string id;
  WidgetType type = WidgetType::Button;
  uint8_t x = 0, y = 0, w = 1, h = 1;
  std::string label, sublabel, icon;
  bool hasColor = false;
  Rgb color;
  std::string entity;     // binding: "light.x" (HA), "mqtt:topic", "obs:scene", "local:battery"
  std::string attribute;  // optional attribute used as the value
  bool hasUnit = false;
  std::string unit;
  int8_t decimals = -1;
  float min = 0, max = 100, step = 1;
  std::vector<Threshold> thresholds;
  std::vector<StateRule> rules;
  std::vector<VisibilityRule> visibleIf;
  bool hideWhenUnsupported = true;
  std::string action, longAction, releaseAction;  // action JSON (validated)
  ActionType actionType = ActionType::None, longActionType = ActionType::None, releaseActionType = ActionType::None;
  Guard guard = Guard::None;
  std::string confirmText;
  uint32_t staleAfterS = 0;
  uint32_t confirmTimeoutMs = 0;   // 0 = default per domain
  bool expectStateChange = true;   // bound entity should change after the action
  // type specific
  std::string group, value;        // Chip
  std::string segmentsJson;        // Chip: optional vendor segment ids, JSON array
  std::vector<SelectOption> options;  // Select
  std::string connection;          // SatKey: Companion connection id
  uint16_t key = 0;                // SatKey: key index
  uint32_t periodS = 3600;         // Graph: history window
  bool showLabel = true;
};

struct Page {
  std::string id, title, icon;
  PageKind kind = PageKind::Grid;
  uint8_t cols = 3, rows = 2;
  bool hidden = false;
  std::string connection;          // Satellite pages
  std::vector<Widget> widgets;
};

struct Profile {
  std::string id, name;
  bool hasAccent = false;
  Rgb accent;
  std::vector<Page> pages;
};

struct PowerProfileCfg {
  uint32_t dimAfterS = 20, offAfterS = 45, sleepAfterMin = 0;
  bool liftToWake = true;
  bool wifiPowerSave = true;
};

struct HaConfig {
  bool enabled = false;
  std::string url;                 // http(s)://host:port
  std::string caFile;              // PEM in LittleFS, e.g. /certs/ha.pem
  bool insecureTls = false;
  uint16_t pingIntervalS = 20;
};

struct SatelliteCfg {
  bool enabled = false;
  uint16_t port = 16622;
  uint8_t cols = 3, rows = 2;
  std::string bitmaps = "off";     // off | rgb | png
  uint16_t bitmapSize = 72;
};

struct CompanionConn {
  std::string id, host;
  uint16_t port = 8000;
  SatelliteCfg satellite;
};

struct HostTarget {               // OSC / OBS
  std::string id, host;
  uint16_t port = 0;
  bool enabled = true;
};

struct HttpTarget {
  std::string id, baseUrl, headersJson, caFile;
  bool insecureTls = false;
};

struct MqttConfig {
  bool enabled = false;
  std::string host;
  uint16_t port = 1883;
  bool tls = false;
  std::string clientId, baseTopic = "pocketdeck", caFile;
  bool insecureTls = false;
};

struct GatewayTarget {
  std::string id, url, caFile;
  bool insecureTls = false;
};

struct Settings {
  std::string deviceName = "Pocket Control Deck";
  std::string hostname = "pocketdeck";
  std::string timezone = "UTC0";
  std::vector<std::string> ntpServers;
  uint8_t brightness = 70, dimBrightness = 15;
  Rgb accent{0x3D8BFF};
  bool showPageDots = true, transitions = true;
  PowerMode powerMode = PowerMode::Home;
  PowerProfileCfg home, event;
  uint8_t lowBatteryPct = 15, criticalBatteryPct = 5;
  bool stayAwakeOnUsb = false;
  uint16_t batteryMah = 500;
  bool haptics = true, sound = false, connectionAlerts = true;
  uint8_t hapticStrength = 160, volume = 40;
  bool swipe = true, rememberLastPage = true, lockOnSleep = false;
  std::string favouriteProfile, favouritePage;
  uint16_t longPressMs = 550, pressDelayMs = 70, navLockoutMs = 250;
  uint16_t httpTimeoutMs = 3000, connectTimeoutMs = 2500;
  bool mdns = true;
  bool webOnDemand = false;
  bool arduinoOta = false;
  bool demo = false, demoFailures = true, demoBattery = false;
};

// Units on Port A (Grove, I2C). Both are optional; a missing unit is reported,
// never simulated.
struct HandOutput {                 // continuous OSC stream of the hand value
  std::string osc;                  // id of an OSC target in backends.osc
  std::string address;              // receives a float between `min` and `max`
  std::string presenceAddress;      // optional: receives 1 / 0 when the hand appears / leaves
  float min = 0, max = 1;
  enum class Absent : uint8_t { Zero, Hold, Max } whenAbsent = Absent::Zero;
};

struct TofConfig {                  // Unit ToF4M (VL53L1X): hand height
  bool enabled = false;
  float minCm = 0, maxCm = 120;     // hand height mapped to 0..1
  uint16_t rateHz = 30;
  float smoothing = 0.35f;          // 0 = raw, 0.9 = very smooth
  bool invert = false;
  uint16_t timeoutMs = 400;         // hand counts as gone after this long out of range
  bool websocket = true;            // stream on ws://<deck>:81/
  std::vector<HandOutput> outputs;
};

struct NfcTag {
  std::string uid, label;           // uid: upper-case hex, no separators
  std::string action;               // action JSON (optional)
  ActionType actionType = ActionType::None;
};

struct NfcConfig {                  // Unit NFC (ST25R3916): tags trigger actions
  bool enabled = false;
  bool haTagEvent = true;           // fire Home Assistant `tag_scanned` for every tag
  uint16_t repeatMs = 2000;         // same tag again only after this long away from the reader
  std::vector<NfcTag> tags;
  std::string unknownAction;        // action for tags not listed (optional)
  ActionType unknownActionType = ActionType::None;
  const NfcTag* find(const std::string& uid) const {
    for (const auto& t : tags)
      if (t.uid == uid) return &t;
    return nullptr;
  }
};

struct SensorsConfig {
  TofConfig tof;
  NfcConfig nfc;
};

struct Config {
  int schema = kSchemaVersion;
  SensorsConfig sensors;
  Settings settings;
  HaConfig ha;
  std::vector<CompanionConn> companion;
  std::vector<HostTarget> osc;
  std::vector<HttpTarget> http;
  MqttConfig mqtt;
  std::vector<HostTarget> obs;
  std::vector<GatewayTarget> gateways;
  std::vector<Profile> profiles;
  std::string activeProfile;

  const Profile* findProfile(const std::string& id) const;
  int profileIndex(const std::string& id) const;
  const CompanionConn* findCompanion(const std::string& id) const;
  const HostTarget* findOsc(const std::string& id) const;
  const HostTarget* findObs(const std::string& id) const;
  const HttpTarget* findHttp(const std::string& id) const;
  const GatewayTarget* findGateway(const std::string& id) const;
  // Every entity referenced by any widget, rule or visibility condition.
  std::vector<std::string> referencedEntities() const;
};

const PowerProfileCfg& activePowerProfile(const Settings& s);

}  // namespace pcd
