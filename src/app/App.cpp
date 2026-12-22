#include "app/App.h"

#include <ArduinoJson.h>
#include <M5Unified.h>
#include <WiFi.h>
#include <esp_mac.h>
#include <esp_sntp.h>
#include <esp_random.h>
#include <esp_task_wdt.h>
#include <sys/time.h>

#include <cmath>
#include <ctime>

#include "core/Log.h"
#include "net/Http.h"
#include "pcd/Rules.h"
#include "web/WebUi.h"

namespace pcd {

namespace {
WebUi g_web;
std::atomic<bool> g_ntpSynced{false};
void onTimeSync(struct timeval*) { g_ntpSynced = true; }
constexpr uint32_t kStableAfterMs = 60000;

std::string macId() {
  uint8_t mac[6] = {0};
  esp_read_mac(mac, ESP_MAC_WIFI_STA);  // factory MAC from eFuse; independent of Wi-Fi state
  char b[20];
  snprintf(b, sizeof(b), "%02X%02X%02X%02X%02X%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  return b;
}

std::string fmtDuration(int minutes) {
  if (minutes < 0) return "";
  if (minutes < 60) return std::to_string(minutes) + " min";
  return std::to_string(minutes / 60) + " h " + std::to_string(minutes % 60) + " min";
}
}  // namespace

App& App::instance() {
  static App app;
  return app;
}

// ---------------------------------------------------------------------------
// Startup
// ---------------------------------------------------------------------------
void App::bootScreen(const char* line) {
  LGFX_Sprite& c = gfx_.canvas();
  c.fillRect(0, 150, 320, 30, col(palette::kBackground));
  gfx_.text(line, 160, 160, Font::S, palette::kTextDim, align::kMC);
  gfx_.invalidate(Rect(0, 150, 320, 30));
  gfx_.flush();
}

void App::setup() {
  bootMs_ = millis();
  // Task watchdog: 30 s (network timeouts are bounded well below this) and
  // panic on expiry so a hung task reboots the deck instead of freezing it.
  esp_task_wdt_config_t wdt = {};
  wdt.timeout_ms = 30000;
  wdt.idle_core_mask = 1 << 0;
  wdt.trigger_panic = true;
  esp_task_wdt_reconfigure(&wdt);
  enableLoopWDT();
  log::begin(16384);
  sys_.begin();
  PCD_LOGI("app", "Pocket Control Deck %s, reset: %s, crashes: %u", PCD_FW_VERSION, sys_.resetReason(),
           (unsigned)sys_.crashCount());
  hal_.begin();
  sensors_.begin(
      M5.getPin(m5::pin_name_t::port_a_sda), M5.getPin(m5::pin_name_t::port_a_scl),
      [this](const HandState& s, bool ok) { onHand(s, ok); },
      [this](const std::string& uid, const std::string& type) { onNfcTag(uid, type); },
      [this]() { return wifi_.connected(); });
  gfx_.begin(&hal_.display());
  fb_.attach(&hal_);
  // Boot splash
  gfx_.canvas().fillScreen(col(palette::kBackground));
  gfx_.fillRound(Rect(128, 60, 64, 64), 16, palette::kAccent);
  gfx_.icon("grid", 160, 92, 36, Rgb(0xFFFFFF), palette::kAccent);
  gfx_.text("Pocket Control Deck", 160, 140, Font::L, palette::kText, align::kMC);
  gfx_.invalidateAll();
  gfx_.flush();
  hal_.setBrightness(60);

  bootScreen("Loading configuration\xE2\x80\xA6");
  cfgStore_.begin();
  secrets_.begin();
  icons_.begin();
  devState_.begin();
  gfx_.setUserIcons(&icons_);
  ota_.begin(&devState_, sys_.crashCount());

  // System time from the RTC until NTP is available.
  struct tm t;
  if (hal_.rtcGet(t)) {
    setenv("TZ", "UTC0", 1);
    tzset();
    time_t epoch = mktime(&t);
    struct timeval tv = {epoch, 0};
    settimeofday(&tv, nullptr);
  }
  loadConfig();
  deviceId_ = "PCD-" + macId();

  ui_.begin(&hal_, &gfx_, this);
  applyConfig(nullptr, true);
  if (cfgUi_->settings.rememberLastPage) ui_.restore(devState_.lastProfile(), devState_.lastPage());

  bootScreen("Starting network\xE2\x80\xA6");
  wifi_.begin(&secrets_, hostname_, cfgUi_->settings.mdns);
  sntp_set_time_sync_notification_cb(onTimeSync);
  configTzTime(cfgUi_->settings.timezone.c_str(), cfgUi_->settings.ntpServers[0].c_str(),
               cfgUi_->settings.ntpServers.size() > 1 ? cfgUi_->settings.ntpServers[1].c_str() : nullptr);
  startTasks();
  if (sys_.safeMode()) ui_.showToast("Safe mode: default configuration loaded", palette::kError, 6000);
  else if (cfgSource_ != "file") ui_.showToast("Using " + cfgSource_ + " configuration", palette::kWarn, 4000);
  ui_.fullRedraw();
  power_.activity(millis());
  PCD_LOGI("app", "setup done in %u ms", (unsigned)(millis() - bootMs_));
}

void App::loadConfig() {
  auto cfg = std::make_shared<Config>();
  std::string json;
  Report rep;
  if (!cfgStore_.load(*cfg, json, cfgSource_, rep, sys_.safeMode())) {
    PCD_LOGE("app", "no usable configuration");
  }
  PCD_LOGI("app", "configuration source: %s (%u warnings)", cfgSource_.c_str(), (unsigned)rep.warningCount());
  std::lock_guard<std::mutex> l(cfgMu_);
  pendingCfg_ = cfg;
}

std::shared_ptr<const Config> App::configShared() const {
  std::lock_guard<std::mutex> l(cfgMu_);
  return cfg_;
}

void App::applyConfig(std::shared_ptr<Config> cfgIn, bool initial) {
  std::shared_ptr<Config> cfg = cfgIn;
  if (!cfg) {
    std::lock_guard<std::mutex> l(cfgMu_);
    cfg = pendingCfg_;
    pendingCfg_.reset();
  }
  if (!cfg) return;
  std::vector<ActionRequest> dropped;
  queue_.flush(&dropped);  // never execute actions created for the previous configuration
  for (auto& d : dropped) routeResult(d.id, ResultKind::Expired, "configuration changed");
  {
    std::lock_guard<std::mutex> l(cfgMu_);
    cfg_ = cfg;
  }
  cfgUi_ = cfg.get();
  const Settings& s = cfg->settings;
  hostname_ = s.hostname;
  demo_ = s.demo;
  power_.configure(s);
  fb_.configure(s.haptics, s.hapticStrength, s.sound, s.volume);

  std::vector<std::string> ents = cfg->referencedEntities();
  for (auto id : {"local:battery", "local:wifi", "local:brightness", "local:power_mode", "local:haptics", "local:sound",
                  "local:demo", "local:system"})
    ents.push_back(id);
  store_.setTracked(ents);

  // History buffers for graph widgets
  {
    std::lock_guard<std::mutex> l(histMu_);
    std::vector<HistEntry> next;
    for (const auto& p : cfg->profiles)
      for (const auto& pg : p.pages)
        for (const auto& w : pg.widgets) {
          if (w.type != WidgetType::Graph) continue;
          bool dup = false;
          for (const auto& h : next)
            if (h.entity == w.entity && h.periodS == w.periodS) dup = true;
          if (dup) continue;
          HistEntry h;
          h.entity = w.entity;
          h.periodS = w.periodS;
          h.buf.configure(w.periodS, w.periodS > 3600 ? 96 : 60);
          next.push_back(std::move(h));
        }
    hist_ = std::move(next);
    histUi_.clear();
    histUiVer_.clear();
  }
  historyDue_ = true;

  {
    std::lock_guard<std::mutex> l(demoMu_);
    std::vector<DemoModel::Update> ups;
    demoModel_.setFailures(s.demoFailures);
    demoModel_.setEntities(ents, millis(), ups);
    size_t keys = 0;
    for (const auto& c : cfg->companion) keys = std::max(keys, (size_t)c.satellite.cols * c.satellite.rows);
    demoModel_.configureSatKeys(keys ? keys : 8);
    if (demo_) {
      for (Source src : {Source::HomeAssistant, Source::Mqtt, Source::Obs}) store_.setSourceOnline(src, true);
      for (auto& u : ups) store_.update(u.id, u.state, u.attrs, "", (int64_t)time(nullptr) * 1000, millis());
    }
  }
  configureBackends(*cfg);
  ui_.setConfig(cfgUi_);
  updateLocalEntities(millis(), true);
  if (!initial) {
    configTzTime(s.timezone.c_str(), s.ntpServers[0].c_str());
    ui_.showToast("Configuration applied", palette::kGood);
  }
}

// Home Assistant's WebSocket did not open: find out why with one plain REST
// request (fetch task) and report it in the log and the Backends status.
// Uses the stored token, so it is not a failed login unless the token is bad.
void App::haProbe() {
  auto cfg = configShared();
  if (!cfg) return;
  std::string base = cfg->ha.url;
  while (!base.empty() && base.back() == '/') base.pop_back();
  std::string token;
  secrets_.get("ha_token", token);
  HttpRequest rq;
  rq.url = base + "/api/";
  rq.headers.push_back({"Authorization", "Bearer " + token});
  rq.timeoutMs = 5000;
  rq.caFile = cfg->ha.caFile;
  rq.insecure = cfg->ha.insecureTls;
  HttpResponse rs;
  httpRequest(rq, rs, 512);
  std::string d;
  if (rs.status <= 0)
    d = "no HTTP connection to " + base + " (" + rs.error +
        "): check the IP address and port 8123, and that the deck and Home Assistant are on the same network";
  else if (rs.status == 401)
    d = "Home Assistant answers but rejects the token (HTTP 401): create a new long-lived access token";
  else if (rs.status == 403)
    d = "Home Assistant refuses this deck (HTTP 403): its IP is probably banned after failed logins; remove it "
        "from ip_bans.yaml in the Home Assistant config folder and restart Home Assistant";
  else if (rs.status == 404)
    d = base + "/api/ is not Home Assistant's API (HTTP 404): check the URL and port";
  else if (rs.status == 200)
    d = "HTTP and the token work, but the WebSocket did not open (memory or a proxy in between?)";
  else
    d = "unexpected answer from Home Assistant: HTTP " + std::to_string(rs.status);
  PCD_LOGW("ha", "diagnosis: %s", d.c_str());
  ha_.setDiagnosis(d);
}

// ---------------------------------------------------------------------------
// Port A sensors (hal/Sensors). Callbacks run on the sensor task.
// ---------------------------------------------------------------------------
void App::onHand(const HandState& s, bool ok) {
  char attrs[120];
  snprintf(attrs, sizeof(attrs), "{\"value\":%.3f,\"present\":%s,\"unit_of_measurement\":\"cm\"}", s.value,
           s.present ? "true" : "false");
  char state[16];
  if (!ok) snprintf(state, sizeof(state), "unavailable");
  else if (!s.present) snprintf(state, sizeof(state), "unknown");  // no hand in range
  else snprintf(state, sizeof(state), "%.0f", s.cm);
  store_.update("local:hand", state, attrs, "", 0, millis());
}

uint32_t App::submitAux(ActionType t, const std::string& json, const char* key) {
  ActionRequest req;
  req.id = queue_.nextId();
  req.type = t;
  req.json = json;
  req.ttlMs = 4000;
  req.widgetKey = key;
  uint32_t id = req.id;
  return queue_.push(std::move(req), millis(), 0) == ActionQueue::Push::Ok ? id : 0;
}

void App::onNfcTag(const std::string& uid, const std::string& type) {
  auto cfg = configShared();
  if (!cfg) return;
  const NfcConfig& n = cfg->sensors.nfc;
  const NfcTag* tag = n.find(uid);
  JsonDocument a;
  a["label"] = tag ? tag->label : std::string();
  a["known"] = tag != nullptr;
  a["type"] = type;
  std::string attrs;
  serializeJson(a, attrs);
  store_.update("local:nfc", uid, attrs, "", 0, millis());
  // Home Assistant tag trigger (platform: tag, tag_id: <uid>). In demo mode the
  // worker routes this to the simulated backend like every other action.
  if (n.haTagEvent) {
    JsonDocument e;
    e["type"] = "ha_event";
    e["event"] = "tag_scanned";
    e["data"]["tag_id"] = uid;
    e["data"]["name"] = tag ? tag->label : std::string();
    std::string ej;
    serializeJson(e, ej);
    submitAux(ActionType::HaEvent, ej, "nfc/ha");
  }
  const std::string& act = tag ? tag->action : n.unknownAction;
  ActionType at = tag ? tag->actionType : n.unknownActionType;
  if (!act.empty()) {
    if (isLocalAction(at)) {
      uiCommands_.push(std::string(act));
    } else {
      // ${uid}, ${nfc_type} and ${scan_id} inside the action (e.g. an HTTP body sent to a registration
      // server). scan_id is unique per scan and across reboots: random boot id + scan counter.
      static const uint32_t bootId = esp_random();
      static uint32_t scanSeq = 0;
      char scanId[32];
      snprintf(scanId, sizeof(scanId), "pcd-%08lx-%lu", (unsigned long)bootId, (unsigned long)++scanSeq);
      PlaceholderContext ctx;
      ctx.vars = {{"uid", uid}, {"nfc_type", type}, {"scan_id", scanId}};
      std::string expanded = act;
      std::string err;
      if (expandActionPlaceholders(expanded, ctx, &err)) submitAux(at, expanded, "nfc/action");
      else PCD_LOGW("sensors", "NFC action not sent: %s", err.c_str());
    }
  }
  std::string label = tag && !tag->label.empty() ? tag->label : uid;
  bool known = tag != nullptr;
  uiJobs_.push([this, label, known]() {
    uint32_t now = millis();
    power_.activity(now);
    fb_.play(known ? Pattern::Confirm : Pattern::Tap, now);
    ui_.showToast("NFC: " + label, known ? palette::kGood : palette::kTextDim);
  });
}

void App::configureBackends(const Config& cfg) {
  bool demo = cfg.settings.demo;
  // Port A units need the Grove 5 V supply, which is off by default to save battery.
  hal_.setPortPower(cfg.sensors.tof.enabled || cfg.sensors.nfc.enabled);
  sensors_.configure(cfg);
  // Home Assistant
  HaClient::Settings hs;
  hs.cfg = cfg.ha;
  if (demo) hs.cfg.enabled = false;  // demo: never contact real systems
  secrets_.get("ha_token", hs.token);
  hs.entities = store_.tracked(Source::HomeAssistant);
  hs.httpTimeoutMs = cfg.settings.httpTimeoutMs;
  ha_.configure(hs);
  // MQTT
  MqttClient::Settings ms;
  ms.cfg = cfg.mqtt;
  if (demo) ms.cfg.enabled = false;
  secrets_.get("mqtt_user", ms.user);
  secrets_.get("mqtt_password", ms.password);
  ms.hostname = cfg.settings.hostname;
  for (const auto& id : store_.tracked(Source::Mqtt)) ms.topics.push_back(id.substr(5));
  mqtt_.configure(ms);
  // OBS: first enabled connection
  HostTarget obs;
  obs.enabled = false;
  for (const auto& o : cfg.obs)
    if (o.enabled) {
      obs = o;
      break;
    }
  if (demo) obs.enabled = false;
  std::string obsPw;
  secrets_.get("obs_password:" + obs.id, obsPw);
  obs_.configure(obs, obsPw);
  // Companion Satellite surfaces
  {
    std::lock_guard<std::mutex> l(satMu_);
    sats_.clear();
    for (const auto& c : cfg.companion) {
      if (!c.satellite.enabled || demo) continue;
      std::unique_ptr<SatelliteClient> s(new SatelliteClient());
      std::string id = deviceId_;
      if (cfg.companion.size() > 1) id += "-" + c.id;
      s->configure(c, id);
      sats_.push_back(std::move(s));
    }
  }
}

void App::startTasks() {
  ha_.begin(&store_, [this](uint32_t id, ResultKind k, const std::string& m) { routeResult(id, k, m); });
  mqtt_.begin(&store_, [this](uint32_t id, ResultKind k, const std::string& m) { routeResult(id, k, m); });
  obs_.begin(&store_, [this](uint32_t id, ResultKind k, const std::string& m) { routeResult(id, k, m); });
  configureBackends(*cfgUi_);  // re-apply after the clients exist

  ActionWorker::Env env;
  env.queue = &queue_;
  env.waiter = &waiter_;
  env.report = [this](uint32_t id, ResultKind k, const std::string& m) { routeResult(id, k, m); };
  env.config = [this]() { return configShared(); };
  env.secrets = &secrets_;
  env.ha = &ha_;
  env.mqtt = &mqtt_;
  env.obs = &obs_;
  env.demo = [this]() { return demo_.load(); };
  env.demoExec = [this](const std::string& json, ActionPhase phase, std::string& msg, uint32_t& latency) {
    std::lock_guard<std::mutex> l(demoMu_);
    return demoModel_.handle(json, phase, millis(), msg, latency);
  };
  env.wifiUp = [this]() { return wifi_.connected(); };
  env.uiCommand = [this](const std::string& json) { uiCommands_.push(std::string(json)); };
  env.hostname = hostname_;
  worker_.start(env);

  xTaskCreatePinnedToCore(netTask, "pcd_net", 10240, this, 3, nullptr, 0);
  xTaskCreatePinnedToCore(fetchTask, "pcd_fetch", 8192, this, 1, nullptr, 0);
  g_web.start(this);
  if (cfgUi_->settings.arduinoOta) {
    std::string pw;
    secrets_.get("ota_password", pw);
    ota_.enableArduinoOta(hostname_, pw);
  }
}

// ---------------------------------------------------------------------------
// Tasks
// ---------------------------------------------------------------------------
void App::netTask(void* arg) { static_cast<App*>(arg)->netLoop(); }
void App::fetchTask(void* arg) { static_cast<App*>(arg)->fetchLoop(); }

void App::netLoop() {
  esp_task_wdt_add(nullptr);
  bool lastPs = false;
  for (;;) {
    esp_task_wdt_reset();
    uint32_t now = millis();
    if (setupApRequest_.exchange(false)) wifi_.startSetupAp(true);
    if (setupApStopRequest_.exchange(false)) wifi_.stopSetupAp();
    bool ps = wifiPowerSave_.load();
    if (ps != lastPs) {
      wifi_.setPowerSave(ps);
      lastPs = ps;
    }
    wifi_.loop(now);
    bool up = wifi_.connected();
    ha_.loop(now, up);
    mqtt_.loop(now, up);
    obs_.loop(now, up);
    {
      std::lock_guard<std::mutex> l(satMu_);
      for (auto& s : sats_) s->loop(now, up);
    }
    if (up) ota_.loop();
    vTaskDelay(pdMS_TO_TICKS(5));
  }
}

void App::fetchLoop() {
  for (;;) {
    std::function<void()> job;
    while (fetchJobs_.pop(job, 0)) job();
    if (!demo_ && ha_.takeSyncRequest()) {
      haResync();
      historyDue_ = true;
    }
    if (!demo_ && ha_.takeProbeRequest()) haProbe();
    uint32_t now = millis();
    if (!demo_ && ha_.ready() && (historyDue_.exchange(false) || now - lastHistoryFetch_ > 10 * 60 * 1000)) {
      lastHistoryFetch_ = now;
      fetchHistory();
    }
    vTaskDelay(pdMS_TO_TICKS(200));
  }
}

void App::haResync() {
  HaClient::Settings s = ha_.settings();
  uint32_t t0 = millis();
  size_t ok = 0, missing = 0;
  for (const auto& id : s.entities) {
    if (!ha_.ready()) return;
    HttpRequest req;
    req.url = s.cfg.url + ha::statePath(id);
    req.headers.push_back({"Authorization", "Bearer " + s.token});
    req.caFile = s.cfg.caFile;
    req.insecure = s.cfg.insecureTls;
    req.timeoutMs = s.httpTimeoutMs;
    HttpResponse resp;
    if (!httpRequest(req, resp, 16384)) continue;
    if (resp.status == 404) {
      store_.markMissing(id, millis());  // lets capability rules hide unsupported controls
      ++missing;
      continue;
    }
    ha::StateUpdate st;
    if (resp.status == 200 && ha::parseStateJson(resp.body.data(), resp.body.size(), st)) {
      store_.update(st.entityId, st.state, st.attrs, st.lastUpdated, ha::parseIsoTime(st.lastUpdated), millis());
      ++ok;
    }
  }
  PCD_LOGI("ha", "resync: %u entities, %u missing, %u ms", (unsigned)ok, (unsigned)missing, (unsigned)(millis() - t0));
}

void App::fetchHistory() {
  std::vector<std::pair<std::string, uint32_t>> wanted;
  {
    std::lock_guard<std::mutex> l(histMu_);
    for (const auto& h : hist_)
      if (sourceOf(h.entity) == Source::HomeAssistant) wanted.push_back({h.entity, h.periodS});
  }
  if (wanted.empty()) return;
  int64_t nowS = (int64_t)time(nullptr);
  if (nowS < 1700000000) return;  // no valid clock yet
  HaClient::Settings s = ha_.settings();
  for (const auto& w : wanted) {
    HistoryBuffer buf(w.second, w.second > 3600 ? 96 : 60);
    HttpRequest req;
    req.url = s.cfg.url + ha::historyPath(w.first, nowS - w.second, nowS);
    req.headers.push_back({"Authorization", "Bearer " + s.token});
    req.caFile = s.cfg.caFile;
    req.insecure = s.cfg.insecureTls;
    req.timeoutMs = 8000;
    int status = 0;
    std::string err;
    size_t samples = 0;
    bool ok = httpStream(req, status, err, [&](CharSource& src) {
      JsonArrayScanner scan(src, 4096);
      if (!scan.enter() || !scan.enter()) return;  // [[ ... ]]
      std::string el;
      JsonDocument filter;
      filter["state"] = true;
      filter["last_changed"] = true;
      filter["last_updated"] = true;
      while (scan.next(el)) {
        JsonDocument d;
        if (deserializeJson(d, el, DeserializationOption::Filter(filter))) continue;
        float v;
        if (!parseFloatStrict(d["state"] | "", v)) continue;
        const char* ts = d["last_changed"] | (d["last_updated"] | "");
        int64_t ms = ha::parseIsoTime(ts);
        if (ms) {
          buf.add(ms / 1000, v);
          ++samples;
        }
      }
    });
    if (!ok) {
      PCD_LOGW("ha", "history for %s failed: %s", w.first.c_str(), err.c_str());
      continue;
    }
    std::lock_guard<std::mutex> l(histMu_);
    for (auto& h : hist_) {
      if (h.entity == w.first && h.periodS == w.second) {
        h.buf = buf;
        ++h.version;
      }
    }
    PCD_LOGD("ha", "history %s: %u samples", w.first.c_str(), (unsigned)samples);
  }
}

// ---------------------------------------------------------------------------
// UI loop
// ---------------------------------------------------------------------------
void App::loop() {
  uint32_t now = millis();
  hal_.update();

  if (pendingCfgFlag_.exchange(false)) applyConfig(nullptr, false);
  std::function<void()> job;
  while (uiJobs_.pop(job, 0)) job();
  std::string cmd;
  while (uiCommands_.pop(cmd, 0)) handleUiCommand(cmd);

  ActionResult r;
  while (results_.pop(r, 0)) ui_.onResult(r, now);

  if (demo_) demoTick(now);
  updateLocalEntities(now, false);

  // Live samples for graph widgets.
  uint32_t rev = store_.revision();
  if (rev != lastStoreRev_) {
    lastStoreRev_ = rev;
    int64_t nowS = (int64_t)time(nullptr);
    std::lock_guard<std::mutex> l(histMu_);
    for (auto& h : hist_) {
      uint32_t er = store_.entityRev(h.entity);
      if (er == h.lastRev) continue;
      h.lastRev = er;
      EntityState st;
      float v;
      if (nowS > 1700000000 && store_.get(h.entity, st) && st.known && st.online && parseFloatStrict(st.state, v)) {
        h.buf.add(nowS, v);
        ++h.version;
      }
    }
  }

  bool swallow = power_.shouldSwallowTouch();
  bool screenOn = screen_ != ScreenState::Off;
  if (ui_.loop(now, screenOn, swallow)) {
    if (swallow) fb_.play(Pattern::Wake, now);
    power_.activity(now);
  }
  if (ui_.gestureActive()) power_.activity(now);

  updateSetupScreen(now);

  if (g_ntpSynced.exchange(false)) {
    // Keep the RTC (UTC) in step with NTP so the clock survives offline events.
    time_t t = time(nullptr);
    struct tm utc;
    gmtime_r(&t, &utc);
    if (utc.tm_year >= 124) {
      hal_.rtcSet(utc);
      PCD_LOGI("app", "NTP time synchronised, RTC updated");
    }
  }
  applyPower(now);
  fb_.tick(now);
  devState_.tick(now);
  sys_.tick(now);
  if (!stableMarked_ && now - bootMs_ > kStableAfterMs) {
    stableMarked_ = true;
    sys_.markStable();
    ota_.markStable();
  }
  feedLoopWDT();
  uint32_t rb = rebootAt_.load();
  if (rb && (int32_t)(now - rb) >= 0) {
    PCD_LOGW("app", "rebooting");
    delay(100);
    ESP.restart();
  }
  // Yield; the UI loop runs at ~100 Hz polling, rendering is rate-limited separately.
  vTaskDelay(pdMS_TO_TICKS(screen_ == ScreenState::Off ? 40 : 8));
}

void App::demoTick(uint32_t now) {
  std::vector<DemoModel::Update> ups;
  DemoModel::Fault f;
  {
    std::lock_guard<std::mutex> l(demoMu_);
    demoModel_.tick(now, ups);
    f = demoModel_.fault(now);
  }
  int64_t ms = (int64_t)time(nullptr) * 1000;
  for (auto& u : ups) store_.update(u.id, u.state, u.attrs, "", ms > 1700000000000LL ? ms : 0, now);
  if (f != demoFault_) {
    demoFault_ = f;
    bool backendUp = f == DemoModel::Fault::None;
    store_.setSourceOnline(Source::HomeAssistant, backendUp);
    store_.setSourceOnline(Source::Mqtt, backendUp);
    store_.setSourceOnline(Source::Obs, backendUp);
    if (cfgUi_->settings.connectionAlerts) {
      if (!backendUp) {
        fb_.play(Pattern::Warning, now);
        ui_.showToast(f == DemoModel::Fault::WifiDown ? "Demo: simulated Wi-Fi loss" : "Demo: simulated backend outage",
                      palette::kWarn, 2500);
      } else {
        ui_.showToast("Demo: reconnected, state resynchronised", palette::kGood, 2000);
      }
    }
  }
}

int App::batteryPercent() const {
  if (demo_ && cfgUi_ && cfgUi_->settings.demoBattery) {
    return const_cast<DemoModel&>(demoModel_).battery(millis());
  }
  return battery_.percent();
}

void App::updateLocalEntities(uint32_t now, bool force) {
  if (!force && now - lastLocal_ < 1000) return;
  lastLocal_ = now;
  if (now - lastBattery_ >= 1000 || force) {
    lastBattery_ = now;
    battery_.addSample(hal_.batteryMv(), hal_.charging(), hal_.usbPresent(), now);
  }
  const Settings& s = cfgUi_->settings;
  int pct = batteryPercent();
  int cur = hal_.batteryCurrentMa();
  int runtime = battery_.runtimeMinutes(cur < 0 ? -cur : 0, s.batteryMah);
  char attrs[200];
  snprintf(attrs, sizeof(attrs), "{\"charging\":%s,\"usb\":%s,\"voltage_mv\":%d,\"runtime\":\"%s\"}",
           battery_.charging() ? "true" : "false", battery_.usb() ? "true" : "false", battery_.millivolts(),
           fmtDuration(runtime).c_str());
  store_.update("local:battery", pct < 0 ? "unknown" : std::to_string(pct), attrs, "", 0, now);
  bool wifiUp = wifi_.connected() && !(demo_ && demoFault_ == DemoModel::Fault::WifiDown);
  std::string wattrs = "{\"ip\":\"" + (wifiUp ? wifi_.ip() : std::string(wifi_.setupApActive() ? wifi_.apIp() : "")) +
                       "\",\"rssi\":" + std::to_string(wifi_.rssi()) + "}";
  store_.update("local:wifi", wifiUp ? wifi_.ssid() : (wifi_.setupApActive() ? "setup AP" : "offline"), wattrs, "", 0,
                now);
  store_.update("local:brightness", std::to_string(power_.brightness()), "{}", "", 0, now);
  store_.update("local:power_mode", power_.mode() == PowerMode::Event ? "on" : "off",
                power_.mode() == PowerMode::Event ? "{\"mode\":\"event\"}" : "{\"mode\":\"home\"}", "", 0, now);
  store_.update("local:haptics", s.haptics ? "on" : "off", "{}", "", 0, now);
  store_.update("local:sound", s.sound ? "on" : "off", "{}", "", 0, now);
  store_.update("local:demo", demo_ ? "on" : "off", "{}", "", 0, now);
  std::string be;
  auto dot = [](LinkState l) { return l == LinkState::Ok ? "\xE2\x97\x8F" : "\xE2\x97\x8B"; };
  if (cfgUi_->ha.enabled) be += std::string("HA ") + dot(demo_ ? LinkState::Ok : ha_.link()) + " ";
  if (cfgUi_->mqtt.enabled) be += std::string("MQ ") + dot(demo_ ? LinkState::Ok : mqtt_.link()) + " ";
  MemStats m = sys_.mem();
  std::string sattrs = "{\"backends\":\"" + be + "\",\"heap\":" + std::to_string(m.heapFree) + "}";
  store_.update("local:system", "v" PCD_FW_VERSION, sattrs, "", 0, now);
}

void App::applyPower(uint32_t now) {
  int pct = batteryPercent();
  PowerDecision d = power_.evaluate(now, pct, battery_.charging(), battery_.usb());
  wifiPowerSave_ = d.wifiPowerSave;
  if (d.screen != screen_) {
    if (d.screen == ScreenState::Off) {
      hal_.displaySleep(true);
      if (cfgUi_->settings.lockOnSleep) ui_.setLocked(true);
      if (power_.mode() == PowerMode::Home && !cpuSlow_) {
        setCpuFrequencyMhz(80);  // Wi-Fi keeps working at 80 MHz
        cpuSlow_ = true;
        PCD_LOGI("power", "screen off: CPU 80 MHz");
      }
    } else {
      if (cpuSlow_) {
        setCpuFrequencyMhz(240);
        cpuSlow_ = false;
        PCD_LOGI("power", "screen on: CPU 240 MHz");
      }
      if (screen_ == ScreenState::Off) {
        hal_.displaySleep(false);
        ui_.fullRedraw();
      }
    }
    screen_ = d.screen;
  }
  if (screen_ != ScreenState::Off) hal_.setBrightness(d.brightness);
  // Lift-to-wake: lightweight IMU polling while the screen is off (no deep sleep needed).
  if (d.pollImu && now - lastImu_ > 200) {
    lastImu_ = now;
    float a[3];
    if (hal_.accel(a[0], a[1], a[2])) {
      if (imuValid_) {
        float delta = std::fabs(a[0] - imuLast_[0]) + std::fabs(a[1] - imuLast_[1]) + std::fabs(a[2] - imuLast_[2]);
        if (delta > 0.35f) {
          power_.activity(now);
          PCD_LOGD("pwr", "lift-to-wake (delta %.2f g)", delta);
        }
      }
      for (int i = 0; i < 3; ++i) imuLast_[i] = a[i];
      imuValid_ = true;
    }
  } else if (!d.pollImu) {
    imuValid_ = false;
  }
  if (d.lowBattery && now - lastLowWarn_ > 10 * 60 * 1000) {
    lastLowWarn_ = now;
    fb_.play(Pattern::Warning, now);
    ui_.showToast("Battery low (" + std::to_string(pct) + "%)", palette::kError, 4000);
  }
  if (d.deepSleep && !ota_.inProgress()) {
    PCD_LOGW("pwr", d.criticalBattery ? "critical battery - deep sleep" : "idle - deep sleep");
    gfx_.canvas().fillScreen(col(palette::kBackground));
    gfx_.text(d.criticalBattery ? "Battery empty - charging needed" : "Sleeping - touch to wake", 160, 120, Font::M,
              palette::kTextDim, align::kMC);
    gfx_.invalidateAll();
    gfx_.flush();
    hal_.setBrightness(30);
    delay(1500);
    hal_.deepSleepUntilTouch();
  }
}

// ---------------------------------------------------------------------------
// UiHost
// ---------------------------------------------------------------------------
uint32_t App::submit(const std::string& widgetKey, ActionType type, const std::string& json, ActionPhase phase,
                     std::string& error) {
  ActionRequest req;
  req.id = queue_.nextId();
  req.widgetKey = widgetKey;
  req.type = type;
  req.phase = phase;
  req.json = json;
  // Event mode: stale commands are worse than lost ones.
  req.ttlMs = power_.mode() == PowerMode::Event ? 1500 : 4000;
  if (type == ActionType::Sequence) req.ttlMs += 2000;
  const uint32_t id = req.id;
  switch (queue_.push(std::move(req), millis(), phase == ActionPhase::Up ? 0 : 300)) {
    case ActionQueue::Push::Ok: return id;
    case ActionQueue::Push::Full: error = "busy - try again"; return 0;
    case ActionQueue::Push::Duplicate: error = "duplicate press ignored"; return 0;
  }
  return 0;
}

void App::routeResult(uint32_t id, ResultKind kind, const std::string& msg) {
  if (waiter_.deliver(id, kind, msg)) return;
  ActionResult r;
  r.id = id;
  r.kind = kind;
  r.message = msg;
  {
    std::lock_guard<std::mutex> l(recentMu_);
    recent_[id] = r;
    while (recent_.size() > 32) recent_.erase(recent_.begin());
  }
  results_.push(std::move(r));
}

bool App::local(const std::string& json, std::string& message) {
  JsonDocument d;
  if (deserializeJson(d, json)) {
    message = "invalid command";
    return false;
  }
  std::string cmd = d["command"] | "";
  uint32_t now = millis();
  if (cmd == "brightness_up" || cmd == "brightness_down" || cmd == "set_brightness") {
    int b = power_.brightness();
    if (cmd == "brightness_up") b += 10;
    else if (cmd == "brightness_down") b -= 10;
    else b = d["value"] | b;
    b = b < 5 ? 5 : (b > 100 ? 100 : b);
    power_.setBrightness((uint8_t)b);
    persistSetting([b](JsonDocument& c) { c["display"]["brightness"] = b; });
    updateLocalEntities(now, true);
    return true;
  }
  if (cmd == "screen_off") {
    power_.forceScreenOff(now);
    return true;
  }
  if (cmd == "toggle_power_mode" || cmd == "set_power_mode") {
    PowerMode m = cmd == "set_power_mode" ? (std::string(d["mode"] | "home") == "event" ? PowerMode::Event : PowerMode::Home)
                                          : (power_.mode() == PowerMode::Event ? PowerMode::Home : PowerMode::Event);
    power_.setMode(m);
    persistSetting([m](JsonDocument& c) { c["power"]["mode"] = m == PowerMode::Event ? "event" : "home"; });
    message = m == PowerMode::Event ? "EVENT mode: always on, fastest response" : "HOME mode: power saving";
    updateLocalEntities(now, true);
    return true;
  }
  if (cmd == "toggle_haptics" || cmd == "toggle_sound") {
    bool haptic = cmd == "toggle_haptics";
    bool v = haptic ? !cfgUi_->settings.haptics : !cfgUi_->settings.sound;
    persistSetting([haptic, v](JsonDocument& c) { c["feedback"][haptic ? "haptics" : "sound"] = v; });
    // Applied immediately to the running config copy.
    Config* mut = const_cast<Config*>(cfgUi_);
    if (haptic) mut->settings.haptics = v;
    else mut->settings.sound = v;
    fb_.configure(mut->settings.haptics, mut->settings.hapticStrength, mut->settings.sound, mut->settings.volume);
    updateLocalEntities(now, true);
    return true;
  }
  if (cmd == "toggle_demo") {
    bool v = !demo_;
    Report rep;
    bool ok = cfgStore_.patch([v](JsonDocument& c) { c["demo"]["enabled"] = v; }, rep);
    if (!ok) {
      message = "could not save: " + rep.summary(1);
      return false;
    }
    loadConfig();
    pendingCfgFlag_ = true;
    message = v ? "Demo mode on: nothing is sent to real devices" : "Demo mode off: connecting to real backends";
    return true;
  }
  if (cmd == "start_setup_ap") {
    setupApRequest_ = true;
    message = "Starting setup access point\xE2\x80\xA6";
    return true;
  }
  if (cmd == "reboot") {
    requestReboot(800);
    message = "Rebooting\xE2\x80\xA6";
    return true;
  }
  if (cmd == "web_unlock") {
    webUnlockedUntil_ = now + 10 * 60 * 1000;
    message = "Web configurator unlocked for 10 minutes";
    return true;
  }
  if (cmd == "identify") {
    fb_.play(Pattern::Confirm, now);
    return true;
  }
  if (cmd == "unlock") {
    ui_.setLocked(false);
    return true;
  }
  message = "unknown command '" + cmd + "'";
  return false;
}

void App::handleUiCommand(const std::string& json) {
  JsonDocument d;
  if (deserializeJson(d, json)) return;
  std::string type = d["type"] | "";
  if (type == "nav") ui_.navigate(d["to"] | "");
  else if (type == "local") {
    std::string msg;
    std::string cmd = d["command"] | "";
    if (cmd == "lock") ui_.setLocked(true);
    else if (cmd == "clear_group") ui_.clearGroup(d["group"] | "");
    else if (!local(json, msg)) ui_.showToast(msg, palette::kError);
    else if (!msg.empty()) ui_.showToast(msg, palette::kTextDim);
  }
}

void App::persistSetting(std::function<void(JsonDocument&)> fn) {
  // Flash writes happen on the fetch task so the UI never stalls.
  fetchJobs_.push([this, fn]() {
    Report rep;
    if (!cfgStore_.patch(fn, rep)) PCD_LOGW("app", "setting not saved: %s", rep.summary(1).c_str());
  });
}

const HistoryBuffer* App::history(const std::string& entity, uint32_t periodS) {
  std::string key = entity + "#" + std::to_string(periodS);
  std::lock_guard<std::mutex> l(histMu_);
  for (const auto& h : hist_) {
    if (h.entity != entity || h.periodS != periodS) continue;
    auto v = histUiVer_.find(key);
    if (v == histUiVer_.end() || v->second != h.version) {
      histUi_[key] = h.buf;
      histUiVer_[key] = h.version;
    }
    return &histUi_[key];
  }
  return nullptr;
}

bool App::satKey(const std::string& conn, uint16_t key, SatKeyView& out) {
  if (demo_) {
    std::lock_guard<std::mutex> l(demoMu_);
    const auto& keys = demoModel_.satKeys();
    if (key >= keys.size()) return false;
    out = SatKeyView();
    out.online = demoFault_ == DemoModel::Fault::None;
    out.hasColor = true;
    out.color = keys[key].color;
    out.textColor = keys[key].textColor;
    out.text = keys[key].text;
    out.rev = demoSatRev_;
    return true;
  }
  std::lock_guard<std::mutex> l(satMu_);
  for (auto& s : sats_)
    if (s->connectionId() == conn) return s->key(key, out);
  out = SatKeyView();
  out.online = false;
  out.text = "";
  return true;
}

bool App::satPress(const std::string& conn, uint16_t key, bool down, std::string& error) {
  if (demo_) {
    std::lock_guard<std::mutex> l(demoMu_);
    if (demoFault_ != DemoModel::Fault::None) {
      error = "Companion offline (simulated)";
      return false;
    }
    if (demoModel_.satPress(key, down)) ++demoSatRev_;
    return true;
  }
  std::lock_guard<std::mutex> l(satMu_);
  for (auto& s : sats_)
    if (s->connectionId() == conn) return s->press(key, down, error);
  error = "Companion Satellite is disabled for this connection";
  return false;
}

void App::status(StatusInfo& out) {
  const Navigator& nav = ui_.nav();
  const Profile* p = nav.profile();
  const Page* pg = nav.page();
  out.profile = p ? p->name : "";
  out.page = pg ? pg->title : "";
  if (nav.builtinSettings()) out.page = "Settings";
  out.accent = p && p->hasAccent ? p->accent : cfgUi_->settings.accent;
  out.pagePos = nav.visiblePosition();
  out.pageCount = nav.visibleCount();
  bool simWifiDown = demo_ && demoFault_ == DemoModel::Fault::WifiDown;
  out.wifi = wifi_.connected() && !simWifiDown;
  out.wifiConnecting = !simWifiDown && (wifi_.state() == WifiManager::State::Connecting ||
                                        wifi_.state() == WifiManager::State::Scanning);
  out.rssi = wifi_.rssi();
  out.setupAp = wifi_.setupApActive();
  out.battery = batteryPercent();
  out.charging = battery_.charging();
  out.usb = battery_.usb();
  out.lowBattery = out.battery >= 0 && out.battery <= cfgUi_->settings.lowBatteryPct && !out.charging;
  time_t t = time(nullptr);
  struct tm lt;
  localtime_r(&t, &lt);
  if (lt.tm_year >= 124) {
    char b[8];
    strftime(b, sizeof(b), "%H:%M", &lt);
    out.time = b;
  }
  out.demo = demo_;
  out.safeMode = sys_.safeMode();
  out.nBackends = 0;
  auto add = [&](const char* label, LinkState st) {
    if (out.nBackends >= 4) return;
    BackendBadge& b = out.backends[out.nBackends++];
    strncpy(b.label, label, 3);
    b.state = st;
  };
  LinkState demoState = demoFault_ == DemoModel::Fault::None ? LinkState::Ok : LinkState::Error;
  if (cfgUi_->ha.enabled) add("HA", demo_ ? demoState : ha_.link());
  bool sat = false;
  for (const auto& c : cfgUi_->companion) sat |= c.satellite.enabled;
  if (sat) {
    LinkState ls = LinkState::Off;
    if (demo_) ls = demoState;
    else {
      std::lock_guard<std::mutex> l(satMu_);
      for (auto& s : sats_) ls = s->link();
    }
    add("CP", ls);
  }
  if (cfgUi_->mqtt.enabled) add("MQ", demo_ ? demoState : mqtt_.link());
  bool obsOn = false;
  for (const auto& o : cfgUi_->obs) obsOn |= o.enabled;
  if (obsOn) add("OB", demo_ ? demoState : obs_.link());
  // Connection-loss alert (vibration) when the primary backend drops.
  bool haReady = ha_.ready();
  if (!demo_ && cfgUi_->ha.enabled && haWasReady_ && !haReady && cfgUi_->settings.connectionAlerts) {
    fb_.play(Pattern::Warning, millis());
    ui_.showToast("Home Assistant disconnected", palette::kWarn, 2500);
  }
  haWasReady_ = haReady;
}

void App::feedback(Pattern p) { fb_.play(p, millis()); }

void App::pageChanged(const std::string& profile, const std::string& page) {
  if (cfgUi_->settings.rememberLastPage) devState_.setLocation(profile, page, millis());
}

// ---------------------------------------------------------------------------
// Web services
// ---------------------------------------------------------------------------
std::string App::configJson() {
  std::string json;
  if (!cfgStore_.readFile("/config/config.json", json)) json = ConfigStore::defaultJson();
  return json;
}

bool App::saveConfig(const std::string& json, Report& report) {
  auto cfg = std::make_shared<Config>();
  if (!cfgStore_.save(json, *cfg, report)) return false;
  {
    std::lock_guard<std::mutex> l(cfgMu_);
    pendingCfg_ = cfg;
  }
  pendingCfgFlag_ = true;  // applied on the UI task
  return true;
}

bool App::restorePreviousConfig(Report& report) {
  if (!cfgStore_.restorePrevious(report)) return false;
  loadConfig();
  pendingCfgFlag_ = true;
  return true;
}

void App::factoryReset() {
  cfgStore_.factoryReset();
  secrets_.factoryReset();
  requestReboot(1000);
}

// Setup access point screen: shows how to join the setup network and, live,
// what the deck is doing with the network the user saved there.
void App::updateSetupScreen(uint32_t now) {
  if (ui_.takeSetupDismiss()) setupApStopRequest_ = true;
  if (!wifi_.setupApActive()) {
    if (setupShown_) {
      ui_.hideSetup();
      setupShown_ = false;
      std::string ip = wifi_.ip();
      if (!ip.empty()) ui_.showToast("Wi-Fi: " + ip, palette::kGood);
    }
    return;
  }
  if (setupShown_ && (int32_t)(now - setupCheckAt_) < 0) return;
  setupCheckAt_ = now + 500;

  SetupInfo si;
  si.ssid = wifi_.apSsid();
  si.password = wifi_.apPassword();
  si.url = "http://" + wifi_.apIp();
  si.qr = "WIFI:T:WPA;S:" + si.ssid + ";P:" + si.password + ";;";
  bool online = wifi_.state() == WifiManager::State::Connected;
  std::string ip = online ? wifi_.ip() : std::string();
  if (online && !ip.empty()) {
    si.dismissible = true;
    si.netSsid = wifi_.ssid();
    si.netUrl = "http://" + ip;
    auto cfg = configShared();
    if (cfg && cfg->settings.mdns) si.netAltUrl = "http://" + cfg->settings.hostname + ".local";
    if (wifi_.setupApManual()) {
      si.message = "Online at " + si.netUrl + " (" + si.netSsid + "). Tap to close the setup network.";
    } else {
      si.connected = true;
      si.message = "Switch your phone back to " + si.netSsid +
                   " and open the address. Tap to close; this setup network closes by itself in 2 minutes.";
    }
  } else if (wifi_.savedCount() == 0) {
    si.message = "No Wi-Fi configured yet.";
  } else if (wifi_.failReason() != 0) {
    si.warn = true;
    std::string why = WifiManager::reasonText(wifi_.failReason());
    si.message = "Can't join " + wifi_.failSsid() + ": " + why + (why.back() == '?' ? " " : ". ") +
                 "Still retrying. You can correct it at the address above.";
  } else {
    std::string target = wifi_.ssid();
    si.message = target.empty() ? std::string("Connecting\xE2\x80\xA6") : "Connecting to " + target + "\xE2\x80\xA6";
  }
  if (wifi_.setupApManual()) si.dismissible = true;  // the user opened it, so they may close it

  if (!setupShown_ || !(si == shownSetup_)) {
    bool changed = setupShown_ && (si.connected != shownSetup_.connected || si.warn != shownSetup_.warn);
    ui_.showSetup(si);
    shownSetup_ = si;
    if (!setupShown_ || changed) power_.activity(now);  // wake the screen for news
    setupShown_ = true;
  }
}

void App::secretsChanged() {
  auto cfg = configShared();
  if (cfg) uiJobs_.push([this, cfg]() { configureBackends(*cfg); });
}

void App::wifiChanged() { wifi_.reload(); }

void App::requestReboot(uint32_t delayMs) {
  uint32_t at = millis() + delayMs;
  rebootAt_ = at ? at : 1;
}

bool App::webAllowed() const {
  auto cfg = configShared();
  if (!cfg || !cfg->settings.webOnDemand) return true;
  if (wifi_.setupApActive()) return true;
  return (int32_t)(webUnlockedUntil_.load() - millis()) > 0;
}

uint32_t App::testAction(const std::string& json, std::string& error) {
  auto cfg = configShared();
  JsonDocument d;
  if (deserializeJson(d, json, DeserializationOption::NestingLimit(kConfigNestingLimit))) {
    error = "invalid JSON";
    return 0;
  }
  Report rep;
  if (!validateAction(d.as<JsonVariantConst>(), *cfg, "action", rep, 0)) {
    error = rep.summary(2);
    return 0;
  }
  ActionType t = actionTypeFromString(d["type"] | "");
  if (isLocalAction(t)) {
    uiCommands_.push(std::string(json));
    error = "";
    return 0;
  }
  // Test presses use the same pipeline (and the same demo isolation) as the device.
  ActionRequest req;
  req.id = queue_.nextId();
  uint32_t id = req.id;
  req.type = t;
  req.json = json;
  req.ttlMs = 4000;
  req.fromWeb = true;
  req.widgetKey = "web-test";
  switch (queue_.push(std::move(req), millis(), 0)) {
    case ActionQueue::Push::Ok: return id;
    default: error = "action queue full"; return 0;
  }
}

bool App::actionResult(uint32_t id, ActionResult& out) {
  std::lock_guard<std::mutex> l(recentMu_);
  auto it = recent_.find(id);
  if (it == recent_.end()) return false;
  out = it->second;
  return true;
}

bool App::runOnUi(std::function<void()> fn, uint32_t timeoutMs) {
  SemaphoreHandle_t done = xSemaphoreCreateBinary();
  bool pushed = uiJobs_.push([fn, done]() {
    fn();
    xSemaphoreGive(done);
  });
  if (!pushed) {
    vSemaphoreDelete(done);
    return false;
  }
  bool ok = xSemaphoreTake(done, pdMS_TO_TICKS(timeoutMs)) == pdTRUE;
  if (ok) vSemaphoreDelete(done);  // on timeout the job still references it; leak rather than crash
  return ok;
}

std::string App::statesJson(const std::vector<std::string>& ids) {
  JsonDocument d;
  JsonObject o = d.to<JsonObject>();
  for (const auto& id : ids) {
    EntityState st;
    if (!store_.get(id, st)) continue;
    JsonObject e = o[id].to<JsonObject>();
    e["state"] = st.state;
    e["known"] = st.known;
    e["online"] = st.online;
    JsonDocument a;
    if (!deserializeJson(a, st.attrs)) e["attributes"] = a;
    e["last_updated"] = st.lastUpdated;
  }
  std::string out;
  serializeJson(d, out);
  return out;
}

std::string App::statusJson() {
  JsonDocument d;
  auto cfg = configShared();
  d["firmware"] = PCD_FW_VERSION;
  d["device_id"] = deviceId_;
  d["hostname"] = hostname_;
  d["uptime_s"] = millis() / 1000;
  d["reset_reason"] = sys_.resetReason();
  d["safe_mode"] = sys_.safeMode();
  d["config_source"] = cfgSource_;
  d["demo"] = demo_.load();
  d["power_mode"] = power_.mode() == PowerMode::Event ? "event" : "home";
  d["page"] = ui_.currentPageKey();
  d["ota_partition"] = ota_.runningPartition();
  JsonObject w = d["wifi"].to<JsonObject>();
  w["state"] = wifi_.stateName();
  w["ssid"] = wifi_.ssid();
  w["ip"] = wifi_.ip();
  w["rssi"] = wifi_.rssi();
  w["setup_ap"] = wifi_.setupApActive();
  w["disconnects"] = wifi_.disconnectCount();
  JsonObject sn = d["sensors"].to<JsonObject>();
  sn["tof"] = sensors_.tofStatus();
  sn["nfc"] = sensors_.nfcStatus();
  sn["stream_clients"] = sensors_.wsClients();
  JsonObject b = d["battery"].to<JsonObject>();
  b["percent"] = batteryPercent();
  b["millivolts"] = battery_.millivolts();
  b["charging"] = battery_.charging();
  b["usb"] = battery_.usb();
  b["pmic"] = hal_.pmicName();
  JsonObject be = d["backends"].to<JsonObject>();
  be["home_assistant"] = demo_ ? "demo" : ha_.statusText();
  be["mqtt"] = demo_ ? "demo" : mqtt_.statusText();
  be["obs"] = demo_ ? "demo" : obs_.statusText();
  {
    std::lock_guard<std::mutex> l(satMu_);
    JsonArray sa = be["satellite"].to<JsonArray>();
    for (auto& s : sats_) {
      JsonObject so = sa.add<JsonObject>();
      so["connection"] = s->connectionId();
      so["status"] = s->statusText();
    }
  }
  MemStats m = sys_.mem();
  JsonObject mem = d["memory"].to<JsonObject>();
  mem["heap_free"] = m.heapFree;
  mem["heap_min_free"] = m.heapMinFree;
  mem["heap_largest_block"] = m.heapLargest;
  mem["psram_free"] = m.psramFree;
  mem["psram_total"] = m.psramTotal;
  mem["fs_used"] = cfgStore_.usedBytes();
  mem["fs_total"] = cfgStore_.totalBytes();
  d["entities_tracked"] = store_.size();
  d["action_queue"] = queue_.size();
  std::string out;
  serializeJson(d, out);
  return out;
}

}  // namespace pcd
