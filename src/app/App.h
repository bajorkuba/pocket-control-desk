// Application wiring: owns all services and tasks, implements UiHost.
//
// Task layout (ESP32 dual core):
//   core 1  loopTask   UI: input, rendering, power policy, demo simulation
//   core 0  pcd_net    Wi-Fi, Home Assistant WS, MQTT, Satellite, OBS, ArduinoOTA
//   core 0  pcd_actions action execution (HTTP, OSC, TCP/UDP, gateway, sequences)
//   core 0  pcd_fetch  HA REST resync, history, deferred flash writes
//   core 0  pcd_web    configuration web server
#pragma once

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "core/SysMon.h"
#include "hal/Hal.h"
#include "hal/Sensors.h"
#include "integrations/HomeAssistant.h"
#include "integrations/Mqtt.h"
#include "integrations/Obs.h"
#include "integrations/Satellite.h"
#include "net/ActionWorker.h"
#include "net/Wifi.h"
#include "ota/Ota.h"
#include "pcd/ActionQueue.h"
#include "pcd/ConfigParser.h"
#include "pcd/Demo.h"
#include "pcd/HaProtocol.h"
#include "pcd/Power.h"
#include "pcd/StateStore.h"
#include "storage/Assets.h"
#include "storage/ConfigStore.h"
#include "storage/SecretStore.h"
#include "ui/Gfx.h"
#include "ui/Ui.h"

namespace pcd {

class App : public UiHost {
 public:
  static App& instance();
  void setup();
  void loop();

  // ---- UiHost ---------------------------------------------------------------
  const Config& config() const override { return *cfgUi_; }
  StateStore& store() override { return store_; }
  bool demo() const override { return demo_.load(); }
  uint32_t submit(const std::string& widgetKey, ActionType type, const std::string& json, ActionPhase phase,
                  std::string& error) override;
  bool local(const std::string& json, std::string& message) override;
  const HistoryBuffer* history(const std::string& entity, uint32_t periodS) override;
  bool satKey(const std::string& conn, uint16_t key, SatKeyView& out) override;
  bool satPress(const std::string& conn, uint16_t key, bool down, std::string& error) override;
  void status(StatusInfo& out) override;
  void feedback(Pattern p) override;
  void pageChanged(const std::string& profile, const std::string& page) override;

  // ---- services for the web server (thread-safe) ------------------------------
  std::shared_ptr<const Config> configShared() const;
  std::string configJson();
  bool saveConfig(const std::string& json, Report& report);
  bool restorePreviousConfig(Report& report);
  void factoryReset();
  SecretStore& secrets() { return secrets_; }
  IconStore& icons() { return icons_; }
  ConfigStore& configStore() { return cfgStore_; }
  WifiManager& wifi() { return wifi_; }
  HaClient& ha() { return ha_; }
  OtaManager& ota() { return ota_; }
  std::string statusJson();
  std::string statesJson(const std::vector<std::string>& ids);
  uint32_t testAction(const std::string& json, std::string& error);
  bool actionResult(uint32_t id, ActionResult& out);
  // Runs `fn` on the UI task (needed for SPI devices such as the SD card).
  bool runOnUi(std::function<void()> fn, uint32_t timeoutMs);
  const uint16_t* frameBuffer() { return (const uint16_t*)gfx_.canvas().getBuffer(); }
  void requestReboot(uint32_t delayMs);
  bool webAllowed() const;
  std::string hostname() const { return hostname_; }
  void secretsChanged();   // credentials updated -> reconfigure backends
  void wifiChanged();      // Wi-Fi list updated
  bool demoActive() const { return demo_.load(); }
  SdBackup& sd() { return sd_; }

