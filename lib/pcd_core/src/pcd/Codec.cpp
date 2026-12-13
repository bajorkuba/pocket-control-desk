#include "pcd/Codec.h"

#include <ArduinoJson.h>

#include <cctype>
#include <cmath>
#include <cstring>

namespace pcd {

static const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string base64Encode(const uint8_t* d, size_t len) {
  std::string out;
  out.reserve(((len + 2) / 3) * 4);
  size_t i = 0;
  while (i + 2 < len) {
    uint32_t v = ((uint32_t)d[i] << 16) | ((uint32_t)d[i + 1] << 8) | d[i + 2];
    out += kB64[(v >> 18) & 63];
    out += kB64[(v >> 12) & 63];
    out += kB64[(v >> 6) & 63];
    out += kB64[v & 63];
    i += 3;
  }
  if (i < len) {
    uint32_t v = (uint32_t)d[i] << 16;
    if (i + 1 < len) v |= (uint32_t)d[i + 1] << 8;
    out += kB64[(v >> 18) & 63];
    out += kB64[(v >> 12) & 63];
    out += (i + 1 < len) ? kB64[(v >> 6) & 63] : '=';
    out += '=';
  }
  return out;
}

bool base64Decode(const std::string& in, std::vector<uint8_t>& out) {
  out.clear();
  out.reserve(in.size() * 3 / 4);
  uint32_t acc = 0;
  int bits = 0;
  size_t pad = 0;
  for (char c : in) {
    if (std::isspace((unsigned char)c)) continue;
    int v;
    if (c >= 'A' && c <= 'Z') v = c - 'A';
    else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
    else if (c >= '0' && c <= '9') v = c - '0' + 52;
    else if (c == '+' || c == '-') v = 62;
    else if (c == '/' || c == '_') v = 63;
    else if (c == '=') {
      ++pad;
      continue;
    } else return false;
    if (pad) return false;  // data after padding
    acc = (acc << 6) | (uint32_t)v;
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out.push_back((uint8_t)((acc >> bits) & 0xFF));
    }
  }
  return pad <= 2;
}

bool hexDecode(const std::string& in, std::vector<uint8_t>& out) {
  out.clear();
  int hi = -1;
  for (char c : in) {
    if (std::isspace((unsigned char)c)) continue;
    int v;
    if (c >= '0' && c <= '9') v = c - '0';
    else if (c >= 'a' && c <= 'f') v = c - 'a' + 10;
    else if (c >= 'A' && c <= 'F') v = c - 'A' + 10;
    else return false;
    if (hi < 0) hi = v;
    else {
      out.push_back((uint8_t)((hi << 4) | v));
      hi = -1;
    }
  }
  return hi < 0;
}

namespace {
void putPaddedString(std::vector<uint8_t>& b, const std::string& s) {
  b.insert(b.end(), s.begin(), s.end());
  size_t n = 4 - (s.size() % 4);  // at least one NUL terminator
  b.insert(b.end(), n, 0);
}
void putBE32(std::vector<uint8_t>& b, uint32_t v) {
  b.push_back((uint8_t)(v >> 24));
  b.push_back((uint8_t)(v >> 16));
  b.push_back((uint8_t)(v >> 8));
  b.push_back((uint8_t)v);
}
}  // namespace

std::vector<uint8_t> oscEncode(const std::string& address, const std::vector<OscArg>& args) {
  std::vector<uint8_t> b;
  if (address.empty() || address[0] != '/' || address.find(' ') != std::string::npos) return b;
  putPaddedString(b, address);
  std::string tags = ",";
  for (const auto& a : args) tags += a.type;
  putPaddedString(b, tags);
  for (const auto& a : args) {
    switch (a.type) {
      case 'i': putBE32(b, (uint32_t)a.i); break;
      case 'f': {
        uint32_t u;
        std::memcpy(&u, &a.f, 4);
        putBE32(b, u);
        break;
      }
      case 's': putPaddedString(b, a.s); break;
      default: break;  // T, F, N carry no data
    }
  }
  return b;
}

bool oscArgsFromJson(const std::string& json, std::vector<OscArg>& out, std::string* error) {
  out.clear();
  if (json.empty()) return true;
  JsonDocument doc;
  if (deserializeJson(doc, json) || !doc.is<JsonArray>()) {
    if (error) *error = "args must be a JSON array";
    return false;
  }
  for (JsonVariantConst v : doc.as<JsonArrayConst>()) {
    if (v.is<JsonObjectConst>()) {
      const char* t = v["t"] | "";
      JsonVariantConst val = v["v"];
      if (!std::strcmp(t, "i")) out.push_back(OscArg::Int(val.as<int32_t>()));
      else if (!std::strcmp(t, "f")) out.push_back(OscArg::Float(val.as<float>()));
      else if (!std::strcmp(t, "s")) out.push_back(OscArg::Str(val.as<const char*>() ? val.as<const char*>() : ""));
      else if (!std::strcmp(t, "T") || !std::strcmp(t, "F")) out.push_back(OscArg::Bool(t[0] == 'T'));
      else if (!std::strcmp(t, "N")) {
        OscArg a;
        a.type = 'N';
        out.push_back(a);
      } else {
        if (error) *error = std::string("unsupported OSC type '") + t + "'";
        return false;
      }
    } else if (v.is<bool>()) {
      out.push_back(OscArg::Bool(v.as<bool>()));
    } else if (v.is<long>()) {
      out.push_back(OscArg::Int(v.as<int32_t>()));
    } else if (v.is<double>()) {
      out.push_back(OscArg::Float(v.as<float>()));
    } else if (v.is<const char*>()) {
      out.push_back(OscArg::Str(v.as<const char*>()));
    } else {
      if (error) *error = "unsupported OSC argument";
      return false;
    }
  }
  return true;
}

}  // namespace pcd
