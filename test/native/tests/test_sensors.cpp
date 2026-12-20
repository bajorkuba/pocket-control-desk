#include <ArduinoJson.h>

#include "pcd/ConfigParser.h"
#include "pcd/HaProtocol.h"
#include "pcd/Sensors.h"
#include "pcd_test.h"

using namespace pcd;

namespace {
const char* kBase = R"({"schema":1,"backends":{"osc":[{"id":"resolume","host":"192.168.1.20","port":7000}]},
  "profiles":[{"id":"p","pages":[{"id":"a","widgets":[]}]}],
  "sensors":%s})";

bool parseWith(const std::string& sensors, Config& c, Report& r) {
  char buf[4096];
  snprintf(buf, sizeof(buf), kBase, sensors.c_str());
  return parseConfigJson(buf, strlen(buf), c, r);
}
}  // namespace

TEST(nfc_uid_normalisation) {
  CHECK_EQ(normalizeUid("04:a2:b3:c4:d5:e6:80"), std::string("04A2B3C4D5E680"));
  CHECK_EQ(normalizeUid("DE AD BE EF"), std::string("DEADBEEF"));
  CHECK_EQ(normalizeUid("DEADBE"), std::string(""));      // 3 bytes: not an ISO 14443 UID length
  CHECK_EQ(normalizeUid("DEADBEEG"), std::string(""));    // not hex
  CHECK_EQ(normalizeUid("0102030405"), std::string(""));  // 5 bytes
}

TEST(hand_filter_range_smoothing_and_timeout) {
  TofConfig t;
  t.minCm = 0;
  t.maxCm = 120;
  t.smoothing = 0;  // raw median only
  t.timeoutMs = 300;
  HandFilter f;
  f.configure(t);
  CHECK(!f.state().present);
  f.update(true, 60, 0);
  CHECK(f.state().present);
  CHECK_NEAR(f.state().value, 0.5f, 0.001f);
  f.update(true, 62, 30);
  f.update(true, 300, 60);  // ceiling: out of range, ignored
  CHECK_NEAR(f.state().cm, 62.0f, 0.001f);
  f.update(true, 64, 90);
  f.update(true, 5, 120);   // single spike is removed by the median of (62, 64, 5)
  CHECK_NEAR(f.state().cm, 62.0f, 0.001f);
  f.update(true, 125, 150);  // just above the top: clamped to 1, still present
  f.update(true, 126, 180);
  CHECK(f.state().present);
  CHECK_NEAR(f.state().value, 1.0f, 0.001f);
  f.update(false, 0, 300);   // sensor error: holds
  CHECK(f.state().present);
  f.update(false, 0, 500);   // > timeout since the last good reading
  CHECK(!f.state().present);
  // Smoothing: moves part of the way towards a new value.
  t.smoothing = 0.5f;
  f.configure(t);
  f.update(true, 0, 1000);
  f.update(true, 0, 1030);
  f.update(true, 100, 1060);  // median of (0, 0, 100) = 0
  CHECK_NEAR(f.state().cm, 0.0f, 0.001f);
  f.update(true, 100, 1090);  // median 100 -> ema 0 + 0.5 * 100
  CHECK_NEAR(f.state().cm, 50.0f, 0.001f);
  t.invert = true;
  f.configure(t);
  f.update(true, 30, 2000);
  CHECK_NEAR(f.state().value, 0.75f, 0.001f);
}

TEST(hand_output_mapping) {
  HandOutput o;
  o.min = 0.2f;
  o.max = 0.6f;
  HandState s;
  s.present = true;
  s.value = 0.5f;
  float v = -1;
  CHECK(handOutputValue(o, s, v));
  CHECK_NEAR(v, 0.4f, 0.0001f);
  s.present = false;
  CHECK(handOutputValue(o, s, v));
  CHECK_NEAR(v, 0.2f, 0.0001f);  // zero -> min
  o.whenAbsent = HandOutput::Absent::Max;
  CHECK(handOutputValue(o, s, v));
  CHECK_NEAR(v, 0.6f, 0.0001f);
  o.whenAbsent = HandOutput::Absent::Hold;
  CHECK(!handOutputValue(o, s, v));
}

TEST(tag_debouncer_one_trigger_per_presentation) {
  TagDebouncer d;
  d.setRepeatMs(1000);
  CHECK(d.poll("AABBCCDD", 0));
  bool again = false;
  for (uint32_t t = 250; t <= 5000; t += 250) again |= d.poll("AABBCCDD", t);  // stays on the reader
  CHECK(!again);
  CHECK(!d.poll("", 5200));         // lifted
  CHECK(!d.poll("AABBCCDD", 5500)); // put back quickly: silent
  CHECK(!d.poll("", 5700));
  CHECK(!d.poll("", 6800));         // away > repeat
  CHECK(d.poll("AABBCCDD", 6900));
  CHECK(d.poll("11223344", 7000));  // another tag fires at once
}

TEST(sensors_config_parse_and_validation) {
  Config c;
  Report r;
  bool ok = parseWith(R"({"tof":{"enabled":true,"min_cm":5,"max_cm":120,"rate_hz":30,
      "outputs":[{"osc":"resolume","address":"/composition/dashboard/link1","when_absent":"hold"}]},
    "nfc":{"enabled":true,"tags":[{"uid":"04:a2:b3:c4:d5:e6:80","label":"VIP",
      "action":{"type":"osc","target":"resolume","address":"/composition/layers/1/clips/2/connect","args":[1]}}],
      "unknown_action":{"type":"ha_event","event":"pcd_unknown_tag","data":{"note":"x"}}}})", c, r);
  CHECK(ok);
  CHECK(c.sensors.tof.enabled);
  CHECK_EQ(c.sensors.tof.outputs.size(), (size_t)1);
  CHECK(c.sensors.tof.outputs[0].whenAbsent == HandOutput::Absent::Hold);
  CHECK(c.sensors.nfc.find("04A2B3C4D5E680") != nullptr);
  CHECK(c.sensors.nfc.find("04A2B3C4D5E680")->actionType == ActionType::Osc);
  CHECK(c.sensors.nfc.unknownActionType == ActionType::HaEvent);

  Report r2;
  CHECK(!parseWith(R"({"tof":{"min_cm":50,"max_cm":52,"outputs":[{"osc":"nope","address":"x"}]},
    "nfc":{"tags":[{"uid":"12"},{"uid":"AABBCCDD"},{"uid":"aa:bb:cc:dd"}]}})", c, r2));
  std::string s = r2.summary(10);
  CHECK(s.find("max_cm") != std::string::npos);
  CHECK(s.find("unknown OSC target") != std::string::npos);
  CHECK(s.find("must start with /") != std::string::npos);
  CHECK(s.find("UID in hex") != std::string::npos);
  CHECK(s.find("duplicate tag") != std::string::npos);
}

TEST(ha_event_action_builds_fire_event) {
  std::string out, err;
  CHECK(ha::callServiceMessage(7, R"({"type":"ha_event","event":"tag_scanned","data":{"tag_id":"04A2B3C4"}})", out, &err));
  JsonDocument d;
  deserializeJson(d, out);
  CHECK_EQ(std::string(d["type"] | ""), std::string("fire_event"));
  CHECK_EQ(std::string(d["event_type"] | ""), std::string("tag_scanned"));
  CHECK_EQ(std::string(d["event_data"]["tag_id"] | ""), std::string("04A2B3C4"));
  CHECK_EQ((int)(d["id"] | 0), 7);
  CHECK(d["domain"].isNull());
}
