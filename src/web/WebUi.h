// Configuration web server (Arduino-ESP32 WebServer in its own task).
//
// Security model (docs/ARCHITECTURE.md "Security"):
//  * HTTP digest authentication (user "admin", password stored in NVS)
//  * before an admin password exists the API answers only clients on the
//    setup access point (192.168.4.0/24)
//  * every state-changing request must carry "X-PCD-CSRF: 1" (custom header,
//    so cross-site pages cannot forge requests without a CORS preflight)
//  * optional "on demand" mode: API locked unless unlocked on the device
//  * secrets are write-only through the API
#pragma once

#include <WebServer.h>

#include <string>
#include <vector>

namespace pcd {

class App;

class WebUi {
 public:
  void start(App* app);

 private:
  static void task(void* arg);
  void routes();
  bool guard(bool mutating);
  bool fromSetupNetwork();
  uint32_t lastAuthLog_ = 0;
  void sendJson(int code, const std::string& body);
  void sendError(int code, const std::string& msg);
  bool serveStatic(const std::string& path);

  void hStatus();
  void hConfigGet(bool attachment);
  void hConfigPut(bool validateOnly);
  void hRestorePrevious();
  void hFactoryReset();
  void hSecretsGet();
  void hSecretsPut();
  void hWifiGet();
  void hWifiPut();
  void hWifiScan();
  void hWifiStatus();
  void hEntities();
  bool refreshEntityCache(std::string& error);
  struct EntityRow {
    std::string e, n, s, u, d;  // id, friendly name, state, unit, device class
  };
  std::vector<EntityRow> entCache_;  // PSRAM; web task only
  uint32_t entCacheAt_ = 0;
  void hStates();
  void hActionTest();
  void hActionResult();
  void hIconsList();
  void hIconUpload();
  void hIconDelete();
  void hCertUpload();
  void hLogs();
  void hScreenshot();
  void hOtaUpload();
  void hOtaDone();
  void hSdBackup();
  void hSdList();
  void hSdRestore();
  void hLocal();

  App* app_ = nullptr;
  WebServer server_{80};
  std::string uploadBuf_;
  std::string uploadError_;
  bool uploadOk_ = false;
};

}  // namespace pcd
