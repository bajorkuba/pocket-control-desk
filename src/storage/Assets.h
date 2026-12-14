// User icons (LittleFS), device state persistence (NVS) and microSD backups.
#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <cstdint>
#include <list>
#include <memory>
#include <string>
#include <vector>

namespace pcd {

// ---------------------------------------------------------------------------
// User icons: produced by the web configurator from PNG uploads.
// File format ".pci" (Pocket-deck Compact Icon), little endian:
//   "PCI1" | u16 width | u16 height | u8 format | u8 reserved | pixel data
//   format 0: A8 alpha mask (tinted with the label colour)
//   format 1: RGB565 pixels followed by an A8 alpha plane
struct UserIcon {
  uint16_t w = 0, h = 0;
  uint8_t format = 0;
  std::vector<uint8_t> data;  // in PSRAM for larger icons
};

class IconStore {
 public:
  static constexpr size_t kMaxIconBytes = 96 * 96 * 3 + 16;
  void begin();
  // name without extension; returns nullptr if missing or invalid.
  std::shared_ptr<const UserIcon> get(const std::string& name);
  bool save(const std::string& name, const uint8_t* data, size_t len, std::string* error);
  bool remove(const std::string& name);
  std::vector<std::string> list() const;
  static bool validName(const std::string& name);
  static bool validate(const uint8_t* data, size_t len, std::string* error);
  void clearCache();

 private:
  struct Entry {
    std::string name;
    std::shared_ptr<const UserIcon> icon;
  };
  std::list<Entry> cache_;
  SemaphoreHandle_t mu_ = xSemaphoreCreateMutex();  // created at construction (before any task uses it)
};

// ---------------------------------------------------------------------------
// Small device state kept in NVS: last page, wear-friendly (debounced writes).
class DeviceState {
 public:
  void begin();
  std::string lastProfile() const { return profile_; }
  std::string lastPage() const { return page_; }
  void setLocation(const std::string& profile, const std::string& page, uint32_t nowMs);
  void tick(uint32_t nowMs);  // performs the debounced write
  // Firmware update bookkeeping for software rollback.
  bool otaPending();
  void setOtaPending(bool pending);

 private:
  std::string profile_, page_;
  bool dirty_ = false;
  uint32_t dirtySince_ = 0;
};

// ---------------------------------------------------------------------------
// Optional configuration backups on the microSD card. The SD card shares the
// SPI bus with the display, so these functions must run on the UI task.
class SdBackup {
 public:
  bool available();
  bool backup(const std::string& json, std::string& fileOut, std::string* error);
  std::vector<std::string> list();
  bool read(const std::string& file, std::string& out, std::string* error);

 private:
  bool mount();
  bool mounted_ = false;
};

}  // namespace pcd
