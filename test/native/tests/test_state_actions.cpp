#include <thread>

#include "pcd/ActionQueue.h"
#include "pcd/ActionTracker.h"
#include "pcd/StateStore.h"
#include "pcd_test.h"

using namespace pcd;

TEST(store_tracks_only_configured_entities) {
  StateStore s;
  s.setTracked({"light.a", "sensor.b"});
  s.setSourceOnline(Source::HomeAssistant, true);
  CHECK(s.update("light.a", "on", "{}", "2024-01-01T00:00:01+00:00", 0, 1));
  CHECK(!s.update("light.zzz", "on", "{}", "", 0, 1));
  EntityState e;
  CHECK(s.get("light.a", e));
  CHECK(e.known && e.online);
  CHECK(!s.get("light.zzz", e));
  CHECK_EQ(s.size(), (size_t)2);
}

TEST(store_ignores_out_of_order_updates) {
  StateStore s;
  s.setTracked({"light.a"});
  s.update("light.a", "on", "{}", "2024-01-01T00:00:05+00:00", 0, 1);
  CHECK(!s.update("light.a", "off", "{}", "2024-01-01T00:00:03+00:00", 0, 2));
  EntityState e;
  s.get("light.a", e);
  CHECK_EQ(e.state, std::string("on"));
}

TEST(store_offline_keeps_value_but_marks_it) {
  StateStore s;
  s.setTracked({"sensor.t"});
  s.setSourceOnline(Source::HomeAssistant, true);
  s.update("sensor.t", "21.5", "{}", "", 0, 1);
  uint32_t rev = s.entityRev("sensor.t");
  s.setSourceOnline(Source::HomeAssistant, false);
  EntityState e;
  s.get("sensor.t", e);
  CHECK_EQ(e.state, std::string("21.5"));  // last value kept ...
  CHECK(!e.online);                         // ... but flagged as not live
  CHECK(s.entityRev("sensor.t") != rev);    // UI redraws
}

TEST(store_unavailable_and_missing) {
  StateStore s;
  s.setTracked({"fan.p"});
  EntityState e;
  s.get("fan.p", e);
  CHECK(e.unavailable());  // never reported -> unavailable, not a fake value
  s.markMissing("fan.p", 5);
  CHECK(s.missing("fan.p"));
  s.update("fan.p", "unavailable", "{}", "", 0, 6);
  CHECK(!s.missing("fan.p"));
  s.get("fan.p", e);
  CHECK(e.unavailable());
}

TEST(store_trim_attributes) {
  std::string big = R"({"friendly_name":"X","entity_picture":"/api/very/long","brightness":200,"effect_list":[)";
  for (int i = 0; i < 40; ++i) big += std::string(i ? "," : "") + "\"e" + std::to_string(i) + "\"";
  big += "]}";
  std::string t = trimAttributes(big);
  CHECK(t.find("entity_picture") == std::string::npos);
  CHECK(t.find("effect_list") == std::string::npos);
  CHECK(t.find("brightness") != std::string::npos);
  CHECK_EQ(trimAttributes("not json"), std::string("{}"));
}

TEST(queue_capacity_ttl_and_dedupe) {
  ActionQueue q(2);
  ActionRequest a;
  a.widgetKey = "p/a/w1";
  a.ttlMs = 1000;
  CHECK(q.push(a, 100, 300) == ActionQueue::Push::Ok);
  CHECK(q.push(a, 150, 300) == ActionQueue::Push::Duplicate);  // bounce within 300 ms
  ActionRequest b = a;
  b.phase = ActionPhase::Up;  // the release of a press is not a duplicate
  CHECK(q.push(b, 160, 300) == ActionQueue::Push::Ok);
  ActionRequest c;
  c.widgetKey = "p/a/w2";
  CHECK(q.push(c, 170, 300) == ActionQueue::Push::Full);
  ActionRequest out;
  std::vector<ActionRequest> expired;
  CHECK(!q.pop(out, 5000, 0, &expired));  // both are older than their TTL
  CHECK_EQ(expired.size(), (size_t)2);
}

TEST(queue_flush_on_disconnect) {
  ActionQueue q(8);
  ActionRequest a;
  a.type = ActionType::Ha;
  ActionRequest b;
  b.type = ActionType::Osc;
  q.push(a, 1, 0);
  q.push(b, 1, 0);
  std::vector<ActionRequest> dropped;
  q.flushType(ActionType::Ha, &dropped);
  CHECK_EQ(dropped.size(), (size_t)1);
  CHECK_EQ(q.size(), (size_t)1);
  q.flush(&dropped);
  CHECK_EQ(q.size(), (size_t)0);
}

TEST(queue_blocking_pop_wakes_up) {
  ActionQueue q(4);
  std::thread t([&q] {
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    ActionRequest a;
    a.ttlMs = 0;
    q.push(a, 10, 0);
  });
  ActionRequest out;
  CHECK(q.pop(out, 10, 2000, nullptr));
  t.join();
}

TEST(tracker_ack_then_confirm) {
  ActionTracker t;
  t.begin("w", 7, "light.a", 10, true, 5000, 0);
  CHECK(t.busy("w"));
  TrackerEvent ev;
  CHECK(t.onResult(7, ResultKind::Acked, "", 100, &ev));
  CHECK(t.get("w") == Feedback::Acked);  // acknowledged is NOT confirmed
  std::vector<TrackerEvent> evs;
  CHECK(!t.onEntityRevision("light.a", 10, 150, &evs));  // same revision: nothing changed
  CHECK(t.onEntityRevision("light.a", 11, 300, &evs));
  CHECK(t.get("w") == Feedback::Confirmed);
  t.tick(300 + 5000, &evs);
  CHECK(t.get("w") == Feedback::Idle);
}

TEST(tracker_unconfirmed_when_state_never_changes) {
  ActionTracker t;
  t.begin("w", 1, "vacuum.x", 3, true, 2000, 0);
  t.onResult(1, ResultKind::Acked, "", 50, nullptr);
  std::vector<TrackerEvent> evs;
  t.tick(2100, &evs);
  CHECK(t.get("w") == Feedback::Unconfirmed);
  CHECK(!t.busy("w"));
}

TEST(tracker_stateless_and_failures) {
  ActionTracker t;
  t.begin("osc", 2, "", 0, true, 0, 0);
  t.onResult(2, ResultKind::Sent, "", 5, nullptr);
  CHECK(t.get("osc") == Feedback::Sent);
  CHECK(!t.busy("osc"));
  t.begin("cmp", 3, "", 0, false, 0, 0);
  t.onResult(3, ResultKind::Expired, "too old", 5, nullptr);
  CHECK(t.get("cmp") == Feedback::Failed);
  CHECK_EQ(t.message("cmp"), std::string("too old"));
  t.begin("slow", 4, "", 0, false, 0, 0);
  std::vector<TrackerEvent> evs;
  t.tick(7000, &evs);  // no result at all
  CHECK(t.get("slow") == Feedback::Failed);
}
