// Bitfocus Companion Satellite client: the deck registers as a remote control
// surface (TCP 16622, protocol verified against Companion's SatelliteApi.ts).
//
// * ADD-DEVICE with KEYS_TOTAL/KEYS_PER_ROW, COLORS=hex, TEXT, optional BITMAPS
//   (raw RGB or PNG when Companion advertises it in CAPS), BRIGHTNESS opt-out
// * KEY-STATE updates (colour, text, bitmap, pressed) -> key views for the UI
// * KEY-PRESS on touch down / up; presses are never queued while offline
// * PING every 2 s (Companion drops sockets idle for 5 s); reconnect with
//   backoff; after reconnecting Companion re-sends every key (resync)
#pragma once

#include <WiFi.h>

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "integrations/HomeAssistant.h"
#include "pcd/Satellite.h"

namespace pcd {

class SatelliteClient {
 public:
  void configure(const CompanionConn& conn, const std::string& deviceId);
  void loop(uint32_t nowMs, bool wifiUp);  // network task
  bool press(uint16_t key, bool down, std::string& error);  // UI task
  bool key(uint16_t key, SatKeyView& out) const;
  LinkState link() const { return link_.load(); }
  std::string statusText() const;
  const std::string& connectionId() const { return conn_.id; }
  std::string apiVersion() const;

 private:
  void connect(uint32_t now);
  void drop(const char* why);
  void handleLine(const std::string& line, uint32_t now);
  void addDevice();
  void send(const std::string& msg);
  void setKey(const sat::KeyState& ks);

  CompanionConn conn_;
  std::string deviceId_;
  WiFiClient sock_;
  sat::LineBuffer lines_{160 * 1024};
  std::atomic<LinkState> link_{LinkState::Off};
  bool tcpUp_ = false, added_ = false, wantPng_ = false, pngSupported_ = false;
  uint32_t beginAt_ = 0, lastPing_ = 0, lastRx_ = 0, retryAt_ = 0;
  Backoff backoff_{1000, 30000};
  std::string api_, lastError_;
  mutable SemaphoreHandle_t mu_ = xSemaphoreCreateMutex();  // created at construction (before any task uses it)
  std::vector<SatKeyView> keys_;
  struct Press {
    uint16_t key;
    bool down;
  };
  BoundedQueue<Press> presses_{16};
};

}  // namespace pcd