 private:
  App() = default;
  void loadConfig();
  void applyConfig(std::shared_ptr<Config> cfg, bool initial);
  void configureBackends(const Config& cfg);
  void haProbe();
  void onHand(const HandState& s, bool sensorOk);
  void onNfcTag(const std::string& uid, const std::string& type);
  uint32_t submitAux(ActionType t, const std::string& json, const char* key);
  SensorHub sensors_;
  void startTasks();
  static void netTask(void* arg);
  static void fetchTask(void* arg);
  void netLoop();
  void fetchLoop();
  void haResync();
  void fetchHistory();
  void updateLocalEntities(uint32_t now, bool force);
  void applyPower(uint32_t now);
  void demoTick(uint32_t now);
  void routeResult(uint32_t id, ResultKind kind, const std::string& msg);
  void persistSetting(std::function<void(JsonDocument&)> fn);
  void handleUiCommand(const std::string& json);
  void bootScreen(const char* line);
  int batteryPercent() const;

  // hardware & ui
  Hal hal_;
  Gfx gfx_;
  Ui ui_;
  FeedbackPlayer fb_;
  SysMon sys_;
  // storage
  ConfigStore cfgStore_;
  SecretStore secrets_;
  IconStore icons_;
  DeviceState devState_;
  SdBackup sd_;
  // config
  mutable std::mutex cfgMu_;
  std::shared_ptr<const Config> cfg_;      // shared with workers
  const Config* cfgUi_ = nullptr;          // UI task pointer (same object)
  std::string cfgSource_;
  std::shared_ptr<Config> pendingCfg_;     // set by web, applied on the UI task
  std::atomic<bool> pendingCfgFlag_{false};
  // state & actions
  StateStore store_;
  ActionQueue queue_{16};
  BoundedQueue<ActionResult> results_{32};
  BoundedQueue<std::string> uiCommands_{8};
  BoundedQueue<std::function<void()>> uiJobs_{8};
  BoundedQueue<std::function<void()>> fetchJobs_{8};
  ResultWaiter waiter_;
  std::mutex recentMu_;
  std::map<uint32_t, ActionResult> recent_;
  // backends
  WifiManager wifi_;
  HaClient ha_;
  MqttClient mqtt_;
  ObsClient obs_;
  std::vector<std::unique_ptr<SatelliteClient>> sats_;
  std::mutex satMu_;
  ActionWorker worker_;
  OtaManager ota_;
  // demo
  std::mutex demoMu_;
  DemoModel demoModel_;
  std::atomic<bool> demo_{false};
  uint32_t demoSatRev_ = 1;
  DemoModel::Fault demoFault_ = DemoModel::Fault::None;
  // power
  PowerPolicy power_;
  BatteryEstimator battery_;
  ScreenState screen_ = ScreenState::On;
  bool cpuSlow_ = false;
  std::atomic<bool> wifiPowerSave_{false};
  uint32_t lastBattery_ = 0, lastLowWarn_ = 0, lastImu_ = 0, lastLocal_ = 0;
  float imuLast_[3] = {0, 0, 0};
  bool imuValid_ = false;
  // history
  struct HistEntry {
    std::string entity;
    uint32_t periodS;
    HistoryBuffer buf;
    uint32_t version = 0;
    uint32_t lastRev = 0;
  };
  std::mutex histMu_;
  std::vector<HistEntry> hist_;
  std::map<std::string, HistoryBuffer> histUi_;
  std::map<std::string, uint32_t> histUiVer_;
  uint32_t lastHistoryFetch_ = 0;
  std::atomic<bool> historyDue_{false};
  // misc
  std::string hostname_, deviceId_;
  std::atomic<uint32_t> rebootAt_{0};
  std::atomic<uint32_t> webUnlockedUntil_{0};
  std::atomic<bool> setupApRequest_{false}, setupApStopRequest_{false};
  bool setupShown_ = false;
  SetupInfo shownSetup_;
  uint32_t setupCheckAt_ = 0;
  void updateSetupScreen(uint32_t now);
  uint32_t bootMs_ = 0;
  bool stableMarked_ = false;
  bool haWasReady_ = false;
  uint32_t lastStoreRev_ = 0;
};

}  // namespace pcd
