#include <ArduinoJson.h>

#include <cmath>

#include "pcd/Codec.h"
#include "pcd/Color.h"
#include "pcd/Rules.h"
#include "pcd/Util.h"
#include "pcd_test.h"

using namespace pcd;

TEST(util_url_and_numbers) {
  UrlParts u;
  CHECK(parseUrl("http://homeassistant.local:8123", u));
  CHECK_EQ(u.host, std::string("homeassistant.local"));
  CHECK_EQ((int)u.port, 8123);
  CHECK(parseUrl("https://ha.example.org/path", u));
  CHECK(u.secure);
  CHECK_EQ((int)u.port, 443);
  CHECK(!parseUrl("ftp//nope", u));
  CHECK_EQ(formatNumber(21.456f, 1), std::string("21.5"));
  CHECK_EQ(formatNumber(-0.04f, 1), std::string("0.0"));
  CHECK_EQ(formatNumber(1250.0f, -1), std::string("1250"));
  CHECK_EQ(utf8Truncate("Zażółć", 4), std::string("Za\xC5\xBC"));
  CHECK(isValidEntityId("sensor.air_quality_pm25"));
  CHECK(!isValidEntityId("sensor"));
  CHECK(!isValidEntityId("Sensor.X"));
  CHECK_EQ(urlEncode("a b/c"), std::string("a%20b%2Fc"));
}

TEST(util_backoff_grows_and_caps) {
  Backoff b(1000, 8000);
  uint32_t d1 = b.next(0), d2 = b.next(0), d3 = b.next(0), d4 = b.next(0), d5 = b.next(0);
  CHECK(d1 >= 800 && d1 <= 1200);
  CHECK(d2 > d1);
  CHECK(d3 > d2);
  CHECK(d5 <= 9600);
  CHECK(d4 >= 6400);
  b.reset();
  CHECK(b.next(0) <= 1200);
}

TEST(color_parsing) {
  Rgb c;
  CHECK(parseColor("#3D8BFF", c));
  CHECK_EQ(c.hex(), (uint32_t)0x3D8BFF);
  CHECK(parseColor("#fff", c));
  CHECK_EQ(c.hex(), (uint32_t)0xFFFFFF);
  CHECK(parseColor("rgb(255, 0, 10)", c));
  CHECK_EQ(c.hex(), (uint32_t)0xFF000A);
  CHECK(!parseColor("#12345", c));
  CHECK_EQ(Rgb(0xFFFFFF).rgb565(), (uint16_t)0xFFFF);
  CHECK(readableOn(Rgb(0xFFC940)) == Rgb(0x0A0C10));
  CHECK(readableOn(Rgb(0x161A22)) == Rgb(0xF2F4F8));
}

TEST(rules_thresholds_and_state_rules) {
  std::vector<Threshold> t = {{9, Rgb(0x00FF00), "Good"}, {35.4f, Rgb(0xFFFF00), "Moderate"}, {1e30f, Rgb(0xFF0000), "Bad"}};
  CHECK_EQ(thresholdFor(t, 3)->label, std::string("Good"));
  CHECK_EQ(thresholdFor(t, 9)->label, std::string("Good"));
  CHECK_EQ(thresholdFor(t, 20)->label, std::string("Moderate"));
  CHECK_EQ(thresholdFor(t, 999)->label, std::string("Bad"));
  StateRule a;
  a.state = "paused|idle";
  a.label = "Resume";
  StateRule b;
  b.hasAbove = true;
  b.above = 1000;
  b.label = "High";
  std::vector<StateRule> rules = {a, b};
  CHECK(matchRule(rules, "idle", false, 0) == &rules[0]);
  CHECK(matchRule(rules, "1200", true, 1200) == &rules[1]);
  CHECK(matchRule(rules, "900", true, 900) == nullptr);
}

TEST(rules_active_states_per_domain) {
  CHECK(isActiveState("light.a", "on"));
  CHECK(!isActiveState("light.a", "off"));
  CHECK(isActiveState("cover.a", "open"));
  CHECK(isActiveState("media_player.tv", "playing"));
  CHECK(isActiveState("vacuum.r", "cleaning"));
  CHECK(!isActiveState("vacuum.r", "docked"));
  CHECK(isActiveState("mqtt:x", "ON"));
}

