#include "net/ActionWorker.h"

#include <ArduinoJson.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <esp_task_wdt.h>

#include <ctime>

#include "core/Log.h"
#include "net/Http.h"
#include "pcd/Codec.h"
#include "pcd/Rules.h"

namespace pcd {

// ---------------------------------------------------------------------------
void ResultWaiter::expect(uint32_t id) {
  std::lock_guard<std::mutex> l(mu_);
  slots_[id] = Slot();
}

bool ResultWaiter::deliver(uint32_t id, ResultKind kind, const std::string& msg) {
  {
    std::lock_guard<std::mutex> l(mu_);
    auto it = slots_.find(id);
    if (it == slots_.end()) return false;
    it->second.done = true;
    it->second.kind = kind;
    it->second.msg = msg;
  }
  cv_.notify_all();
  return true;
}

bool ResultWaiter::wait(uint32_t id, uint32_t timeoutMs, ResultKind& kind, std::string& msg) {
  std::unique_lock<std::mutex> l(mu_);
  bool ok = cv_.wait_for(l, std::chrono::milliseconds(timeoutMs), [&] { return slots_[id].done; });
  kind = slots_[id].kind;
  msg = slots_[id].msg;
  slots_.erase(id);
  if (!ok) {
    kind = ResultKind::Failed;
    msg = "timeout";
  }
  return ok;
}

// ---------------------------------------------------------------------------
void ActionWorker::start(const Env& env) {
  env_ = env;
  xTaskCreatePinnedToCore(taskFn, "pcd_actions", 8192, this, 2, nullptr, 0);
}

void ActionWorker::taskFn(void* arg) { static_cast<ActionWorker*>(arg)->run(); }

bool ActionWorker::secretLookup(const std::string& name, std::string& out) {
  return env_.secrets && env_.secrets->get(name, out);
}

void ActionWorker::run() {
  esp_task_wdt_add(nullptr);
  std::vector<ActionRequest> expired;
  for (;;) {
    esp_task_wdt_reset();
    ActionRequest req;
    expired.clear();
    bool got = env_.queue->pop(req, millis(), 500, &expired);
    for (auto& e : expired) {
      PCD_LOGW("act", "dropped expired request %u (%s)", (unsigned)e.id, e.widgetKey.c_str());
      env_.report(e.id, ResultKind::Expired, "too old - not sent");
    }
    if (!got) continue;
    // Re-check age with a fresh clock (the request may have waited behind a slow one).
    if (req.ttlMs && millis() - req.enqueuedMs > req.ttlMs) {
      env_.report(req.id, ResultKind::Expired, "too old - not sent");
      continue;
    }
    ResultKind kind = ResultKind::Failed;
    std::string msg;
    bool sync = exec(req.id, req.json, req.type, req.phase, 0, kind, msg);
    if (sync) env_.report(req.id, kind, msg);
    if (kind == ResultKind::Failed && sync) PCD_LOGW("act", "%s failed: %s", actionTypeName(req.type), msg.c_str());
  }
}

bool ActionWorker::exec(uint32_t id, const std::string& jsonIn, ActionType type, ActionPhase phase, int depth,
                        ResultKind& kind, std::string& msg) {
  std::shared_ptr<const Config> cfg = env_.config();
  if (!cfg) {
    kind = ResultKind::Rejected;
    msg = "no configuration";
    return true;
  }
  // Demo isolation: nothing leaves the device.
  if (env_.demo && env_.demo() && type != ActionType::Sequence) {
    uint32_t latency = 0;
    kind = env_.demoExec(jsonIn, phase, msg, latency);
    if (latency) vTaskDelay(pdMS_TO_TICKS(latency));
    return true;
  }
  if (type == ActionType::Sequence) {
    kind = execSequence(jsonIn, depth, msg);
    return true;
  }
  if (type == ActionType::Nav || type == ActionType::Local) {
    env_.uiCommand(jsonIn);
    kind = ResultKind::Acked;
    return true;
  }
  if (type == ActionType::Delay) {
    JsonDocument d;
    deserializeJson(d, jsonIn);
    vTaskDelay(pdMS_TO_TICKS((uint32_t)(d["ms"] | 0)));
    kind = ResultKind::Acked;
    return true;
  }
  if (!env_.wifiUp()) {
    kind = ResultKind::Rejected;
    msg = "Wi-Fi offline";
    return true;
  }
  std::string json = jsonIn;
  std::string missing;
  if (!expandSecrets(json, [this](const std::string& n, std::string& v) { return secretLookup(n, v); }, &missing)) {
    kind = ResultKind::Rejected;
    msg = "secret '" + missing + "' is not set";
    return true;
  }
  std::string err;
  switch (type) {
    case ActionType::Ha:
    case ActionType::HaScript:
    case ActionType::HaScene:
    case ActionType::HaEvent:
      if (!env_.ha->submit(id, json, err)) {
        kind = ResultKind::Rejected;
        msg = err;
        return true;
      }
      return false;
    case ActionType::Mqtt:
      if (!env_.mqtt->submit(id, json, err)) {
        kind = ResultKind::Rejected;
        msg = err;
        return true;
      }
      return false;
    case ActionType::Obs: {
      JsonDocument d;
      deserializeJson(d, json);
      if (env_.obs->connectionId() != (d["connection"] | "")) {
        kind = ResultKind::Rejected;
        msg = "only the first enabled OBS connection is supported";
        return true;
      }
      if (!env_.obs->submit(id, json, err)) {
        kind = ResultKind::Rejected;
        msg = err;
        return true;
      }
      return false;
    }
    case ActionType::Companion: kind = execCompanion(json, phase, *cfg, msg); return true;
    case ActionType::Http: kind = execHttp(json, *cfg, msg); return true;
    case ActionType::Osc: kind = execOsc(json, *cfg, msg); return true;
    case ActionType::Tcp: kind = execSocket(json, true, *cfg, msg); return true;
    case ActionType::Udp: kind = execSocket(json, false, *cfg, msg); return true;
    case ActionType::Gateway: kind = execGateway(json, *cfg, msg); return true;
    default:
      kind = ResultKind::Rejected;
      msg = "unsupported action";
      return true;
  }
}

ResultKind ActionWorker::execSequence(const std::string& json, int depth, std::string& msg) {
  JsonDocument d;
  if (deserializeJson(d, json, DeserializationOption::NestingLimit(16))) {
    msg = "invalid sequence";
    return ResultKind::Failed;
  }
  bool stopOnError = d["stop_on_error"] | true;
  int n = 0, failed = 0;
  bool anyAck = false;
  for (JsonVariantConst step : d["steps"].as<JsonArrayConst>()) {
    std::string sj;
    serializeJson(step, sj);
    ActionType t = actionTypeFromString(step["type"] | "");
    uint32_t sub = env_.queue->nextId() | 0x80000000u;  // never collides with UI request ids
    env_.waiter->expect(sub);
    ResultKind k = ResultKind::Failed;
    std::string m;
    bool sync = exec(sub, sj, t, ActionPhase::Trigger, depth + 1, k, m);
    if (sync) env_.waiter->deliver(sub, k, m);
    env_.waiter->wait(sub, 8000, k, m);
    ++n;
    if (k == ResultKind::Acked) anyAck = true;
    if (k == ResultKind::Failed || k == ResultKind::Rejected || k == ResultKind::Expired) {
      ++failed;
      msg = "step " + std::to_string(n) + ": " + m;
      if (stopOnError) return ResultKind::Failed;
    }
    esp_task_wdt_reset();
  }
  if (failed) return ResultKind::Failed;
  msg = std::to_string(n) + " steps done";
  return anyAck ? ResultKind::Acked : ResultKind::Sent;
}

std::string ActionWorker::companionPath(const std::string& json, ActionPhase phase, std::string* error) {
  JsonDocument d;
  if (deserializeJson(d, json)) {
    if (error) *error = "invalid action";
    return "";
  }
  std::string mode = d["mode"] | "press";
  const char* verb = "press";
  if (phase == ActionPhase::Down) verb = "down";
  else if (phase == ActionPhase::Up) verb = "up";
  else if (mode != "press") verb = "press";
  // Documented Companion HTTP remote control endpoint:
  //   POST /api/location/<page>/<row>/<column>/press|down|up
  return "/api/location/" + std::to_string(d["page"] | 1) + "/" + std::to_string(d["row"] | 0) + "/" +
         std::to_string(d["column"] | 0) + "/" + verb;
}

ResultKind ActionWorker::execCompanion(const std::string& json, ActionPhase phase, const Config& cfg, std::string& msg) {
  JsonDocument d;
  deserializeJson(d, json);
  const CompanionConn* c = cfg.findCompanion(d["connection"] | "");
  if (!c) {
    msg = "unknown Companion connection";
    return ResultKind::Rejected;
  }
  HttpRequest req;
  req.method = "POST";
  req.url = "http://" + c->host + ":" + std::to_string(c->port) + companionPath(json, phase, &msg);
  req.timeoutMs = cfg.settings.httpTimeoutMs;
  HttpResponse resp;
  if (!httpRequest(req, resp, 256)) {
    msg = "Companion: " + resp.error;
    return ResultKind::Failed;
  }
  if (resp.status >= 200 && resp.status < 300) {
    msg = "Companion accepted";
    return ResultKind::Acked;
  }
  msg = "Companion HTTP " + std::to_string(resp.status);
  return ResultKind::Failed;
}

ResultKind ActionWorker::execHttp(const std::string& json, const Config& cfg, std::string& msg) {
  JsonDocument d;
  deserializeJson(d, json, DeserializationOption::NestingLimit(16));
  HttpRequest req;
  req.method = d["method"] | "GET";
  std::string url = d["url"] | "";
  const HttpTarget* t = cfg.findHttp(d["target"] | "");
  if (t) {
    if (url.rfind("http", 0) != 0) {
      std::string base = t->baseUrl;
      if (!base.empty() && base.back() == '/' && !url.empty() && url[0] == '/') base.pop_back();
      url = base + url;
    }
    req.caFile = t->caFile;
    req.insecure = t->insecureTls;
    if (!t->headersJson.empty()) {
      std::string hj = t->headersJson;
      std::string missing;
      if (!expandSecrets(hj, [this](const std::string& n, std::string& v) { return secretLookup(n, v); }, &missing)) {
        msg = "secret '" + missing + "' is not set";
        return ResultKind::Rejected;
      }
      JsonDocument h;
      if (!deserializeJson(h, hj))
        for (JsonPair kv : h.as<JsonObject>()) req.headers.push_back({kv.key().c_str(), kv.value().as<std::string>()});
    }
  }
  req.url = url;
  for (JsonPair kv : d["headers"].as<JsonObject>()) req.headers.push_back({kv.key().c_str(), kv.value().as<std::string>()});
  if (d["body"].is<const char*>()) {
    req.body = d["body"].as<const char*>();
    req.contentType = d["content_type"] | "text/plain";
  } else if (!d["body"].isNull()) {
    serializeJson(d["body"], req.body);
    req.contentType = d["content_type"] | "application/json";
  }
  req.timeoutMs = cfg.settings.httpTimeoutMs;
  HttpResponse resp;
  if (!httpRequest(req, resp, 512)) {
    msg = resp.error;
    return ResultKind::Failed;
  }
  msg = "HTTP " + std::to_string(resp.status);
  return resp.status >= 200 && resp.status < 300 ? ResultKind::Acked : ResultKind::Failed;
}

ResultKind ActionWorker::execOsc(const std::string& json, const Config& cfg, std::string& msg) {
  JsonDocument d;
  deserializeJson(d, json);
  const HostTarget* t = cfg.findOsc(d["target"] | "");
  if (!t) {
    msg = "unknown OSC target";
    return ResultKind::Rejected;
  }
  std::vector<OscArg> args;
  std::string argsJson;
  if (!d["args"].isNull()) serializeJson(d["args"], argsJson);
  if (!oscArgsFromJson(argsJson, args, &msg)) return ResultKind::Failed;
  std::vector<uint8_t> pkt = oscEncode(d["address"] | "", args);
  if (pkt.empty()) {
    msg = "invalid OSC address";
    return ResultKind::Failed;
  }
  WiFiUDP udp;
  if (!udp.beginPacket(t->host.c_str(), t->port)) {
    msg = "cannot resolve " + t->host;
    return ResultKind::Failed;
  }
  udp.write(pkt.data(), pkt.size());
  bool ok = udp.endPacket();
  msg = ok ? "OSC sent (UDP, unacknowledged)" : "UDP send failed";
  return ok ? ResultKind::Sent : ResultKind::Failed;
}

ResultKind ActionWorker::execSocket(const std::string& json, bool tcp, const Config& cfg, std::string& msg) {
  JsonDocument d;
  deserializeJson(d, json);
  std::string host = d["host"] | "";
  uint16_t port = d["port"] | 0;
  std::string payload = d["payload"] | "";
  std::vector<uint8_t> bytes;
  if (std::string(d["encoding"] | "text") == "hex") {
    if (!hexDecode(payload, bytes)) {
      msg = "invalid hex payload";
      return ResultKind::Failed;
    }
  } else {
    bytes.assign(payload.begin(), payload.end());
  }
  if (tcp) {
    WiFiClient c;
    if (!c.connect(host.c_str(), port, cfg.settings.connectTimeoutMs)) {
      msg = "cannot connect to " + host;
      return ResultKind::Failed;
    }
    size_t w = c.write(bytes.data(), bytes.size());
    c.flush();
    c.stop();
    msg = w == bytes.size() ? "TCP sent" : "TCP write failed";
    return w == bytes.size() ? ResultKind::Sent : ResultKind::Failed;
  }
  WiFiUDP udp;
  if (!udp.beginPacket(host.c_str(), port)) {
    msg = "cannot resolve " + host;
    return ResultKind::Failed;
  }
  udp.write(bytes.data(), bytes.size());
  bool ok = udp.endPacket();
  msg = ok ? "UDP sent (unacknowledged)" : "UDP send failed";
  return ok ? ResultKind::Sent : ResultKind::Failed;
}

ResultKind ActionWorker::execGateway(const std::string& json, const Config& cfg, std::string& msg) {
  JsonDocument d;
  deserializeJson(d, json);
  std::string id = d["target"] | "";
  const GatewayTarget* g = cfg.findGateway(id);
  if (!g) {
    msg = "unknown gateway";
    return ResultKind::Rejected;
  }
  std::string token;
  if (!secretLookup("gateway_token:" + id, token)) {
    msg = "gateway token not set";
    return ResultKind::Rejected;
  }
  HttpRequest req;
  req.method = "POST";
  std::string base = g->url;
  if (!base.empty() && base.back() == '/') base.pop_back();
  req.url = base + "/v1/commands/" + std::string(d["command"] | "");
  req.caFile = g->caFile;
  req.insecure = g->insecureTls;
  req.timeoutMs = cfg.settings.httpTimeoutMs;
  req.headers.push_back({"Authorization", "Bearer " + token});
  req.headers.push_back({"X-PCD-Device", env_.hostname});
  req.headers.push_back({"X-PCD-Timestamp", std::to_string((long long)time(nullptr))});
  req.headers.push_back({"X-PCD-Request-Id", std::to_string(env_.queue->nextId()) + "-" + std::to_string(esp_random())});
  req.contentType = "application/json";
  req.body = "{}";
  HttpResponse resp;
  if (!httpRequest(req, resp, 512)) {
    msg = "gateway: " + resp.error;
    return ResultKind::Failed;
  }
  if (resp.status == 403) {
    msg = "gateway: command not allowed";
    return ResultKind::Failed;
  }
  msg = "gateway HTTP " + std::to_string(resp.status);
  return resp.status >= 200 && resp.status < 300 ? ResultKind::Acked : ResultKind::Failed;
}

}  // namespace pcd
