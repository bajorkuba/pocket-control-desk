// Authenticated firmware updates and software rollback.
//
// * Web upload (/api/ota, digest-authenticated) streams the image into the
//   inactive OTA slot via the Update library (optional MD5 check).
// * ArduinoOTA (espota) is available only when enabled in the configuration
//   and always requires the OTA password.
// * Rollback: after an update the new image must run 60 s without crashing.
//   If it crash-loops (>= 2 early panics/watchdog resets) the previous slot is
//   booted again. This works with the stock Arduino bootloader.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "storage/Assets.h"

namespace pcd {

class OtaManager {
 public:
  // Call early at boot with the crash counter from SysMon.
  void begin(DeviceState* state, uint8_t crashCount);
  void markStable();

  bool start(size_t size, const std::string& md5, bool filesystem, std::string& error);
  bool write(const uint8_t* data, size_t len, std::string& error);
  bool finish(std::string& error);
  void abort();
  bool inProgress() const { return active_; }
  size_t written() const { return written_; }

  void enableArduinoOta(const std::string& hostname, const std::string& password);
  void loop();  // network task
  std::string runningPartition() const;

 private:
  DeviceState* state_ = nullptr;
  bool active_ = false, fs_ = false, arduinoOta_ = false;
  size_t written_ = 0;
};

}  // namespace pcd
