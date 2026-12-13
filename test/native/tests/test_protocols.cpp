#include <ArduinoJson.h>

#include <cmath>

#include "pcd/HaProtocol.h"
#include "pcd/Satellite.h"
#include "pcd_test.h"

using namespace pcd;

// ---- Companion Satellite: official conformance corpus ----------------------
TEST(satellite_corpus_parse) {
  std::string corpus = pcdtest::readFile("test/native/satellite-protocol-corpus.json");
  JsonDocument d;
  CHECK(!deserializeJson(d, corpus));
  int n = 0;
  for (JsonObjectConst c : d["parse"].as<JsonArrayConst>()) {
    sat::Params p = sat::parseParams(c["line"] | "");
    JsonObjectConst exp = c["expected"];
    size_t expected = 0;
    for (JsonPairConst kv : exp) {
      ++expected;
      const sat::Param* got = p.find(kv.key().c_str());
      if (!got) {
        pcdtest::fail(__FILE__, __LINE__, std::string("missing key in case: ") + (c["name"] | ""));
        continue;
      }
      if (kv.value().is<bool>()) CHECK(got->flag);
      else CHECK_EQ(got->value, std::string(kv.value().as<const char*>()));
    }
    CHECK_EQ(p.items.size(), expected);
    ++n;
  }
  CHECK(n >= 10);
}

TEST(satellite_corpus_format) {
  JsonDocument d;
  deserializeJson(d, pcdtest::readFile("test/native/satellite-protocol-corpus.json"));
  for (JsonObjectConst c : d["format"].as<JsonArrayConst>()) {
    std::vector<sat::Arg> args;
    for (JsonPairConst kv : c["args"].as<JsonObjectConst>()) {
      if (kv.value().is<bool>()) args.push_back(sat::Arg::B(kv.key().c_str(), kv.value().as<bool>()));
      else if (kv.value().is<double>() || kv.value().is<long>()) args.push_back(sat::Arg::N(kv.key().c_str(), kv.value().as<double>()));
      else args.push_back(sat::Arg::S(kv.key().c_str(), kv.value().as<const char*>()));
    }
    std::string out;
    const char* status = c["status"].isNull() ? nullptr : c["status"].as<const char*>();
    std::string dev = c["deviceId"].isNull() ? "" : c["deviceId"].as<const char*>();
    CHECK(sat::format(c["message"] | "", status, dev, args, out));
    CHECK_EQ(out, std::string(c["expected"] | ""));
  }
  for (JsonObjectConst c : d["formatErrors"].as<JsonArrayConst>()) {
    std::vector<sat::Arg> args;
    for (JsonPairConst kv : c["args"].as<JsonObjectConst>()) {
      if (kv.value().is<const char*>()) args.push_back(sat::Arg::S(kv.key().c_str(), kv.value().as<const char*>()));
      else if (kv.value().is<double>() || kv.value().is<long>()) args.push_back(sat::Arg::N(kv.key().c_str(), kv.value().as<double>()));
      else args.push_back(sat::Arg::S(kv.key().c_str(), "x"));
    }
    std::string dev = c["deviceId"].isNull() ? "" : c["deviceId"].as<const char*>();
    std::string out;
    bool ok = sat::format("TEST", nullptr, dev, args, out);
    // Cases we can represent (e.g. NaN numbers) must fail; others are key/newline errors.
    if (ok) std::printf("    note: format accepted corpus error case '%s'\n", c["name"] | "");
    CHECK(!ok);
  }
  for (JsonVariantConst v : d["roundTrip"].as<JsonArrayConst>()) {
    std::string val = v.as<const char*>();
    std::string line;
    CHECK(sat::format("X", nullptr, "", {sat::Arg::S("V", val)}, line));
    std::string cmd, body;
    sat::splitCommand(line.substr(0, line.size() - 1), cmd, body);
    sat::Params p = sat::parseParams(body);
    CHECK_EQ(p.str("V"), val);
  }
}

