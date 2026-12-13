// Blocking HTTP(S) helper for worker tasks (never call from the UI task).
//
// TLS policy: https requests require a CA certificate (PEM file on LittleFS)
// unless `insecure` was explicitly configured. There is no silent fallback to
// unverified TLS.
#pragma once

#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "pcd/HaProtocol.h"

namespace pcd {

struct HttpRequest {
  std::string method = "GET";
  std::string url;
  std::vector<std::pair<std::string, std::string>> headers;
  std::string body;
  std::string contentType;
  uint32_t timeoutMs = 3000;
  std::string caFile;      // LittleFS path of a PEM CA certificate
  bool insecure = false;   // explicit opt-out of certificate validation
  bool http10 = false;     // disables chunked encoding (for streaming parsers)
};

struct HttpResponse {
  int status = 0;          // HTTP status, or <= 0 on transport error
  std::string body;        // truncated to maxBody
  std::string error;
};

bool httpRequest(const HttpRequest& req, HttpResponse& resp, size_t maxBody = 4096);

// Streams the response body to `onBody` through a CharSource (for large JSON).
bool httpStream(const HttpRequest& req, int& status, std::string& error,
                const std::function<void(CharSource&)>& onBody);

// Loads a PEM file from LittleFS (cached).
bool loadCaPem(const std::string& path, std::string& pem);

}  // namespace pcd
