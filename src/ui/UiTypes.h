// Types shared between the UI and the application layer.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "hal/Hal.h"
#include "pcd/ActionQueue.h"
#include "pcd/Color.h"
#include "pcd/Config.h"
#include "pcd/HaProtocol.h"
#include "pcd/StateStore.h"
#include "storage/Assets.h"

namespace pcd {

enum class LinkState : uint8_t { Off, Connecting, Ok, Error };

struct BackendBadge {
  char label[4] = {0};
  LinkState state = LinkState::Off;
};

struct StatusInfo {
  std::string profile, page;
  Rgb accent;
  int pagePos = 0, pageCount = 0;
  bool wifi = false, wifiConnecting = false;
  int rssi = -100;
  int battery = -1;
  bool charging = false, usb = false, lowBattery = false;
  std::string time;
  BackendBadge backends[4];
  int nBackends = 0;
  bool demo = false, locked = false, safeMode = false, setupAp = false;
  bool operator==(const StatusInfo& o) const;
  bool operator!=(const StatusInfo& o) const { return !(*this == o); }
};

struct SatKeyView {
  bool online = false;
  bool hasColor = false;
  uint32_t color = 0x202530, textColor = 0xFFFFFF;
  std::string text;
  bool pressed = false;
  uint32_t rev = 0;
  std::shared_ptr<const std::vector<uint8_t>> bitmap;  // RGB565 (w*h*2) or PNG bytes
  uint16_t bw = 0, bh = 0;
  bool png = false;
};

struct SetupInfo {
  std::string ssid, password, url, qr;  // how to join the setup network
  std::string message;                  // live status line
  bool warn = false;                    // message is a problem
  bool connected = false;               // success view: the deck joined netSsid
  bool dismissible = false;             // a tap or button press closes the setup network
  std::string netSsid, netUrl, netAltUrl;
  bool operator==(const SetupInfo& o) const {
    return ssid == o.ssid && password == o.password && url == o.url && qr == o.qr && message == o.message &&
           warn == o.warn && connected == o.connected && dismissible == o.dismissible && netSsid == o.netSsid &&
           netUrl == o.netUrl && netAltUrl == o.netAltUrl;
  }
};

// Implemented by the application (App); used by the UI task only.
class UiHost {
 public:
  virtual ~UiHost() = default;
  virtual const Config& config() const = 0;
  virtual StateStore& store() = 0;
  virtual bool demo() const = 0;
  // Remote action (backend). Returns request id or 0 (error set) if rejected.
  virtual uint32_t submit(const std::string& widgetKey, ActionType type, const std::string& json, ActionPhase phase,
                          std::string& error) = 0;
  // On-device command (type "local"). Returns false with a message on error.
  virtual bool local(const std::string& json, std::string& message) = 0;
  virtual const HistoryBuffer* history(const std::string& entity, uint32_t periodS) = 0;
  virtual bool satKey(const std::string& conn, uint16_t key, SatKeyView& out) = 0;
  virtual bool satPress(const std::string& conn, uint16_t key, bool down, std::string& error) = 0;
  virtual void status(StatusInfo& out) = 0;
  virtual void feedback(Pattern p) = 0;
  virtual void pageChanged(const std::string& profile, const std::string& page) = 0;
};

}  // namespace pcd
