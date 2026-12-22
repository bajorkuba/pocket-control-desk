#include <ArduinoJson.h>

#include "pcd/ConfigParser.h"
#include "pcd/Util.h"
#include "pcd_test.h"

using namespace pcd;

namespace {
bool parse(const std::string& json, Config& c, Report& r) { return parseConfigJson(json.data(), json.size(), c, r); }

// Minimal valid config with one page; `widgets` is a JSON array literal.
std::string mini(const std::string& widgets, const std::string& extraBackends = "", const std::string& layout = "3x2") {
  return std::string(R"({"schema":1,"backends":{"companion":[{"id":"main","host":"10.0.0.2","port":8000}],)"
                     R"("osc":[{"id":"res","host":"10.0.0.3","port":7000}])") +
         extraBackends + R"(},"profiles":[{"id":"p","name":"P","pages":[{"id":"a","layout":")" + layout +
         R"(","widgets":)" + widgets + "}]}]}";
}

bool hasError(const Report& r, const std::string& needle) {
  for (const auto& i : r.issues())
    if (i.error && (i.message.find(needle) != std::string::npos || i.path.find(needle) != std::string::npos)) return true;
  return false;
}
}  // namespace

TEST(config_default_is_valid) {
  std::string json = pcdtest::readFile("examples/configs/default.json");
  CHECK(!json.empty());
  Config c;
  Report r;
  CHECK(parse(json, c, r));
  CHECK_EQ(r.errorCount(), (size_t)0);
  CHECK_EQ(c.profiles.size(), (size_t)3);
  CHECK_EQ(c.profiles[0].id, std::string("home"));
  CHECK(c.settings.demo);
  // EVENT profile: sample show page with five buttons, BLACKOUT guarded by hold
  const Profile* ev = c.findProfile("event");
  CHECK(ev != nullptr);
  const Page& show = ev->pages[0];
  CHECK_EQ(show.widgets.size(), (size_t)5);
  CHECK_EQ(show.widgets[4].label, std::string("BLACKOUT"));
  CHECK(show.widgets[4].guard == Guard::Hold);
  CHECK(show.widgets[4].actionType == ActionType::Companion);
  // Satellite page widgets are generated from the surface size
  CHECK(ev->pages[1].kind == PageKind::Satellite);
  CHECK_EQ(ev->pages[1].widgets.size(), (size_t)8);
}

TEST(config_examples_are_valid) {
  for (const char* f : {"examples/configs/default.json", "examples/configs/event-minimal.json",
                        "examples/configs/home-minimal.json", "examples/configs/sensors-example.json",
                        "examples/configs/topout-registration.json"}) {
    std::string json = pcdtest::readFile(f);
    if (json.empty()) continue;  // optional examples
    Config c;
    Report r;
    bool ok = parse(json, c, r);
    if (!ok) std::printf("    %s: %s\n", f, r.summary().c_str());
    CHECK(ok);
  }
}

TEST(config_layout_presets) {
  uint8_t c = 0, r = 0;
  CHECK(layoutPreset("4+1", c, r));
  CHECK_EQ((int)c, 2);
  CHECK_EQ((int)r, 3);
  CHECK(layoutPreset("3x2", c, r));
  CHECK_EQ((int)c, 3);
  CHECK(layoutPreset("2x3", c, r));
  CHECK_EQ((int)r, 3);
  CHECK(!layoutPreset("9x9", c, r));
}

TEST(config_rejects_overlap_and_out_of_grid) {
  Config c;
  Report r;
  CHECK(!parse(mini(R"([{"id":"a","type":"button","x":0,"y":0,"w":2},{"id":"b","type":"button","x":1,"y":0}])"), c, r));
  CHECK(hasError(r, "overlaps"));
  Report r2;
  CHECK(!parse(mini(R"([{"id":"a","type":"button","x":2,"y":1,"w":2}])"), c, r2));
  CHECK(hasError(r2, "does not fit"));
}

