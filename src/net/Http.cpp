#include "net/Http.h"

#include <HTTPClient.h>
#include <LittleFS.h>
#include <NetworkClientSecure.h>
#include <WiFi.h>

#include <map>
#include <memory>
#include <mutex>

#include "core/Log.h"
#include "pcd/Util.h"

namespace pcd {

namespace {
std::mutex caMu;
std::map<std::string, std::string> caCache;

class StreamSource : public CharSource {
 public:
  StreamSource(WiFiClient* s, uint32_t timeoutMs) : s_(s), timeout_(timeoutMs) {}
  // Reads in blocks: per-byte read() plus connected() (a socket call each)
  // made a few hundred KB of Home Assistant states take minutes.
  int read() override {
    if (pos_ < len_) return buf_[pos_++];
    uint32_t start = millis();
    for (;;) {
      int n = s_->available();
      if (n > 0) {
        int r = s_->read(buf_, n < (int)sizeof(buf_) ? n : (int)sizeof(buf_));
        if (r > 0) {
          len_ = r;
          pos_ = 0;
          return buf_[pos_++];
        }
      } else if (!s_->connected()) {
        return -1;
      }
      if (millis() - start > timeout_) return -1;
      delay(2);
    }
  }

 private:
  WiFiClient* s_;
  uint32_t timeout_;
  uint8_t buf_[1024];
  int pos_ = 0, len_ = 0;
};

struct Prepared {
  std::unique_ptr<WiFiClient> plain;
  std::unique_ptr<NetworkClientSecure> secure;
  std::string ca;
  WiFiClient* client = nullptr;
};

bool prepare(const HttpRequest& req, Prepared& p, std::string& error) {
  UrlParts u;
  if (!parseUrl(req.url, u) || (u.scheme != "http" && u.scheme != "https")) {
    error = "invalid URL";
    return false;
  }
  if (!WiFi.isConnected()) {
    error = "Wi-Fi offline";
    return false;
  }
  if (u.secure) {
    p.secure.reset(new NetworkClientSecure());
    if (!req.caFile.empty()) {
      if (!loadCaPem(req.caFile, p.ca)) {
        error = "CA file not found: " + req.caFile;
        return false;
      }
      p.secure->setCACert(p.ca.c_str());
    } else if (req.insecure) {
      p.secure->setInsecure();
    } else {
      error = "https needs a CA certificate (ca_file) or explicit insecure_tls";
      return false;
    }
    p.secure->setTimeout((req.timeoutMs + 999) / 1000);
    p.client = p.secure.get();
  } else {
    p.plain.reset(new WiFiClient());
    p.client = p.plain.get();
  }
  return true;
}

void applyRequest(HTTPClient& http, const HttpRequest& req) {
  http.setTimeout(req.timeoutMs);
  http.setConnectTimeout(req.timeoutMs);
  http.setReuse(false);
  http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  if (req.http10) http.useHTTP10(true);
  http.setUserAgent("PocketControlDeck/" PCD_FW_VERSION);
  for (const auto& h : req.headers) http.addHeader(h.first.c_str(), h.second.c_str());
  if (!req.contentType.empty()) http.addHeader("Content-Type", req.contentType.c_str());
}
}  // namespace

bool loadCaPem(const std::string& path, std::string& pem) {
  std::lock_guard<std::mutex> l(caMu);
  auto it = caCache.find(path);
  if (it != caCache.end()) {
    pem = it->second;
    return true;
  }
  File f = LittleFS.open(path.c_str(), "r");
  if (!f || f.size() > 16384) return false;
  std::string s(f.size(), '\0');
  f.read((uint8_t*)&s[0], s.size());
  f.close();
  if (s.find("-----BEGIN CERTIFICATE-----") == std::string::npos) return false;
  caCache[path] = s;
  pem = s;
  return true;
}

bool httpRequest(const HttpRequest& req, HttpResponse& resp, size_t maxBody) {
  resp = HttpResponse();
  Prepared p;
  if (!prepare(req, p, resp.error)) return false;
  HTTPClient http;
  if (!http.begin(*p.client, req.url.c_str())) {
    resp.error = "cannot open connection";
    return false;
  }
  applyRequest(http, req);
  std::string m = toLower(req.method);
  int code;
  if (m == "get") code = http.GET();
  else if (m == "delete") code = http.sendRequest("DELETE", (uint8_t*)req.body.data(), req.body.size());
  else if (m == "post") code = http.POST((uint8_t*)req.body.data(), req.body.size());
  else if (m == "put") code = http.PUT((uint8_t*)req.body.data(), req.body.size());
  else if (m == "patch") code = http.PATCH((uint8_t*)req.body.data(), req.body.size());
  else code = http.sendRequest(req.method.c_str(), (uint8_t*)req.body.data(), req.body.size());
  resp.status = code;
  if (code <= 0) {
    resp.error = HTTPClient::errorToString(code).c_str();
    http.end();
    return false;
  }
  int len = http.getSize();
  if (len != 0) {
    WiFiClient* s = http.getStreamPtr();
    uint32_t start = millis();
    while (s && (s->connected() || s->available()) && resp.body.size() < maxBody && millis() - start < req.timeoutMs) {
      int c = s->read();
      if (c < 0) {
        if (len > 0 && (int)resp.body.size() >= len) break;
        delay(1);
        continue;
      }
      resp.body += (char)c;
      if (len > 0 && (int)resp.body.size() >= len) break;
    }
  }
  http.end();
  return true;
}

bool httpStream(const HttpRequest& reqIn, int& status, std::string& error,
                const std::function<void(CharSource&)>& onBody) {
  HttpRequest req = reqIn;
  req.http10 = true;  // no chunked transfer encoding -> raw JSON on the stream
  Prepared p;
  if (!prepare(req, p, error)) return false;
  HTTPClient http;
  if (!http.begin(*p.client, req.url.c_str())) {
    error = "cannot open connection";
    return false;
  }
  applyRequest(http, req);
  status = http.GET();
  if (status != 200) {
    error = status > 0 ? "HTTP " + std::to_string(status) : HTTPClient::errorToString(status).c_str();
    http.end();
    return false;
  }
  StreamSource src(http.getStreamPtr(), req.timeoutMs);
  onBody(src);
  http.end();
  return true;
}

}  // namespace pcd