TEST(satellite_key_state_and_buffer) {
  CHECK_EQ(sat::parseKeyIndex("5", 4, 2), 5);
  CHECK_EQ(sat::parseKeyIndex("1/2", 4, 2), 6);
  CHECK_EQ(sat::parseKeyIndex("2/0", 4, 2), -1);
  CHECK_EQ(sat::parseKeyIndex("8", 4, 2), -1);
  sat::Params p = sat::parseParams(R"(DEVICEID="PCD-1" KEY=3 COLOR=#ff0000 TEXTCOLOR=rgb(0,0,0) TEXT=TElWRQ== PRESSED=true TYPE=BUTTON)");
  sat::KeyState ks;
  CHECK(sat::parseKeyState(p, 4, 2, ks));
  CHECK_EQ(ks.key, 3);
  CHECK_EQ(ks.color, (uint32_t)0xFF0000);
  CHECK_EQ(ks.text, std::string("LIVE"));
  CHECK(ks.pressed);
  sat::LineBuffer lb(16);
  std::vector<std::string> lines;
  CHECK(lb.push("PING a\r\nKEY", 11, lines));
  CHECK_EQ(lines.size(), (size_t)1);
  CHECK_EQ(lines[0], std::string("PING a"));
  CHECK(!lb.push("0123456789ABCDEFGHIJ", 20, lines));  // no newline beyond the cap
  CHECK(sat::apiAtLeast("1.12.0", 1, 7));
  CHECK(!sat::apiAtLeast("1.5.1", 1, 6));
}

// ---- Home Assistant messages (docs/api/websocket.md examples) ---------------
TEST(ha_parse_auth_and_results) {
  ha::Incoming in;
  std::string req = R"({"type":"auth_required","ha_version":"2021.5.3"})";
  CHECK(ha::parseIncoming(req.data(), req.size(), in));
  CHECK(in.type == ha::MsgType::AuthRequired);
  std::string ok = R"({"type":"auth_ok","ha_version":"2021.5.3"})";
  CHECK(ha::parseIncoming(ok.data(), ok.size(), in));
  CHECK(in.type == ha::MsgType::AuthOk);
  CHECK_EQ(in.haVersion, std::string("2021.5.3"));
  std::string bad = R"({"type":"auth_invalid","message":"Invalid password"})";
  CHECK(ha::parseIncoming(bad.data(), bad.size(), in));
  CHECK(in.type == ha::MsgType::AuthInvalid);
  std::string err = R"({"id":24,"type":"result","success":false,"error":{"code":"service_validation_error","message":"Option 'custom' is not a supported mode."}})";
  CHECK(ha::parseIncoming(err.data(), err.size(), in));
  CHECK(in.type == ha::MsgType::Result && !in.success && in.id == 24);
  CHECK_EQ(in.errorCode, std::string("service_validation_error"));
  std::string pong = R"({"id":19,"type":"pong"})";
  CHECK(ha::parseIncoming(pong.data(), pong.size(), in));
  CHECK(in.type == ha::MsgType::Pong && in.id == 19);
}

TEST(ha_parse_trigger_event) {
  std::string ev = R"({"id":2,"type":"event","event":{"variables":{"trigger":{"id":"0","idx":"0","platform":"state",
    "entity_id":"binary_sensor.motion_occupancy",
    "from_state":{"entity_id":"binary_sensor.motion_occupancy","state":"off","attributes":{"device_class":"motion"},"last_changed":"2022-01-09T10:30:37.585143+00:00","last_updated":"2022-01-09T10:33:04.388104+00:00"},
    "to_state":{"entity_id":"binary_sensor.motion_occupancy","state":"on","attributes":{"device_class":"motion","friendly_name":"motion occupancy"},"last_changed":"2022-01-09T10:33:04.391956+00:00","last_updated":"2022-01-09T10:33:04.391956+00:00"},
    "for":null,"attribute":null,"description":"state of binary_sensor.motion_occupancy"}},"context":{"id":"x"}}})";
  ha::Incoming in;
  CHECK(ha::parseIncoming(ev.data(), ev.size(), in));
  CHECK(in.type == ha::MsgType::Event && in.hasState);
  CHECK_EQ(in.state.entityId, std::string("binary_sensor.motion_occupancy"));
  CHECK_EQ(in.state.state, std::string("on"));
  CHECK(in.state.attrs.find("friendly_name") != std::string::npos);
  CHECK_EQ(in.state.lastUpdated, std::string("2022-01-09T10:33:04.391956+00:00"));
}

