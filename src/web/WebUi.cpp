#include "web/WebUi.h"

#include <ArduinoJson.h>
#include <LittleFS.h>
#include <WiFi.h>

#include <algorithm>

#include "app/App.h"
#include "core/Log.h"
#include "generated/web_assets.h"
#include "net/Http.h"
#include "pcd/Codec.h"
#include "pcd/HaProtocol.h"

namespace pcd {

namespace {
// Shown by browsers that display the realm (Firefox, some Safari versions).
const char* kRealm = "Pocket Control Deck (user name: admin)";

// The user name in a Digest Authorization header ("" when absent).
std::string digestUser(const String& auth) {
  int k = auth.indexOf("username=\"");
  if (!auth.startsWith("Digest") || k < 0) return "";
  int start = k + 10, end = auth.indexOf('"', start);
  if (end < 0 || end - start > 64) return "";
  return auth.substring(start, end).c_str();
}
const char* kHeaders[] = {"X-PCD-CSRF", "X-MD5", "If-None-Match"};
}  // namespace

void WebUi::start(App* app) {
  app_ = app;
  xTaskCreatePinnedToCore(task, "pcd_web", 10240, this, 1, nullptr, 0);
}

void WebUi::task(void* arg) {
  WebUi* self = static_cast<WebUi*>(arg);
  self->routes();
  self->server_.collectHeaders(kHeaders, sizeof(kHeaders) / sizeof(kHeaders[0]));
  self->server_.begin();
  PCD_LOGI("web", "configurator listening on port 80");
  for (;;) {
    self->server_.handleClient();
    vTaskDelay(pdMS_TO_TICKS(2));
  }
}

bool WebUi::fromSetupNetwork() {
  IPAddress ip = server_.client().remoteIP();
  return app_->wifi().setupApActive() && ip[0] == 192 && ip[1] == 168 && ip[2] == 4;
}

bool WebUi::guard(bool mutating) {
  std::string pw;
  bool hasPw = app_->secrets().get("admin_password", pw);
  if (fromSetupNetwork()) {
    // Clients of the setup AP already proved physical access: its random WPA2
    // password is only ever shown on the deck's own screen. This is also the
    // recovery path for a lost admin password.
  } else if (!hasPw) {
    sendError(403, "No admin password set. Connect to the device's setup access point (Settings > Wi-Fi setup).");
    return false;
  } else {
    // The password is the secret; the user name is documented as "admin" but any
    // name is accepted, so a browser that remembered another name cannot loop
    // on the login prompt. Digest hashes the name the client sent, so use it.
    String auth = server_.header("Authorization");
    std::string user = digestUser(auth);
    if (!server_.authenticate(user.empty() ? "admin" : user.c_str(), pw.c_str())) {
      uint32_t now = millis();
      if (auth.length() && now - lastAuthLog_ > 10000) {
        lastAuthLog_ = now;
        PCD_LOGW("web", "login failed from %s (user name '%s'): wrong password", server_.client().remoteIP().toString().c_str(),
                 user.c_str());
      }
      server_.requestAuthentication(DIGEST_AUTH, kRealm, "authentication required");
      return false;
    }
  }
  if (!app_->webAllowed()) {
    sendError(423, "Web configuration is locked. Long-press the System tile on the device's Settings page to unlock it for 10 minutes.");
    return false;
  }
  if (mutating && server_.header("X-PCD-CSRF") != "1") {
    sendError(403, "missing X-PCD-CSRF header");
    return false;
  }
  return true;
}

void WebUi::sendJson(int code, const std::string& body) {
  server_.sendHeader("Cache-Control", "no-store");
  server_.send(code, "application/json", body.c_str());
}

void WebUi::sendError(int code, const std::string& msg) {
  JsonDocument d;
  d["ok"] = false;
  d["error"] = msg;
  std::string s;
  serializeJson(d, s);
  sendJson(code, s);
}

bool WebUi::serveStatic(const std::string& pathIn) {
  std::string path = pathIn == "/" ? "/index.html" : pathIn;
  if (path.find("..") != std::string::npos) return false;
  // 1) LittleFS override (uploaded with `pio run -t uploadfs`)
  std::string fsPath = "/www" + path + ".gz";
  if (LittleFS.exists(fsPath.c_str())) {
    File f = LittleFS.open(fsPath.c_str(), "r");
    const char* mime = "application/octet-stream";
    for (size_t i = 0; i < kWebAssetCount; ++i)
      if (path == kWebAssets[i].path) mime = kWebAssets[i].mime;
    if (path.size() > 5 && path.compare(path.size() - 5, 5, ".html") == 0) mime = "text/html; charset=utf-8";
    server_.sendHeader("Cache-Control", "no-cache");
    server_.streamFile(f, mime);
    f.close();
    return true;
  }
  // 2) Embedded copy
  for (size_t i = 0; i < kWebAssetCount; ++i) {
    const PcdWebAsset& a = kWebAssets[i];
    if (path != a.path) continue;
    if (server_.header("If-None-Match") == a.etag) {
      server_.send(304);
      return true;
    }
    server_.sendHeader("Content-Encoding", "gzip");
    server_.sendHeader("ETag", a.etag);
    server_.sendHeader("Cache-Control", "no-cache");
    server_.send_P(200, a.mime, (const char*)a.data, a.len);
    return true;
  }
  return false;
}

void WebUi::routes() {
  server_.enableCORS(false);
  server_.on("/api/ping", HTTP_GET, [this]() {
    std::string pw;
    JsonDocument d;
    d["ok"] = true;
    d["firmware"] = PCD_FW_VERSION;
    d["setup"] = app_->wifi().setupApActive();
    d["needs_password"] = !app_->secrets().get("admin_password", pw);
    d["wifi_ok"] = app_->wifi().state() == WifiManager::State::Connected;
    d["demo"] = app_->demoActive();
    std::string s;
    serializeJson(d, s);
    sendJson(200, s);
  });
  server_.on("/api/status", HTTP_GET, [this]() { hStatus(); });
  server_.on("/api/config", HTTP_GET, [this]() { hConfigGet(false); });
  server_.on("/api/config", HTTP_PUT, [this]() { hConfigPut(false); });
  server_.on("/api/config/validate", HTTP_POST, [this]() { hConfigPut(true); });
  server_.on("/api/config/export", HTTP_GET, [this]() { hConfigGet(true); });
  server_.on("/api/config/restore-previous", HTTP_POST, [this]() { hRestorePrevious(); });
  server_.on("/api/config/factory-reset", HTTP_POST, [this]() { hFactoryReset(); });
  server_.on("/api/secrets", HTTP_GET, [this]() { hSecretsGet(); });
  server_.on("/api/secrets", HTTP_PUT, [this]() { hSecretsPut(); });
  server_.on("/api/wifi", HTTP_GET, [this]() { hWifiGet(); });
  server_.on("/api/wifi", HTTP_PUT, [this]() { hWifiPut(); });
  server_.on("/api/wifi/scan", HTTP_GET, [this]() { hWifiScan(); });
  server_.on("/api/wifi/status", HTTP_GET, [this]() { hWifiStatus(); });
  server_.on("/api/ha/entities", HTTP_GET, [this]() { hEntities(); });
  server_.on("/api/states", HTTP_GET, [this]() { hStates(); });
  server_.on("/api/action/test", HTTP_POST, [this]() { hActionTest(); });
  server_.on("/api/action/result", HTTP_GET, [this]() { hActionResult(); });
  server_.on("/api/icons", HTTP_GET, [this]() { hIconsList(); });
  server_.on("/api/icons", HTTP_POST, [this]() { hIconUpload(); });
  server_.on("/api/icons", HTTP_DELETE, [this]() { hIconDelete(); });
  server_.on("/api/certs", HTTP_POST, [this]() { hCertUpload(); });
  server_.on("/api/logs", HTTP_GET, [this]() { hLogs(); });
  server_.on("/api/screenshot", HTTP_GET, [this]() { hScreenshot(); });
  server_.on("/api/ota", HTTP_POST, [this]() { hOtaDone(); }, [this]() { hOtaUpload(); });
  server_.on("/api/reboot", HTTP_POST, [this]() {
    if (!guard(true)) return;
    app_->requestReboot(1000);
    sendJson(200, "{\"ok\":true}");
  });
  server_.on("/api/sd/backup", HTTP_POST, [this]() { hSdBackup(); });
  server_.on("/api/sd/backups", HTTP_GET, [this]() { hSdList(); });
  server_.on("/api/sd/restore", HTTP_POST, [this]() { hSdRestore(); });
  server_.on("/api/local", HTTP_POST, [this]() { hLocal(); });
  server_.onNotFound([this]() {
    std::string uri = server_.uri().c_str();
    if (uri.rfind("/api/", 0) == 0) {
      sendError(404, "unknown endpoint");
      return;
    }
    // Captive-portal style redirect for the setup network.
    if (!serveStatic(uri)) {
      if (fromSetupNetwork()) {
        server_.sendHeader("Location", "http://192.168.4.1/");
        server_.send(302);
      } else {
        server_.send(404, "text/plain", "not found");
      }
    }
  });
}

// ---------------------------------------------------------------------------
void WebUi::hStatus() {
  if (!guard(false)) return;
  sendJson(200, app_->statusJson());
}

void WebUi::hConfigGet(bool attachment) {
  if (!guard(false)) return;
  std::string json = app_->configJson();
  if (attachment) {
    // Exports never contain secrets: they live in NVS, not in the config file.
    server_.sendHeader("Content-Disposition", "attachment; filename=\"pocketdeck-config.json\"");
  }
  sendJson(200, json);
}

void WebUi::hConfigPut(bool validateOnly) {
  if (!guard(true)) return;
  std::string body = server_.arg("plain").c_str();
  if (body.size() > 200 * 1024) {
    sendError(413, "configuration too large");
    return;
  }
  Report rep;
  bool ok;
  if (validateOnly) {
    Config tmp;
    ok = parseConfigJson(body.data(), body.size(), tmp, rep);
  } else {
    ok = app_->saveConfig(body, rep);
  }
  JsonDocument d;
  d["ok"] = ok;
  JsonArray issues = d["issues"].to<JsonArray>();
  for (const auto& i : rep.issues()) {
    JsonObject o = issues.add<JsonObject>();
    o["level"] = i.error ? "error" : "warning";
    o["path"] = i.path;
    o["message"] = i.message;
  }
  std::string s;
  serializeJson(d, s);
  sendJson(ok ? 200 : 400, s);
}

void WebUi::hRestorePrevious() {
  if (!guard(true)) return;
  Report rep;
  if (!app_->restorePreviousConfig(rep)) {
    sendError(400, rep.summary(3));
    return;
  }
  sendJson(200, "{\"ok\":true}");
}

void WebUi::hFactoryReset() {
  if (!guard(true)) return;
  JsonDocument d;
  deserializeJson(d, server_.arg("plain"));
  if (std::string(d["confirm"] | "") != "RESET") {
    sendError(400, "send {\"confirm\":\"RESET\"}");
    return;
  }
  sendJson(200, "{\"ok\":true,\"message\":\"factory reset, rebooting\"}");
  app_->factoryReset();
}

void WebUi::hSecretsGet() {
  if (!guard(false)) return;
  JsonDocument d;
  JsonArray arr = d["set"].to<JsonArray>();
  for (const auto& n : app_->secrets().names()) arr.add(n);  // names only, never values
  std::string s;
  serializeJson(d, s);
  sendJson(200, s);
}

void WebUi::hSecretsPut() {
  if (!guard(true)) return;
  JsonDocument d;
  if (deserializeJson(d, server_.arg("plain")) || !d.is<JsonObject>()) {
    sendError(400, "expected a JSON object of name: value");
    return;
  }
  bool adminChanged = false;
  for (JsonPair kv : d.as<JsonObject>()) {
    std::string name = kv.key().c_str();
    std::string value = kv.value() | "";
    if (name == "admin_password" && !value.empty() && value.size() < 8) {
      sendError(400, "admin password must have at least 8 characters");
      return;
    }
    if (name == "admin_password" && value.empty()) {
      sendError(400, "the admin password cannot be removed");
      return;
    }
    if (!app_->secrets().set(name, value)) {
      sendError(500, "could not store '" + name + "'");
      return;
    }
    adminChanged |= name == "admin_password";
  }
  app_->secretsChanged();
  sendJson(200, adminChanged ? "{\"ok\":true,\"reauth\":true}" : "{\"ok\":true}");
}

void WebUi::hWifiGet() {
  if (!guard(false)) return;
  JsonDocument d;
  JsonArray arr = d.to<JsonArray>();
  for (const auto& n : app_->secrets().wifi()) {
    JsonObject o = arr.add<JsonObject>();
    o["ssid"] = n.ssid;
    o["has_password"] = !n.pass.empty();
    o["static_ip"] = n.staticIp;
    o["ip"] = n.ip;
    o["gateway"] = n.gateway;
    o["mask"] = n.mask;
    o["dns"] = n.dns;
    o["priority"] = n.priority;
  }
  std::string s;
  serializeJson(d, s);
  sendJson(200, s);
}

void WebUi::hWifiPut() {
  if (!guard(true)) return;
  JsonDocument d;
  if (deserializeJson(d, server_.arg("plain")) || !d.is<JsonArray>()) {
    sendError(400, "expected an array of networks");
    return;
  }
  std::string pw;
  if (!app_->secrets().get("admin_password", pw)) {
    sendError(400, "set an admin password first");
    return;
  }
  auto existing = app_->secrets().wifi();
  std::vector<WifiNetwork> nets;
  for (JsonObjectConst o : d.as<JsonArrayConst>()) {
    WifiNetwork n;
    n.ssid = o["ssid"] | "";
    if (n.ssid.empty() || n.ssid.size() > 32) continue;
    if (o["password"].is<const char*>()) n.pass = o["password"].as<const char*>();
    else
      for (const auto& e : existing)
        if (e.ssid == n.ssid) n.pass = e.pass;  // keep the stored password
    if (!n.pass.empty() && (n.pass.size() < 8 || n.pass.size() > 63)) {
      sendError(400, "Wi-Fi password for '" + n.ssid + "' must be 8-63 characters");
      return;
    }
    n.staticIp = o["static_ip"] | false;
    n.ip = o["ip"] | "";
    n.gateway = o["gateway"] | "";
    n.mask = o["mask"] | "";
    n.dns = o["dns"] | "";
    n.priority = o["priority"] | 0;
    nets.push_back(n);
  }
  if (!app_->secrets().setWifi(nets)) {
    sendError(500, "could not store networks");
    return;
  }
  app_->wifiChanged();
  sendJson(200, "{\"ok\":true}");
}

void WebUi::hWifiScan() {
  if (!guard(false)) return;
  int n = WiFi.scanNetworks(false, false, false, 300);
  JsonDocument d;
  JsonArray arr = d.to<JsonArray>();
  for (int i = 0; i < n && i < 30; ++i) {
    JsonObject o = arr.add<JsonObject>();
    o["ssid"] = WiFi.SSID(i);
    o["rssi"] = WiFi.RSSI(i);
    o["secure"] = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
  }
  WiFi.scanDelete();
  std::string s;
  serializeJson(d, s);
  sendJson(200, s);
}

// What the deck is doing with the saved networks; polled by the setup wizard.
void WebUi::hWifiStatus() {
  if (!guard(false)) return;
  WifiManager& w = app_->wifi();
  JsonDocument d;
  bool online = w.state() == WifiManager::State::Connected;
  d["state"] = w.stateName();
  d["connected"] = online;
  d["ssid"] = w.ssid();
  if (online) d["ip"] = w.ip();
  d["saved"] = (unsigned)w.savedCount();
  if (w.failReason() != 0) {
    d["error"] = WifiManager::reasonText(w.failReason());
    d["error_ssid"] = w.failSsid();
    d["reason"] = w.failReason();
  }
  d["setup_ap"] = w.setupApActive();
  std::string s;
  serializeJson(d, s);
  sendJson(200, s);
}

void WebUi::hEntities() {
  if (!guard(false)) return;
  std::string q = toLower(server_.arg("q").c_str());
  std::string domain = server_.arg("domain").c_str();
  if (app_->demoActive()) {
    // Demo: offer the simulated entities so the editor is usable offline.
    auto cfg = app_->configShared();
    JsonDocument d;
    JsonArray arr = d.to<JsonArray>();
    for (const auto& e : cfg->referencedEntities()) {
      if (sourceOf(e) != Source::HomeAssistant) continue;
      if (!q.empty() && e.find(q) == std::string::npos) continue;
      if (!domain.empty() && entityDomain(e) != domain) continue;
      JsonObject o = arr.add<JsonObject>();
      o["e"] = e;
      o["n"] = e;
    }
    std::string s;
    serializeJson(d, s);
    sendJson(200, s);
    return;
  }
  if (!app_->ha().ready()) {
    sendError(503, "Home Assistant is not connected: " + app_->ha().statusText());
    return;
  }
  // One download of Home Assistant's states serves every keystroke of a search
  // for 30 s; the answer is sent whole (with a length), never half-streamed.
  std::string err;
  if ((entCache_.empty() || millis() - entCacheAt_ > 30000) && !refreshEntityCache(err) && entCache_.empty()) {
    sendError(502, "Could not read the entity list from Home Assistant: " + err);
    return;
  }
  JsonDocument d;
  JsonArray arr = d.to<JsonArray>();
  size_t count = 0;
  for (const auto& r : entCache_) {
    if (!domain.empty() && entityDomain(r.e) != domain) continue;
    if (!q.empty() && r.e.find(q) == std::string::npos && toLower(r.n).find(q) == std::string::npos) continue;
    JsonObject o = arr.add<JsonObject>();
    o["e"] = r.e;
    o["n"] = r.n;
    o["s"] = r.s;
    if (!r.u.empty()) o["u"] = r.u;
    if (!r.d.empty()) o["d"] = r.d;
    if (++count >= 300) break;
  }
  std::string out;
  serializeJson(d, out);
  sendJson(200, out);
}

bool WebUi::refreshEntityCache(std::string& err) {
  HaClient::Settings s = app_->ha().settings();
  HttpRequest req;
  req.url = s.cfg.url + "/api/states";
  req.headers.push_back({"Authorization", "Bearer " + s.token});
  req.caFile = s.cfg.caFile;
  req.insecure = s.cfg.insecureTls;
  req.timeoutMs = 10000;
  uint32_t t0 = millis();
  std::vector<EntityRow> rows;
  size_t skipped = 0;
  int status = 0;
  bool ok = httpStream(req, status, err, [&](CharSource& src) {
    // Large elements (forecasts, maps) are allowed: the text lives in PSRAM.
    JsonArrayScanner scan(src, 65536);
    if (!scan.enter()) return;
    JsonDocument filter;
    filter["entity_id"] = true;
    filter["state"] = true;
    filter["attributes"]["friendly_name"] = true;
    filter["attributes"]["unit_of_measurement"] = true;
    filter["attributes"]["device_class"] = true;
    std::string el;
    while (scan.next(el) && rows.size() < 5000) {
      JsonDocument e;
      if (deserializeJson(e, el, DeserializationOption::Filter(filter))) continue;
      EntityRow r;
      r.e = e["entity_id"] | "";
      if (r.e.empty()) continue;
      r.n = e["attributes"]["friendly_name"] | "";
      r.s = e["state"] | "";
      r.u = e["attributes"]["unit_of_measurement"] | "";
      r.d = e["attributes"]["device_class"] | "";
      rows.push_back(std::move(r));
    }
    skipped = scan.skipped();
  });
  if (!ok || rows.empty()) {
    if (err.empty()) err = "empty answer";
    PCD_LOGW("web", "entity list: %s", err.c_str());
    return false;
  }
  entCache_ = std::move(rows);
  entCacheAt_ = millis();
  PCD_LOGI("web", "entity list: %u entities in %u ms%s", (unsigned)entCache_.size(), (unsigned)(millis() - t0),
           skipped ? " (some oversized entries skipped)" : "");
  return true;
}

void WebUi::hStates() {
  if (!guard(false)) return;
  std::vector<std::string> ids = split(server_.arg("ids").c_str(), ',');
  if (ids.size() > 64) ids.resize(64);
  sendJson(200, app_->statesJson(ids));
}

void WebUi::hActionTest() {
  if (!guard(true)) return;
  std::string err;
  uint32_t id = app_->testAction(server_.arg("plain").c_str(), err);
  if (!id && !err.empty()) {
    sendError(400, err);
    return;
  }
  sendJson(200, "{\"ok\":true,\"id\":" + std::to_string(id) + ",\"demo\":" + (app_->demoActive() ? "true" : "false") + "}");
}

void WebUi::hActionResult() {
  if (!guard(false)) return;
  uint32_t id = (uint32_t)atol(server_.arg("id").c_str());
  ActionResult r;
  if (!app_->actionResult(id, r)) {
    sendJson(202, "{\"pending\":true}");
    return;
  }
  JsonDocument d;
  d["kind"] = resultKindName(r.kind);
  d["message"] = r.message;
  std::string s;
  serializeJson(d, s);
  sendJson(200, s);
}

void WebUi::hIconsList() {
  if (!guard(false)) return;
  JsonDocument d;
  JsonArray arr = d.to<JsonArray>();
  for (const auto& n : app_->icons().list()) arr.add(n);
  std::string s;
  serializeJson(d, s);
  sendJson(200, s);
}

void WebUi::hIconUpload() {
  if (!guard(true)) return;
  std::string name = server_.arg("name").c_str();
  // Body: base64 of the .pci produced by the browser converter (keeps WebServer simple).
  std::vector<uint8_t> raw;
  if (!base64Decode(server_.arg("plain").c_str(), raw)) {
    sendError(400, "body must be base64-encoded .pci data");
    return;
  }
  std::string err;
  if (!app_->icons().save(name, raw.data(), raw.size(), &err)) {
    sendError(400, err);
    return;
  }
  sendJson(200, "{\"ok\":true}");
}

void WebUi::hIconDelete() {
  if (!guard(true)) return;
  if (!app_->icons().remove(server_.arg("name").c_str())) {
    sendError(404, "icon not found");
    return;
  }
  sendJson(200, "{\"ok\":true}");
}

void WebUi::hCertUpload() {
  if (!guard(true)) return;
  std::string name = server_.arg("name").c_str();
  std::string pem = server_.arg("plain").c_str();
  if (name.empty() || name.find('/') != std::string::npos || name.find("..") != std::string::npos ||
      pem.find("-----BEGIN CERTIFICATE-----") == std::string::npos || pem.size() > 16384) {
    sendError(400, "expected ?name=<file>.pem and a PEM certificate body");
    return;
  }
  File f = LittleFS.open(("/certs/" + name).c_str(), "w");
  if (!f) {
    sendError(500, "cannot write certificate");
    return;
  }
  f.write((const uint8_t*)pem.data(), pem.size());
  f.close();
  sendJson(200, "{\"ok\":true,\"path\":\"/certs/" + name + "\"}");
}

void WebUi::hLogs() {
  if (!guard(false)) return;
  server_.sendHeader("Cache-Control", "no-store");
  server_.send(200, "text/plain; charset=utf-8", log::recent(16384).c_str());
}

void WebUi::hScreenshot() {
  if (!guard(false)) return;
  const uint16_t* fb = app_->frameBuffer();
  if (!fb) {
    sendError(503, "no frame buffer");
    return;
  }
  const int w = 320, h = 240, rowBytes = w * 3;
  const uint32_t size = 54 + rowBytes * h;
  uint8_t hdr[54] = {'B', 'M'};
  auto put32 = [&](int off, uint32_t v) {
    for (int i = 0; i < 4; ++i) hdr[off + i] = (uint8_t)(v >> (8 * i));
  };
  put32(2, size);
  put32(10, 54);
  put32(14, 40);
  put32(18, w);
  put32(22, h);
  hdr[26] = 1;
  hdr[28] = 24;
  put32(34, rowBytes * h);
  server_.setContentLength(size);
  server_.send(200, "image/bmp", "");
  NetworkClient c = server_.client();
  c.write(hdr, sizeof(hdr));
  std::vector<uint8_t> row(rowBytes);
  for (int y = h - 1; y >= 0; --y) {
    for (int x = 0; x < w; ++x) {
      uint16_t v = fb[y * w + x];
      v = (uint16_t)((v >> 8) | (v << 8));  // sprite memory is byte-swapped RGB565
      row[x * 3 + 2] = (uint8_t)((v >> 8) & 0xF8);
      row[x * 3 + 1] = (uint8_t)((v >> 3) & 0xFC);
      row[x * 3 + 0] = (uint8_t)((v << 3) & 0xF8);
    }
    c.write(row.data(), row.size());
  }
}

void WebUi::hOtaUpload() {
  HTTPUpload& up = server_.upload();
  if (up.status == UPLOAD_FILE_START) {
    uploadOk_ = false;
    uploadError_.clear();
    if (!guard(true)) {
      uploadError_ = "unauthorised";
      return;
    }
    bool fs = server_.arg("fs") == "1";
    std::string err;
    if (!app_->ota().start(0, server_.header("X-MD5").c_str(), fs, err)) uploadError_ = err;
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (!uploadError_.empty()) return;
    std::string err;
    if (!app_->ota().write(up.buf, up.currentSize, err)) uploadError_ = err;
  } else if (up.status == UPLOAD_FILE_END) {
    if (!uploadError_.empty()) return;
    std::string err;
    uploadOk_ = app_->ota().finish(err);
    if (!uploadOk_) uploadError_ = err;
  } else if (up.status == UPLOAD_FILE_ABORTED) {
    app_->ota().abort();
    uploadError_ = "upload aborted";
  }
}

void WebUi::hOtaDone() {
  if (uploadError_ == "unauthorised") return;  // response already sent by guard()
  if (!uploadOk_) {
    sendError(400, uploadError_.empty() ? "no firmware received" : uploadError_);
    return;
  }
  sendJson(200, "{\"ok\":true,\"message\":\"update installed, rebooting\"}");
  app_->requestReboot(1500);
}

void WebUi::hSdBackup() {
  if (!guard(true)) return;
  std::string json = app_->configJson(), file, err;
  bool ok = false;
  bool ran = app_->runOnUi([&]() { ok = app_->sd().backup(json, file, &err); }, 8000);
  if (!ran || !ok) {
    sendError(500, ran ? err : "device busy");
    return;
  }
  sendJson(200, "{\"ok\":true,\"file\":\"" + file + "\"}");
}

void WebUi::hSdList() {
  if (!guard(false)) return;
  std::vector<std::string> files;
  if (!app_->runOnUi([&]() { files = app_->sd().list(); }, 8000)) {
    sendError(500, "device busy");
    return;
  }
  JsonDocument d;
  JsonArray arr = d.to<JsonArray>();
  for (const auto& f : files) arr.add(f);
  std::string s;
  serializeJson(d, s);
  sendJson(200, s);
}

void WebUi::hSdRestore() {
  if (!guard(true)) return;
  std::string file = server_.arg("file").c_str(), json, err;
  bool ok = false;
  if (!app_->runOnUi([&]() { ok = app_->sd().read(file, json, &err); }, 8000) || !ok) {
    sendError(400, err.empty() ? "device busy" : err);
    return;
  }
  Report rep;
  if (!app_->saveConfig(json, rep)) {
    sendError(400, rep.summary(3));
    return;
  }
  sendJson(200, "{\"ok\":true}");
}

void WebUi::hLocal() {
  if (!guard(true)) return;
  std::string err;
  std::string body = server_.arg("plain").c_str();
  JsonDocument d;
  if (deserializeJson(d, body) || std::string(d["type"] | "") != "local") {
    sendError(400, "expected {\"type\":\"local\",\"command\":...}");
    return;
  }
  app_->testAction(body, err);
  sendJson(200, "{\"ok\":true}");
}

}  // namespace pcd
