#include "ota/Ota.h"

#include <ArduinoOTA.h>
#include <Update.h>
#include <esp_ota_ops.h>

#include "core/Log.h"

namespace pcd {

void OtaManager::begin(DeviceState* state, uint8_t crashCount) {
  state_ = state;
  if (state_ && state_->otaPending() && crashCount >= 2) {
    const esp_partition_t* other = esp_ota_get_next_update_partition(nullptr);
    if (other) {
      PCD_LOGE("ota", "new firmware crash-looped (%u resets) - rolling back to %s", crashCount, other->label);
      state_->setOtaPending(false);
      if (esp_ota_set_boot_partition(other) == ESP_OK) {
        delay(200);
        ESP.restart();
      }
    }
  }
}

void OtaManager::markStable() {
  if (state_ && state_->otaPending()) {
    state_->setOtaPending(false);
    PCD_LOGI("ota", "firmware marked as good");
  }
  // Harmless when the bootloader has no rollback support compiled in.
  esp_ota_mark_app_valid_cancel_rollback();
}

std::string OtaManager::runningPartition() const {
  const esp_partition_t* p = esp_ota_get_running_partition();
  return p ? p->label : "?";
}

bool OtaManager::start(size_t size, const std::string& md5, bool filesystem, std::string& error) {
  if (active_) {
    error = "update already in progress";
    return false;
  }
  fs_ = filesystem;
  if (!Update.begin(size ? size : UPDATE_SIZE_UNKNOWN, filesystem ? U_SPIFFS : U_FLASH)) {
    error = Update.errorString();
    return false;
  }
  if (!md5.empty() && !Update.setMD5(md5.c_str())) {
    Update.abort();
    error = "invalid MD5";
    return false;
  }
  active_ = true;
  written_ = 0;
  PCD_LOGI("ota", "%s update started (%u bytes)", filesystem ? "filesystem" : "firmware", (unsigned)size);
  return true;
}

bool OtaManager::write(const uint8_t* data, size_t len, std::string& error) {
  if (!active_) {
    error = "no update in progress";
    return false;
  }
  if (Update.write((uint8_t*)data, len) != len) {
    error = Update.errorString();
    abort();
    return false;
  }
  written_ += len;
  return true;
}

bool OtaManager::finish(std::string& error) {
  if (!active_) {
    error = "no update in progress";
    return false;
  }
  active_ = false;
  if (!Update.end(true)) {
    error = Update.errorString();
    PCD_LOGE("ota", "update failed: %s", error.c_str());
    return false;
  }
  if (!fs_ && state_) state_->setOtaPending(true);
  PCD_LOGI("ota", "update complete (%u bytes)", (unsigned)written_);
  return true;
}

void OtaManager::abort() {
  if (active_) Update.abort();
  active_ = false;
}

void OtaManager::enableArduinoOta(const std::string& hostname, const std::string& password) {
  if (password.size() < 8) {
    PCD_LOGW("ota", "ArduinoOTA not started: set an OTA password (8+ characters) first");
    return;
  }
  ArduinoOTA.setHostname(hostname.c_str());
  ArduinoOTA.setPassword(password.c_str());
  ArduinoOTA.setMdnsEnabled(false);  // mDNS is managed by the Wi-Fi manager
  ArduinoOTA.onStart([]() { PCD_LOGI("ota", "ArduinoOTA start"); });
  ArduinoOTA.onEnd([this]() {
    // Only a completely written image arms the crash-loop rollback.
    if (state_ && ArduinoOTA.getCommand() == U_FLASH) state_->setOtaPending(true);
  });
  ArduinoOTA.onError([](ota_error_t e) { PCD_LOGE("ota", "ArduinoOTA error %d", (int)e); });
  ArduinoOTA.begin();
  arduinoOta_ = true;
  PCD_LOGI("ota", "ArduinoOTA listening on port 3232");
}

void OtaManager::loop() {
  if (arduinoOta_) ArduinoOTA.handle();
}

}  // namespace pcd