TEST(ha_build_messages) {
  std::string out, err;
  CHECK(ha::callServiceMessage(7, R"({"type":"ha","service":"light.turn_on","target":{"entity_id":"light.kitchen"},"data":{"brightness":101}})", out, &err));
  JsonDocument d;
  deserializeJson(d, out);
  CHECK_EQ(d["type"].as<std::string>(), std::string("call_service"));
  CHECK_EQ(d["domain"].as<std::string>(), std::string("light"));
  CHECK_EQ(d["service"].as<std::string>(), std::string("turn_on"));
  CHECK_EQ(d["service_data"]["brightness"].as<int>(), 101);
  CHECK_EQ(d["target"]["entity_id"].as<std::string>(), std::string("light.kitchen"));
  CHECK(ha::callServiceMessage(8, R"({"type":"ha_script","script":"script.clean","variables":{"rooms":["kitchen"]}})", out, &err));
  deserializeJson(d, out);
  CHECK_EQ(d["service"].as<std::string>(), std::string("turn_on"));
  CHECK_EQ(d["service_data"]["variables"]["rooms"][0].as<std::string>(), std::string("kitchen"));
  CHECK(!ha::callServiceMessage(9, R"({"type":"osc"})", out, &err));
  std::string sub = ha::subscribeTriggerMessage(3, {"light.a", "sensor.b"});
  deserializeJson(d, sub);
  CHECK_EQ(d["type"].as<std::string>(), std::string("subscribe_trigger"));
  CHECK_EQ(d["trigger"]["platform"].as<std::string>(), std::string("state"));
  CHECK_EQ(d["trigger"]["entity_id"].size(), (size_t)2);
  CHECK_EQ(ha::authMessage("abc"), std::string(R"({"type":"auth","access_token":"abc"})"));
}

TEST(ha_time_and_paths) {
  CHECK_EQ(ha::parseIsoTime("1970-01-01T00:00:00+00:00"), (int64_t)0);
  CHECK_EQ(ha::parseIsoTime("2022-01-09T10:33:04.391956+00:00"), (int64_t)1641724384391);
  CHECK_EQ(ha::parseIsoTime("2022-01-09T11:33:04+01:00"), (int64_t)1641724384000);
  CHECK_EQ(ha::parseIsoTime("garbage"), (int64_t)0);
  CHECK_EQ(ha::formatIsoUtc(1641724384), std::string("2022-01-09T10:33:04+00:00"));
  std::string p = ha::historyPath("sensor.pm25", 1641720784, 1641724384);
  CHECK(p.find("/api/history/period/2022-01-09T09%3A33%3A04%2B00%3A00") == 0);
  CHECK(p.find("filter_entity_id=sensor.pm25") != std::string::npos);
  CHECK(p.find("minimal_response") != std::string::npos);
  CHECK(p.find("no_attributes") != std::string::npos);
  std::string host, path;
  uint16_t port;
  bool secure;
  CHECK(ha::websocketUrl("https://ha.local:8443", host, port, secure, path));
  CHECK(secure && port == 8443 && path == "/api/websocket");
}

TEST(json_array_scanner_streams_elements) {
  std::string body = R"( [[ {"state":"1.5","last_changed":"a]b"}, {"state":"2"} ,{"x":[1,{"y":"}"}]} ], [ "s", 3 ] ] )";
  StringSource src(body);
  JsonArrayScanner s(src, 1024);
  CHECK(s.enter());
  CHECK(s.enter());
  std::string el;
  CHECK(s.next(el));
  CHECK_EQ(el, std::string(R"({"state":"1.5","last_changed":"a]b"})"));
  CHECK(s.next(el));
  CHECK(s.next(el));
  CHECK(el.find("\"y\":\"}\"") != std::string::npos);
  CHECK(!s.next(el));  // end of the inner array
  CHECK(s.next(el));   // next element of the outer array is itself an array
  CHECK_EQ(el, std::string(R"([ "s", 3 ])"));
  std::string big = "[{\"a\":\"" + std::string(100, 'x') + "\"},{\"b\":1}]";
  StringSource src2(big);
  JsonArrayScanner s2(src2, 32);
  CHECK(s2.enter());
  CHECK(s2.next(el));  // oversized element skipped
  CHECK_EQ(el, std::string("{\"b\":1}"));
  CHECK_EQ(s2.skipped(), (size_t)1);
}

TEST(history_buffer_buckets) {
  HistoryBuffer h(3600, 60);
  int64_t now = 1700000059;  // last second of a 60 s bucket
  h.add(now - 5, 10);        // both samples fall into the current bucket
  h.add(now - 2, 20);
  h.add(now - 1800, 5);
  h.add(now - 7200, 99);  // outside the window
  auto s = h.series(now);
  CHECK_EQ(s.size(), (size_t)60);
  CHECK_NEAR(s.back(), 15, 0.01);
  int valid = 0;
  for (float v : s)
    if (!std::isnan(v)) ++valid;
  CHECK_EQ(valid, 2);
  float mn, mx;
  CHECK(h.minMax(now, mn, mx));
  CHECK_NEAR(mn, 5, 0.01);
  CHECK_NEAR(mx, 15, 0.01);
}
