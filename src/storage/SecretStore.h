// Credentials, stored in NVS separately from the configuration file.
//
// Secrets are never included in configuration exports, never returned by the
// web API (only "is set" flags) and never logged. Without ESP32 flash
// encryption, NVS contents can be read by anyone with physical access to the
// device and a USB cable - see docs/ARCHITECTURE.md "Security model".
#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <string>
#include <vector>

namespace pcd {

struct WifiNetwork {
  std::string ssid, pass;
  bool staticIp = false;
  std::string ip, gateway, mask, dns;
  uint8_t priority = 0;  // higher first when several are visible
};

class SecretStore {
 public:
  bool begin();
  // Well-known names: ha_token, mqtt_user, mqtt_password, admin_password,
  // ota_password, obs_password:<id>, gateway_token:<id>, and any custom name
  // referenced as ${secret:name} in the configuration.
  bool get(const std::string& name, std::string& out) const;
  bool has(const std::string& name) const;
  bool set(const std::string& name, const std::string& value);  // empty value erases
  std::vector<std::string> names() const;

  std::vector<WifiNetwork> wifi() const;
  bool setWifi(const std::vector<WifiNetwork>& nets);

  void factoryReset();

 private:
  bool loadMap(std::string& json) const;
  bool saveMap(const std::string& json);
  mutable SemaphoreHandle_t mu_ = xSemaphoreCreateMutex();  // created at construction (before any task uses it)
};

}  // namespace pcd
