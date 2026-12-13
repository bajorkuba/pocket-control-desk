#include "integrations/Satellite.h"

#include <esp_random.h>

#include "core/Log.h"
#include "pcd/Codec.h"

namespace pcd {

namespace {
struct Lock {
  SemaphoreHandle_t m;
  explicit Lock(SemaphoreHandle_t mu) : m(mu) { xSemaphoreTake(m, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(m); }
};
}  // namespace

void SatelliteClient::configure(const CompanionConn& conn, const std::string& deviceId) {
  if (!mu_) mu_ = xSemaphoreCreateMutex();
  Lock l(mu_);
  conn_ = conn;
  deviceId_ = deviceId;
  keys_.assign((size_t)conn.satellite.cols * conn.satellite.rows, SatKeyView());
  wantPng_ = conn.satellite.bitmaps == "png";
  link_ = conn.satellite.enabled ? LinkState::Connecting : LinkState::Off;
}

std::string SatelliteClient::statusText() const {
  Lock l(mu_);
  if (!conn_.satellite.enabled) return "disabled";
  if (link_.load() == LinkState::Ok) return "registered (API " + api_ + ")";
  return lastError_.empty() ? "connecting" : lastError_;
}

std::string SatelliteClient::apiVersion() const {
  Lock l(mu_);
  return api_;
}

bool SatelliteClient::key(uint16_t k, SatKeyView& out) const {
  if (!mu_) return false;
  Lock l(mu_);
  if (k >= keys_.size()) return false;
  out = keys_[k];
  out.online = link_.load() == LinkState::Ok;
  return true;
}

bool SatelliteClient::press(uint16_t k, bool down, std::string& error) {
  if (link_.load() != LinkState::Ok) {
    if (down) error = "Companion Satellite offline";
    return false;
  }
  if (!presses_.push(Press{k, down})) {
    error = "Companion busy";
    return false;
  }
  return true;
}

void SatelliteClient::send(const std::string& msg) {
  if (tcpUp_) sock_.write((const uint8_t*)msg.data(), msg.size());
}

void SatelliteClient::drop(const char* why) {
  if (tcpUp_) {
    std::string q;
    sat::format("QUIT", nullptr, "", {}, q);
    send(q);
    sock_.stop();
  }
  if (link_.load() == LinkState::Ok) PCD_LOGW("sat", "%s: %s", conn_.id.c_str(), why);
  tcpUp_ = added_ = false;
  lines_.clear();
  {
    Lock l(mu_);
    lastError_ = why;
    for (auto& k : keys_) ++k.rev;
  }
  link_ = LinkState::Error;
  // Presses made while offline are discarded, never replayed later.
  Press p;
  while (presses_.pop(p, 0)) {
  }
  retryAt_ = millis() + backoff_.next(esp_random());
}

void SatelliteClient::connect(uint32_t now) {
  link_ = LinkState::Connecting;
  if (!sock_.connect(conn_.host.c_str(), conn_.satellite.port, 2500)) {
    drop("cannot reach Companion");
    return;
  }
  sock_.setNoDelay(true);
  tcpUp_ = true;
  added_ = false;
  pngSupported_ = false;
  beginAt_ = 0;
  lastRx_ = lastPing_ = now;
  PCD_LOGI("sat", "connected to %s:%u", conn_.host.c_str(), conn_.satellite.port);
}

void SatelliteClient::addDevice() {
  std::vector<sat::Arg> args = {
      sat::Arg::S("PRODUCT_NAME", "Pocket Control Deck"),
      sat::Arg::N("KEYS_TOTAL", (double)conn_.satellite.cols * conn_.satellite.rows),
      sat::Arg::N("KEYS_PER_ROW", conn_.satellite.cols),
      sat::Arg::S("COLORS", "hex"),
      sat::Arg::B("TEXT", true),
      sat::Arg::B("TEXT_STYLE", false),
      sat::Arg::B("BRIGHTNESS", false),  // the deck manages its own backlight (API >= 1.7)
  };
  if (conn_.satellite.bitmaps != "off") args.push_back(sat::Arg::N("BITMAPS", conn_.satellite.bitmapSize));
  if (conn_.satellite.bitmaps == "png" && pngSupported_) args.push_back(sat::Arg::S("BITMAP_FORMAT", "png"));
  std::string msg;
  if (sat::format("ADD-DEVICE", nullptr, deviceId_, args, msg)) send(msg);
  added_ = true;
}

void SatelliteClient::setKey(const sat::KeyState& ks) {
  Lock l(mu_);
  if (ks.key < 0 || ks.key >= (int)keys_.size()) return;
  SatKeyView& k = keys_[ks.key];
  if (ks.hasColor) {
    k.hasColor = true;
    k.color = ks.color;
  }
  if (ks.hasTextColor) k.textColor = ks.textColor;
  if (ks.hasText) k.text = ks.text;
  k.pressed = ks.pressed;
  if (ks.hasBitmap) {
    if (ks.bitmap.rfind("data:image/png;base64,", 0) == 0) {
      auto bytes = std::make_shared<std::vector<uint8_t>>();
      if (base64Decode(ks.bitmap.substr(22), *bytes)) {
        k.bitmap = bytes;
        k.png = true;
        k.bw = k.bh = conn_.satellite.bitmapSize;
      }
    } else if (!ks.bitmap.empty()) {
      std::vector<uint8_t> rgb;
      size_t side = conn_.satellite.bitmapSize;
      if (base64Decode(ks.bitmap, rgb) && rgb.size() >= side * side * 3) {
        auto px = std::make_shared<std::vector<uint8_t>>(side * side * 2);
        uint16_t* out = (uint16_t*)px->data();
        for (size_t i = 0; i < side * side; ++i)
          out[i] = Rgb(rgb[i * 3], rgb[i * 3 + 1], rgb[i * 3 + 2]).rgb565();
        k.bitmap = px;
        k.png = false;
        k.bw = k.bh = (uint16_t)side;
      }
    } else {
      k.bitmap.reset();
    }
  }
  ++k.rev;
}

void SatelliteClient::handleLine(const std::string& line, uint32_t now) {
  std::string cmd, body;
  sat::splitCommand(line, cmd, body);
  cmd = toLower(cmd);
  sat::Params p = sat::parseParams(body);
  if (cmd == "begin") {
    {
      Lock l(mu_);
      api_ = p.str("ApiVersion", "1.0.0");
    }
    beginAt_ = now;
    PCD_LOGI("sat", "Companion %s, API %s", p.str("CompanionVersion").c_str(), p.str("ApiVersion").c_str());
    if (!sat::apiAtLeast(p.str("ApiVersion", "1.0.0"), 1, 12)) addDevice();  // no CAPS before 1.12
  } else if (cmd == "caps") {
    std::string formats = p.str("BITMAP_FORMATS");
    pngSupported_ = formats.find("png") != std::string::npos;
    if (!added_) addDevice();
  } else if (cmd == "add-device") {
    if (p.has("OK")) {
      link_ = LinkState::Ok;
      backoff_.reset();
      Lock l(mu_);
      lastError_.clear();
      for (auto& k : keys_) ++k.rev;
      PCD_LOGI("sat", "surface '%s' registered", deviceId_.c_str());
    } else {
      std::string m = p.str("MESSAGE", "rejected");
      PCD_LOGE("sat", "ADD-DEVICE failed: %s", m.c_str());
      drop(m.c_str());
    }
  } else if (cmd == "key-state") {
    sat::KeyState ks;
    if (sat::parseKeyState(p, conn_.satellite.cols, conn_.satellite.rows, ks)) setKey(ks);
  } else if (cmd == "keys-clear") {
    Lock l(mu_);
    for (auto& k : keys_) {
      uint32_t rev = k.rev + 1;
      k = SatKeyView();
      k.rev = rev;
    }
  } else if (cmd == "ping") {
    send("PONG " + body + "\n");
  } else if (cmd == "error") {
    PCD_LOGW("sat", "Companion error: %s", p.str("MESSAGE").c_str());
  }
  // PONG, BRIGHTNESS, LOCKED-STATE, VARIABLE-VALUE, DEVICE-CONFIG ... are ignored.
}

void SatelliteClient::loop(uint32_t now, bool wifiUp) {
  if (!conn_.satellite.enabled) return;
  if (!wifiUp) {
    if (tcpUp_) drop("Wi-Fi down");
    return;
  }
  if (!tcpUp_) {
    if ((int32_t)(now - retryAt_) >= 0) connect(now);
    return;
  }
  if (!sock_.connected()) {
    drop("connection closed");
    return;
  }
  char buf[1024];
  std::vector<std::string> lines;
  int guard = 0;
  while (sock_.available() && guard++ < 64) {
    int n = sock_.read((uint8_t*)buf, sizeof(buf));
    if (n <= 0) break;
    lastRx_ = now;
    if (!lines_.push(buf, (size_t)n, lines)) {
      drop("line too long");
      return;
    }
  }
  for (const auto& l : lines) handleLine(l, now);
  if (!tcpUp_) return;
  if (!added_ && beginAt_ && now - beginAt_ > 600) addDevice();  // CAPS never came
  Press pr;
  while (presses_.pop(pr, 0)) {
    std::string msg;
    sat::format("KEY-PRESS", nullptr, deviceId_, {sat::Arg::N("KEY", pr.key), sat::Arg::B("PRESSED", pr.down)}, msg);
    send(msg);
  }
  if (now - lastPing_ >= sat::kPingIntervalMs) {
    lastPing_ = now;
    send("PING pcd\n");
  }
  if (now - lastRx_ > 3 * sat::kIdleTimeoutMs) drop("no response");
}

}  // namespace pcd
