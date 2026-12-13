#include <ArduinoJson.h>

#include "pcd/ConfigParser.h"
#include "pcd/Demo.h"
#include "pcd/Navigator.h"
#include "pcd/Power.h"
#include "pcd_test.h"

using namespace pcd;

TEST(battery_curve_and_validity) {
  CHECK_EQ(BatteryEstimator::percentFromMv(4200), 100);
  CHECK_EQ(BatteryEstimator::percentFromMv(3300), 0);
  int mid = BatteryEstimator::percentFromMv(3790);
  CHECK(mid >= 48 && mid <= 52);
  BatteryEstimator b;
  CHECK_EQ(b.addSample(0, false, true, 0), -1);  // no battery reading -> unknown, not invented
  CHECK(!b.valid());
  b.addSample(3900, false, false, 1000);
  int p1 = b.percent();
  for (int i = 0; i < 5; ++i) b.addSample(3600, false, false, 2000 + i * 1000);  // one load dip is smoothed
  CHECK(b.percent() >= p1 - 20);
  CHECK(b.runtimeMinutes(100, 500) > 0);
  CHECK_EQ(b.runtimeMinutes(0, 500), -1);
}

TEST(power_policy_home_mode) {
  Settings s;
  s.home.dimAfterS = 10;
  s.home.offAfterS = 20;
  s.home.sleepAfterMin = 1;
  s.home.liftToWake = true;
  s.brightness = 80;
  s.dimBrightness = 10;
  PowerPolicy p;
  p.configure(s);
  p.activity(0);
  CHECK(p.evaluate(5000, 80, false, false).screen == ScreenState::On);
  PowerDecision d = p.evaluate(12000, 80, false, false);
  CHECK(d.screen == ScreenState::Dimmed);
  CHECK_EQ((int)d.brightness, 10);
  CHECK(p.shouldSwallowTouch());  // first touch only wakes
  d = p.evaluate(25000, 80, false, false);
  CHECK(d.screen == ScreenState::Off);
  CHECK(d.pollImu);
  CHECK(!d.deepSleep);
  CHECK(p.evaluate(61000, 80, false, false).deepSleep);
  CHECK(!p.evaluate(61000, 80, true, true).deepSleep);  // never on USB power
  p.activity(62000);
  CHECK(p.evaluate(62001, 80, false, false).screen == ScreenState::On);
  CHECK(!p.shouldSwallowTouch());
}

TEST(power_policy_event_mode_and_battery) {
  Settings s;
  s.powerMode = PowerMode::Event;
  s.event.dimAfterS = 100;
  s.event.offAfterS = 0;
  s.event.sleepAfterMin = 5;
  s.event.wifiPowerSave = false;
  s.lowBatteryPct = 15;
  s.criticalBatteryPct = 5;
  PowerPolicy p;
  p.configure(s);
  p.activity(0);
  PowerDecision d = p.evaluate(3600000, 50, false, false);
  CHECK(d.screen != ScreenState::Off);  // event mode: screen never switches off
  CHECK(!d.deepSleep);                  // and no deep sleep
  CHECK(!d.wifiPowerSave);
  CHECK(p.evaluate(10, 12, false, false).lowBattery);
  CHECK(p.evaluate(10, 4, false, false).criticalBattery);
  CHECK(p.evaluate(10, 4, false, false).deepSleep);  // protect the cell even in event mode
  CHECK(!p.evaluate(10, 4, true, true).criticalBattery);
}

TEST(navigator_pages_and_profiles) {
  Config c;
  Report r;
  std::string json = pcdtest::readFile("examples/configs/default.json");
  CHECK(parseConfigJson(json.data(), json.size(), c, r));
  c.profiles[0].pages[1].hidden = true;  // hide "purifier"
  Navigator n;
  n.setConfig(&c);
  CHECK_EQ(n.key(), std::string("home/air"));
  CHECK(n.next());
  CHECK_EQ(n.page()->id, std::string("vacuum"));  // hidden page skipped
  CHECK(n.prev());
  CHECK(n.prev());  // wraps to the last visible page
  CHECK_EQ(n.page()->id, std::string("settings"));
  CHECK(n.goProfile("event"));
  CHECK_EQ(n.key(), std::string("event/show"));
  CHECK(n.goSettings());
  CHECK_EQ(n.page()->id, std::string("settings"));
  CHECK(n.favourite());
  CHECK_EQ(n.key(), std::string("home/lights"));
  CHECK(n.back());
  n.restore("event", "resolume");
  CHECK_EQ(n.key(), std::string("event/resolume"));
  n.restore("nope", "x");  // unknown -> unchanged
  CHECK_EQ(n.key(), std::string("event/resolume"));
  CHECK(n.goProfile("custom"));
  CHECK(n.goSettings());  // CUSTOM has no settings page -> built-in one
  CHECK(n.builtinSettings());
  CHECK(n.next());
  CHECK(!n.builtinSettings());
}

TEST(demo_simulates_entities_and_actions) {
  DemoModel m(42);
  std::vector<DemoModel::Update> ups;
  m.setFailures(false);
  m.setEntities({"light.office", "sensor.air_quality_pm25", "vacuum.roborock_s8", "fan.air_purifier", "local:battery"},
                0, ups);
  CHECK_EQ(ups.size(), (size_t)4);  // local:* entities belong to the device
  bool pm = false;
  for (auto& u : ups)
    if (u.id == "sensor.air_quality_pm25") pm = u.attrs.find("pm25") != std::string::npos;
  CHECK(pm);
  std::string msg;
  uint32_t lat = 0;
  ResultKind k = m.handle(R"({"type":"ha","service":"vacuum.start","target":{"entity_id":"vacuum.roborock_s8"}})",
                          ActionPhase::Trigger, 1000, msg, lat);
  CHECK(k == ResultKind::Acked);
  ups.clear();
  m.tick(3000, ups);
  bool cleaning = false;
  for (auto& u : ups)
    if (u.id == "vacuum.roborock_s8" && u.state == "cleaning") cleaning = true;
  CHECK(cleaning);  // state change arrives after the acknowledgement
  k = m.handle(R"({"type":"osc","target":"x","address":"/a"})", ActionPhase::Trigger, 1000, msg, lat);
  CHECK(k == ResultKind::Sent);
  k = m.handle(R"({"type":"ha","service":"light.toggle","target":{"entity_id":"light.unknown"}})", ActionPhase::Trigger,
               1000, msg, lat);
  CHECK(k == ResultKind::Acked);  // ack without any state change -> UI shows "unconfirmed"
  CHECK(msg.find("no simulated entity") != std::string::npos);
}

TEST(demo_fault_schedule_and_keys) {
  DemoModel m(1);
  std::vector<DemoModel::Update> ups;
  m.setEntities({}, 0, ups);
  CHECK(m.fault(10000) == DemoModel::Fault::None);
  CHECK(m.fault(155000) == DemoModel::Fault::BackendDown);
  CHECK(m.fault(203000) == DemoModel::Fault::WifiDown);
  m.setFailures(false);
  CHECK(m.fault(155000) == DemoModel::Fault::None);
  m.configureSatKeys(8);
  CHECK_EQ(m.satKeys().size(), (size_t)8);
  CHECK(m.satPress(1, true));
  CHECK_EQ(m.satKeys()[1].color, (uint32_t)0xC81E1E);  // CAM 2 now on program
  CHECK(m.satKeys()[0].color != 0xC81E1E);
}