TEST(config_rejects_unknown_types_and_bad_actions) {
  Config c;
  Report r;
  CHECK(!parse(mini(R"([{"id":"a","type":"rocket"}])"), c, r));
  CHECK(hasError(r, "unknown widget type"));
  Report r2;
  CHECK(!parse(mini(R"([{"id":"a","type":"button","action":{"type":"ha","service":"toggle"}}])"), c, r2));
  CHECK(hasError(r2, "domain.service"));
  Report r3;
  CHECK(!parse(mini(R"([{"id":"a","type":"button","action":{"type":"companion","connection":"nope","page":1,"row":0,"column":0}}])"), c, r3));
  CHECK(hasError(r3, "unknown Companion connection"));
  Report r4;
  CHECK(!parse(mini(R"([{"id":"a","type":"button","action":{"type":"osc","target":"res","address":"no-slash"}}])"), c, r4));
  CHECK(hasError(r4, "must start with '/'"));
  Report r5;
  CHECK(!parse(mini(R"([{"id":"a","type":"button","action":{"type":"delay","ms":100}}])"), c, r5));
  CHECK(hasError(r5, "only allowed inside a sequence"));
  Report r6;
  CHECK(!parse(mini(R"([{"id":"a","type":"button","action":{"type":"mqtt","topic":"a/#"}}])"), c, r6));
  CHECK(hasError(r6, "wildcards"));
  Report r7;
  CHECK(!parse(mini(R"([{"id":"a","type":"button","action":{"type":"tcp","host":"x","port":1,"encoding":"hex","payload":"zz"}}])"), c, r7));
  CHECK(hasError(r7, "invalid hex"));
}

TEST(config_sequences_nesting_and_limits) {
  Config c;
  Report r;
  std::string ok = mini(R"([{"id":"a","type":"button","action":{"type":"sequence","steps":[
      {"type":"osc","target":"res","address":"/a","args":[1]},{"type":"delay","ms":200},
      {"type":"companion","connection":"main","page":1,"row":0,"column":1}]}}])");
  CHECK(parse(ok, c, r));
  Report r2;
  std::string deep = mini(R"([{"id":"a","type":"button","action":{"type":"sequence","steps":[
      {"type":"sequence","steps":[{"type":"sequence","steps":[{"type":"nav","to":"next"}]}]}]}}])");
  CHECK(!parse(deep, c, r2));
  CHECK(hasError(r2, "nested"));
}

TEST(config_thresholds_must_ascend) {
  Config c;
  Report r;
  CHECK(!parse(mini(R"([{"id":"a","type":"sensor","entity":"sensor.x","thresholds":[{"max":50,"color":"#00FF00"},{"max":10,"color":"#FF0000"}]}])"), c, r));
  CHECK(hasError(r, "ascending"));
}

TEST(config_entity_validation) {
  Config c;
  Report r;
  CHECK(!parse(mini(R"([{"id":"a","type":"toggle","entity":"Light.Office"}])"), c, r));
  Report r2;
  CHECK(parse(mini(R"([{"id":"a","type":"toggle","entity":"mqtt:home/lamp"},{"id":"b","type":"sensor","x":1,"entity":"obs:scene"}])"), c, r2));
  Report r3;
  CHECK(!parse(mini(R"([{"id":"a","type":"sensor"}])"), c, r3));
  CHECK(hasError(r3, "needs an entity"));
}

TEST(config_migration_and_versions) {
  Config c;
  Report r;
  std::string noVersion = R"({"profiles":[{"id":"p","pages":[{"id":"a","widgets":[]}]}]})";
  CHECK(parse(noVersion, c, r));
  CHECK(r.warningCount() >= 1);
  Report r2;
  std::string future = R"({"schema":99,"profiles":[{"id":"p","pages":[{"id":"a"}]}]})";
  CHECK(!parse(future, c, r2));
  CHECK(hasError(r2, "newer firmware"));
}

TEST(config_requires_visible_page_and_profiles) {
  Config c;
  Report r;
  CHECK(!parse(R"({"schema":1,"profiles":[]})", c, r));
  Report r2;
  CHECK(!parse(R"({"schema":1,"profiles":[{"id":"p","pages":[{"id":"a","hidden":true}]}]})", c, r2));
  CHECK(hasError(r2, "visible"));
  Report r3;
  CHECK(!parse("{not json", c, r3));
  CHECK(hasError(r3, "JSON syntax"));
}

TEST(config_referenced_entities_and_settings_page) {
  Config c;
  Report r;
  CHECK(parse(pcdtest::readFile("examples/configs/default.json"), c, r));
  auto ents = c.referencedEntities();
  bool hasVacuum = false, hasLocal = false;
  for (auto& e : ents) {
    if (e == "vacuum.roborock_s8") hasVacuum = true;
    if (e == "local:battery") hasLocal = true;
  }
  CHECK(hasVacuum);
  CHECK(hasLocal);  // built-in settings page
  const Page& s = builtinSettingsPage();
  CHECK_EQ((int)s.cols, 4);
  CHECK(s.widgets.size() >= 10);
}

TEST(config_validate_single_action) {
  Config c;
  Report r;
  CHECK(parse(mini("[]"), c, r));
  JsonDocument d;
  deserializeJson(d, R"({"type":"local","command":"set_power_mode","mode":"party"})");
  Report r2;
  CHECK(!validateAction(d.as<JsonVariantConst>(), c, "action", r2));
  JsonDocument d2;
  deserializeJson(d2, R"({"type":"nav","to":"page:lights"})");
  Report r3;
  CHECK(validateAction(d2.as<JsonVariantConst>(), c, "action", r3));
}
