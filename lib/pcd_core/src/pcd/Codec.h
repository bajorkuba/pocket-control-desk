// Small protocol codecs: Base64, OSC 1.0 message encoding, hex payloads.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace pcd {

std::string base64Encode(const uint8_t* data, size_t len);
inline std::string base64Encode(const std::string& s) { return base64Encode((const uint8_t*)s.data(), s.size()); }
// Returns false on invalid input. Whitespace is ignored.
bool base64Decode(const std::string& in, std::vector<uint8_t>& out);

bool hexDecode(const std::string& in, std::vector<uint8_t>& out);

// ---- OSC 1.0 ---------------------------------------------------------------
struct OscArg {
  char type = 'i';  // 'i' int32, 'f' float32, 's' string, 'T' true, 'F' false, 'N' nil
  int32_t i = 0;
  float f = 0;
  std::string s;
  static OscArg Int(int32_t v) { OscArg a; a.type = 'i'; a.i = v; return a; }
  static OscArg Float(float v) { OscArg a; a.type = 'f'; a.f = v; return a; }
  static OscArg Str(const std::string& v) { OscArg a; a.type = 's'; a.s = v; return a; }
  static OscArg Bool(bool v) { OscArg a; a.type = v ? 'T' : 'F'; return a; }
};

// Encodes an OSC message. Returns an empty vector for an invalid address.
std::vector<uint8_t> oscEncode(const std::string& address, const std::vector<OscArg>& args);
// Parses OSC args from the JSON used in configs: [1, 0.5, "x", true] or
// [{"t":"i","v":1}, {"t":"f","v":0.5}]. Returns false on unsupported values.
bool oscArgsFromJson(const std::string& json, std::vector<OscArg>& out, std::string* error);

}  // namespace pcd