TEST(rules_widget_values_and_templates) {
  Widget w;
  w.entity = "sensor.t";
  w.decimals = 1;
  EntityState st;
  st.known = true;
  st.online = true;
  st.state = "21.456";
  st.attrs = R"({"unit_of_measurement":"°C","friendly_name":"Office"})";
  CHECK_EQ(widgetValueText(w, st), std::string("21.5"));
  CHECK_EQ(widgetUnit(w, st), std::string("°C"));
  CHECK_EQ(expandTemplate("{name}: {value}{unit}", w, &st), std::string("Office: 21.5°C"));
  st.state = "unavailable";
  CHECK_EQ(widgetValueText(w, st), std::string("\xE2\x80\x94"));  // never a fake number
  Widget bw;
  bw.entity = "vacuum.r";
  bw.attribute = "battery_level";
  st.state = "docked";
  st.attrs = R"({"battery_level":87})";
  float v;
  CHECK(widgetNumber(bw, st, v));
  CHECK_NEAR(v, 87, 0.01);
  Widget auto_;
  auto_.entity = "fan.p";
  auto_.attribute = "preset_mode";
  auto_.value = "Auto";
  st.attrs = R"({"preset_mode":"Auto"})";
  st.state = "on";
  CHECK(widgetActive(auto_, st));
}

TEST(rules_visibility_capabilities) {
  StateStore s;
  s.setTracked({"vacuum.r", "select.mop", "fan.p"});
  s.update("vacuum.r", "docked", R"({"supported_features":12316})", "", 0, 1);  // no PAUSE bit? 12316 = 8192+4096+16+8+4
  s.update("fan.p", "on", R"({"preset_modes":["Auto","Sleep"]})", "", 0, 1);
  Widget w;
  VisibilityRule f;
  f.kind = VisibilityRule::Kind::Feature;
  f.entity = "vacuum.r";
  f.bit = 8192;
  w.visibleIf = {f};
  CHECK(evaluateVisibility(w, s) == Visibility::Visible);
  w.visibleIf[0].bit = 32;  // FAN_SPEED not supported
  CHECK(evaluateVisibility(w, s) == Visibility::Hidden);
  w.hideWhenUnsupported = false;
  CHECK(evaluateVisibility(w, s) == Visibility::Disabled);
  VisibilityRule ex;
  ex.kind = VisibilityRule::Kind::Exists;
  ex.entity = "select.mop";
  Widget w2;
  w2.visibleIf = {ex};
  CHECK(evaluateVisibility(w2, s) == Visibility::Visible);  // not synced yet -> keep layout stable
  s.markMissing("select.mop", 2);
  CHECK(evaluateVisibility(w2, s) == Visibility::Hidden);
  VisibilityRule ac;
  ac.kind = VisibilityRule::Kind::AttrContains;
  ac.entity = "fan.p";
  ac.attr = "preset_modes";
  ac.value = "sleep";
  Widget w3;
  w3.visibleIf = {ac};
  CHECK(evaluateVisibility(w3, s) == Visibility::Visible);
  w3.visibleIf[0].value = "Turbo";
  CHECK(evaluateVisibility(w3, s) == Visibility::Hidden);
}

TEST(rules_default_actions) {
  Widget t;
  t.type = WidgetType::Toggle;
  t.entity = "light.office";
  CHECK(defaultActionFor(t).find("light.toggle") != std::string::npos);
  t.entity = "lock.front";
  CHECK(defaultActionFor(t).empty());  // never toggle locks implicitly
  Widget s;
  s.type = WidgetType::Slider;
  s.entity = "light.x";
  CHECK(defaultActionFor(s).find("${value}") != std::string::npos);
  Widget sel;
  sel.type = WidgetType::Select;
  sel.entity = "vacuum.r";
  sel.attribute = "fan_speed";
  CHECK(defaultActionFor(sel).find("vacuum.set_fan_speed") != std::string::npos);
}

