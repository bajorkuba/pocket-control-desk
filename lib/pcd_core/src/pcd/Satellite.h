// Bitfocus Companion Satellite API - line protocol codec (API 1.x).
//
// Verified against Companion's own implementation (companion/lib/Service/
// Satellite/SatelliteApi.ts, satellite-protocol/lib/codec.ts) and its
// conformance corpus (test/native/satellite-protocol-corpus.json):
//  * TCP port 16622, one message per line terminated by "\n" ("\r\n" tolerated)
//  * "COMMAND KEY=VALUE KEY="quoted value" FLAG"
//  * values may be quoted; backslash escapes the next character
//  * a parameter without '=' is a flag (true)
//  * Companion closes idle sockets after 5 s, so clients PING every ~2 s
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace pcd {
namespace sat {

constexpr uint16_t kDefaultPort = 16622;
constexpr uint32_t kPingIntervalMs = 2000;
constexpr uint32_t kIdleTimeoutMs = 5000;

struct Param {
  std::string key, value;
  bool flag = false;  // parameter given without a value
};

class Params {
 public:
  std::vector<Param> items;
  const Param* find(const std::string& key) const;
  bool has(const std::string& key) const { return find(key) != nullptr; }
  std::string str(const std::string& key, const std::string& def = "") const;
  long num(const std::string& key, long def = 0) const;
  // Satellite truthiness (Companion isTruthy/isFalsey semantics).
  bool truthy(const std::string& key, bool def = false) const;
};

Params parseParams(const std::string& body);
void splitCommand(const std::string& line, std::string& command, std::string& body);
bool isFalsey(const Param* p);
bool isTruthy(const Param* p);

struct Arg {
  enum class Kind : uint8_t { Str, Num, Bool } kind = Kind::Str;
  std::string key, s;
  double n = 0;
  bool b = false;
  static Arg S(const std::string& k, const std::string& v) { Arg a; a.key = k; a.s = v; return a; }
  static Arg N(const std::string& k, double v) { Arg a; a.key = k; a.kind = Kind::Num; a.n = v; return a; }
  static Arg B(const std::string& k, bool v) { Arg a; a.key = k; a.kind = Kind::Bool; a.b = v; return a; }
};
// Formats a message exactly like Companion's formatSatelliteMessage (trailing " \n").
// Returns false if a value contains a newline or a key is invalid.
bool format(const std::string& message, const char* status, const std::string& deviceId, const std::vector<Arg>& args,
            std::string& out);

// Splits incoming bytes into lines with a hard cap on line length.
class LineBuffer {
 public:
  explicit LineBuffer(size_t maxLine) : max_(maxLine) {}
  // Appends data; complete lines are moved into `lines`. Returns false on overflow.
  bool push(const char* data, size_t len, std::vector<std::string>& lines);
  void clear() { buf_.clear(); }
  size_t pending() const { return buf_.size(); }

 private:
  size_t max_;
  std::string buf_;
};

// Parsed KEY-STATE message.
struct KeyState {
  int key = -1;                 // index (row * columns + column)
  bool hasBitmap = false, hasColor = false, hasTextColor = false, hasText = false;
  std::string bitmap;           // base64 RGB or "data:image/png;base64,..."
  uint32_t color = 0, textColor = 0xFFFFFF;
  std::string text;             // decoded UTF-8
  std::string fontSize;         // "auto" or number
  bool pressed = false;
  std::string type;             // BUTTON / PAGEUP / PAGEDOWN / PAGENUM
};
// KEY may be an index or "row/column" (API >= 1.6).
bool parseKeyState(const Params& p, uint8_t columns, uint8_t rows, KeyState& out);
int parseKeyIndex(const std::string& key, uint8_t columns, uint8_t rows);
// Colours arrive as "#rrggbb" or "rgb(r,g,b)".
bool parseSatColor(const std::string& s, uint32_t& rgb);

// Semantic version compare helper ("1.7.0" >= "1.6.0").
bool apiAtLeast(const std::string& version, int major, int minor);

}  // namespace sat
}  // namespace pcd