TEST(rules_placeholders) {
  PlaceholderContext ctx;
  ctx.hasValue = true;
  ctx.value = 128;
  ctx.group = [](const std::string& g, bool seg, std::string& out) {
    if (g != "rooms") return false;
    out = seg ? "[16,17]" : R"(["kitchen","office"])";
    return true;
  };
  std::string j = R"({"type":"ha","service":"vacuum.clean_area","data":{"cleaning_area_id":"${group:rooms}","b":"${value}","label":"lvl ${value}%"}})";
  std::string err;
  CHECK(expandActionPlaceholders(j, ctx, &err));
  JsonDocument d;
  deserializeJson(d, j);
  CHECK_EQ(d["data"]["cleaning_area_id"][1].as<std::string>(), std::string("office"));
  CHECK_EQ(d["data"]["b"].as<int>(), 128);  // keeps the JSON number type
  CHECK_EQ(d["data"]["label"].as<std::string>(), std::string("lvl 128%"));
  std::string seg = R"({"params":[{"segments":"${group:rooms.segments}"}]})";
  CHECK(expandActionPlaceholders(seg, ctx, &err));
  CHECK(seg.find("[16,17]") != std::string::npos);
  std::string empty = R"({"x":"${group:none}"})";
  CHECK(!expandActionPlaceholders(empty, ctx, &err));
  CHECK(err.find("nothing selected") != std::string::npos);
  // named variables (NFC tag actions): inline and whole-value, nested objects, secrets untouched
  PlaceholderContext nfc;
  nfc.vars = {{"uid", "04A1B2C3D4E5F6"}, {"nfc_type", "NTAG213"}, {"scan_id", "pcd-0a1b2c3d-7"}};
  std::string reg = R"({"type":"http","target":"topout","url":"/api/v1/scans","headers":{"Authorization":"Bearer ${secret:t}"},)"
                    R"("body":{"uid":"${uid}","scan_id":"${scan_id}","note":"tag ${nfc_type}","event_id":null,"other":"${unknown}"}})";
  CHECK(expandActionPlaceholders(reg, nfc, &err));
  JsonDocument rd;
  deserializeJson(rd, reg);
  CHECK_EQ(rd["body"]["uid"].as<std::string>(), std::string("04A1B2C3D4E5F6"));
  CHECK_EQ(rd["body"]["scan_id"].as<std::string>(), std::string("pcd-0a1b2c3d-7"));
  CHECK_EQ(rd["body"]["note"].as<std::string>(), std::string("tag NTAG213"));
  CHECK(rd["body"]["event_id"].isNull());
  CHECK_EQ(rd["body"]["other"].as<std::string>(), std::string("${unknown}"));
  CHECK_EQ(rd["headers"]["Authorization"].as<std::string>(), std::string("Bearer ${secret:t}"));
  // secrets are left for the network worker
  std::string sec = R"({"h":"Bearer ${secret:tok}"})";
  CHECK(expandActionPlaceholders(sec, ctx, &err));
  CHECK(sec.find("${secret:tok}") != std::string::npos);
  CHECK(expandSecrets(sec, [](const std::string& n, std::string& v) { v = "abc"; return n == "tok"; }, nullptr));
  CHECK(sec.find("Bearer abc") != std::string::npos);
  std::string miss = "${secret:nope}";
  std::string missing;
  CHECK(!expandSecrets(miss, [](const std::string&, std::string&) { return false; }, &missing));
  CHECK_EQ(missing, std::string("nope"));
}

TEST(rules_slider_quantisation) {
  Widget w;
  w.min = 0;
  w.max = 255;
  w.step = 5;
  CHECK_NEAR(sliderValue(w, 0.5f), 130, 0.01);
  CHECK_NEAR(sliderValue(w, 1.2f), 255, 0.01);
  CHECK_NEAR(sliderValue(w, -1), 0, 0.01);
  CHECK_NEAR(sliderFraction(w, 51), 0.2, 0.001);
}

TEST(codec_base64_and_hex) {
  std::string s = "Pocket Control Deck";
  std::vector<uint8_t> out;
  CHECK(base64Decode(base64Encode(s), out));
  CHECK_EQ(std::string(out.begin(), out.end()), s);
  CHECK_EQ(base64Encode("f"), std::string("Zg=="));
  CHECK_EQ(base64Encode("fo"), std::string("Zm8="));
  CHECK(!base64Decode("Zm8=x", out));
  CHECK(hexDecode("DE ad 01", out));
  CHECK_EQ(out.size(), (size_t)3);
  CHECK_EQ((int)out[1], 0xAD);
  CHECK(!hexDecode("ABC", out));
}

TEST(codec_osc_encoding) {
  // "/test" ,i 1 -> 8 + 4 + 4 bytes, big endian int
  auto pkt = oscEncode("/test", {OscArg::Int(1)});
  const uint8_t expect[] = {'/', 't', 'e', 's', 't', 0, 0, 0, ',', 'i', 0, 0, 0, 0, 0, 1};
  CHECK_EQ(pkt.size(), sizeof(expect));
  CHECK(std::equal(pkt.begin(), pkt.end(), expect));
  auto f = oscEncode("/f", {OscArg::Float(0.5f), OscArg::Str("ab"), OscArg::Bool(true)});
  // "/f\0\0" ",fsT\0\0\0\0" float(4) "ab\0\0"
  CHECK_EQ(f.size(), (size_t)(4 + 8 + 4 + 4));
  CHECK_EQ((int)f[12], 0x3F);  // ",fsT" pads to 8 bytes; 0.5f = 0x3F000000
  CHECK(oscEncode("bad", {}).empty());
  std::vector<OscArg> args;
  CHECK(oscArgsFromJson(R"([1, 0.25, "x", false, {"t":"f","v":2}])", args, nullptr));
  CHECK_EQ(args.size(), (size_t)5);
  CHECK(args[0].type == 'i' && args[1].type == 'f' && args[2].type == 's' && args[3].type == 'F' && args[4].type == 'f');
  CHECK(!oscArgsFromJson(R"([{"t":"q","v":1}])", args, nullptr));
}
