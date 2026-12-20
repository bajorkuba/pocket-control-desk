#include "ui/Ui.h"

#include <ArduinoJson.h>

#include <algorithm>
#include <cmath>
#include <ctime>

#include "core/Log.h"
#include "pcd/ConfigParser.h"
#include "pcd/Layout.h"
#include "pcd/Rules.h"

namespace pcd {

using namespace palette;

namespace {
constexpr uint32_t kHoldMs = 1500;   // total hold time for "hold" guarded actions
constexpr uint32_t kFrameMs = 33;    // ~30 fps upper bound
const Rect kToastRect(30, 240 - 40, 260, 30);

Rect contentInner() { return layout::content(); }
}  // namespace

void Ui::begin(Hal* hal, Gfx* gfx, UiHost* host) {
  hal_ = hal;
  gfx_ = gfx;
  host_ = host;
}

void Ui::setConfig(const Config* cfg) {
  cfg_ = cfg;
  nav_.setConfig(cfg);
  GestureConfig gc;
  gc.longPressMs = cfg->settings.longPressMs;
  gc.pressDelayMs = cfg->settings.pressDelayMs;
  gestures_.configure(gc);
  tracker_.clear();
  groups_.clear();
  latched_.clear();
  overlay_ = Overlay::None;
  pressedIdx_ = dragIdx_ = -1;
  keys_.clear();
  needFull_ = true;
  statusValid_ = false;
}

void Ui::restore(const std::string& profile, const std::string& page) {
  nav_.restore(profile, page);
  needFull_ = true;
}

const Page* Ui::currentPage() const {
  if (overlay_ == Overlay::Sheet) return &sheet_;
  const Page* p = nav_.page();
  if (p && p->kind == PageKind::Settings) return &builtinSettingsPage();
  return p;
}

std::string Ui::widgetKey(const Widget& w) const {
  if (overlay_ == Overlay::Sheet) return "sheet/" + w.id;
  return nav_.key() + "/" + w.id;
}

Rgb Ui::accent() const {
  const Profile* p = nav_.profile();
  if (p && p->hasAccent) return p->accent;
  return cfg_ ? cfg_->settings.accent : kAccent;
}

// ---------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------
bool Ui::loop(uint32_t now, bool screenOn, bool swallow) {
  if (!cfg_) return false;
  bool input = false;
  handleButtons(now, swallow, input);
  handleTouch(now, swallow, input);

  // Hold-guard progress.
  if (holdActive_ && !holdDone_ && pressedIdx_ >= 0) {
    const Page* p = currentPage();
    if (p && pressedIdx_ < (int)p->widgets.size() && now - downAt_ >= kHoldMs) {
      holdDone_ = true;
      holdActive_ = false;
      host_->feedback(Pattern::Confirm);
      activate(p->widgets[pressedIdx_], now, true);
    }
  }

  std::vector<TrackerEvent> evs;
  tracker_.tick(now, &evs);
  for (const auto& e : tracker_.trackedEntities()) {
    uint32_t rev = host_->store().entityRev(e);
    tracker_.onEntityRevision(e, rev, now, &evs);
  }
  for (const auto& e : evs) {
    if (e.feedback == Feedback::Confirmed) host_->feedback(Pattern::Confirm);
    if (e.feedback == Feedback::Failed) host_->feedback(Pattern::Error);
  }

  if (screenOn) render(now);
  return input;
}

void Ui::handleButtons(uint32_t now, bool swallow, bool& input) {
  bool aC = hal_->clicked(HwButton::A), bC = hal_->clicked(HwButton::B), cC = hal_->clicked(HwButton::C);
  bool aH = hal_->held(HwButton::A), bH = hal_->held(HwButton::B), cH = hal_->held(HwButton::C);
  if (!(aC || bC || cC || aH || bH || cH)) return;
  input = true;
  if (swallow) return;  // first press only wakes the screen
  if (setupActive_) {
    if (setup_.dismissible && (aC || bC || cC)) setupDismiss_ = true;
    return;
  }
  if (locked_) {
    if (bH) {
      setLocked(false);
      host_->feedback(Pattern::Confirm);
      showToast("Unlocked", kGood);
    } else if (now - lastLockedToast_ > 1500) {
      lastLockedToast_ = now;
      showToast("Locked \xC2\xB7 hold the middle button", kWarn);
    }
    return;
  }
  host_->feedback(Pattern::Tap);
  if (overlay_ != Overlay::None && overlay_ != Overlay::Setup) {
    if (bC || aC || cC) {
      if (overlay_ == Overlay::Picker && (aC || cC)) {
        int pages = ((int)picker_.size() + 7) / 8;
        pickerPage_ = (pickerPage_ + (cC ? 1 : pages - 1)) % (pages ? pages : 1);
        overlayDirty_ = true;
        return;
      }
      closeOverlay();
      if (!bC) {
        if (aC) navigate("prev");
        if (cC) navigate("next");
      }
    }
    if (bH) {
      closeOverlay();
      navigate("settings");
    }
    return;
  }
  if (aC) navigate("prev");
  else if (cC) navigate("next");
  else if (bC) {
    overlay_ = Overlay::Selector;
    overlaySince_ = now;
    selectorProfile_ = nav_.profileIndex();
    overlayDirty_ = true;
    needFull_ = true;
  } else if (bH) navigate("settings");
  else if (aH) {
    if (!navigate("favourite")) showToast("No favourite page set", kTextDim);
  } else if (cH) {
    setLocked(true);
    showToast("Locked \xC2\xB7 hold the middle button to unlock", kWarn);
  }
}

void Ui::handleTouch(uint32_t now, bool swallow, bool& input) {
  TouchSample t = hal_->touch();
  if (t.pressed) input = true;
  if (swallowing_) {
    if (!t.pressed) swallowing_ = false;
    return;
  }
  if (t.pressed && !gestures_.active() && (swallow || now < navLockUntil_)) {
    // Wake-up touch or a touch right after a page change: ignore the whole contact.
    swallowing_ = true;
    return;
  }
  GestureOut out[6];
  size_t n = gestures_.update(t.pressed, t.x, t.y, now, out, 6);
  for (size_t i = 0; i < n; ++i) onGesture(out[i], now);
}

void Ui::onGesture(const GestureOut& g, uint32_t now) {
  if (setupActive_) {
    if (setup_.dismissible && g.ev == GestureEvent::Tap) {
      setupDismiss_ = true;
      host_->feedback(Pattern::Tap);
    }
    return;
  }
  if (locked_) {
    if (g.ev == GestureEvent::Tap && now - lastLockedToast_ > 1500) {
      lastLockedToast_ = now;
      showToast("Locked \xC2\xB7 hold the middle button", kWarn);
    }
    return;
  }
  if (overlay_ != Overlay::None && overlay_ != Overlay::Sheet) onOverlayGesture(g, now);
  else onPageGesture(g, now);
}

bool Ui::isMomentary(const Widget& w) const {
  if (w.type == WidgetType::Momentary || w.type == WidgetType::SatKey) return true;
  if (w.actionType == ActionType::Companion && w.action.find("\"press_release\"") != std::string::npos) return true;
  return false;
}

float Ui::valueFromTouch(const Widget& w, const Rect& r, int x, int y) const {
  bool vertical = r.h > r.w * 1.2f;
  float f;
  if (vertical) {
    Rect track(r.x, r.y + 30, r.w, r.h - 58);
    f = (float)(track.bottom() - y) / (track.h ? track.h : 1);
  } else {
    int th = r.w < 150 ? (r.h >= 80 ? 22 : 16) : (r.h >= 80 ? 26 : 18);
    Rect track(r.x + 10, r.y, r.w - 20, r.h);
    f = (float)(x - track.x - th / 2) / (track.w - th > 0 ? track.w - th : 1);
  }
  return sliderValue(w, f);
}

void Ui::onPageGesture(const GestureOut& g, uint32_t now) {
  const Page* page = currentPage();
  if (!page) return;
  switch (g.ev) {
    case GestureEvent::Down: {
      int idx = layout::hitTest(*page, g.x, g.y);
      pressedIdx_ = -1;
      holdActive_ = holdDone_ = false;
      if (idx < 0) break;
      const Widget& w = page->widgets[idx];
      if (evaluateVisibility(w, host_->store()) == Visibility::Hidden) break;
      pressedIdx_ = idx;
      downAt_ = now;
      if (w.type == WidgetType::Slider) gestures_.setCaptureDrag(true);
      break;
    }
    case GestureEvent::PressConfirmed: {
      if (pressedIdx_ < 0) break;
      const Widget& w = page->widgets[pressedIdx_];
      if (w.type == WidgetType::Sensor || w.type == WidgetType::Graph || w.type == WidgetType::Clock ||
          w.type == WidgetType::Battery || w.type == WidgetType::Text || w.type == WidgetType::Gauge ||
          w.type == WidgetType::Progress || w.type == WidgetType::Status) {
        if (w.actionType == ActionType::None) break;  // display-only tile: no pressed look
      }
      pressVisual_ = true;
      if (isMomentary(w) && w.guard == Guard::None) {
        pressDown(w, now);
      }
      break;
    }
    case GestureEvent::LongPress: {
      if (pressedIdx_ < 0) break;
      const Widget& w = page->widgets[pressedIdx_];
      if (isMomentary(w)) break;
      if (w.guard == Guard::Hold) {
        holdActive_ = true;
        holdStart_ = now;
        break;
      }
      if (w.longActionType != ActionType::None) {
        host_->feedback(Pattern::Tap);
        activate(w, now, true, ActionPhase::Trigger, &w.longAction);
        holdDone_ = true;
      } else if (w.type == WidgetType::Toggle || w.type == WidgetType::Button || w.type == WidgetType::Slider) {
        std::string d = entityDomain(w.entity);
        if (d == "light" || d == "fan") {
          host_->feedback(Pattern::Tap);
          openSheet(w);
          holdDone_ = true;
        }
      }
      break;
    }
    case GestureEvent::Release: {
      if (pressedIdx_ >= 0 && pressedIdx_ < (int)page->widgets.size() && momentaryDown_)
        pressUp(page->widgets[pressedIdx_], now);
      pressVisual_ = false;
      if (holdActive_ && !holdDone_) {
        holdActive_ = false;
        showToast("Hold longer to activate", kWarn, 1500);
      }
      break;
    }
    case GestureEvent::Tap: {
      if (pressedIdx_ < 0 || holdDone_) {
        pressedIdx_ = -1;
        break;
      }
      const Widget& w = page->widgets[pressedIdx_];
      Rect r = layout::widgetRect(*page, w);
      pressVisual_ = false;
      if (isMomentary(w) && w.guard == Guard::None) {
        // A very short tap may end before PressConfirmed: send a complete press.
        if (!momentaryDown_ && g.durationMs < cfg_->settings.pressDelayMs) {
          pressDown(w, now);
          pressUp(w, now);
        }
        pressedIdx_ = -1;
        break;
      }
      if (w.type == WidgetType::Slider) {
        float v = valueFromTouch(w, r, g.x, g.y);
        activate(w, now, false, ActionPhase::Trigger, nullptr, &v);
      } else if (w.type == WidgetType::Stepper) {
        float cur = 0;
        EntityState st;
        if (host_->store().get(w.entity, st)) widgetNumber(w, st, cur);
        int third = r.w / 3;
        if (g.x < r.x + third || g.x > r.right() - third) {
          float v = cur + (g.x < r.x + third ? -w.step : w.step);
          if (v < w.min) v = w.min;
          if (v > w.max) v = w.max;
          activate(w, now, false, ActionPhase::Trigger, nullptr, &v);
        }
      } else {
        activate(w, now, false);
      }
      pressedIdx_ = -1;
      break;
    }
    case GestureEvent::Cancel: {
      if (pressedIdx_ >= 0 && pressedIdx_ < (int)page->widgets.size() && momentaryDown_)
        pressUp(page->widgets[pressedIdx_], now);
      pressVisual_ = false;
      holdActive_ = false;
      if (dragIdx_ < 0) pressedIdx_ = -1;
      break;
    }
    case GestureEvent::DragStart:
      if (pressedIdx_ >= 0) {
        dragIdx_ = pressedIdx_;
        pressVisual_ = false;
      }
      // fallthrough
    case GestureEvent::Drag:
      if (dragIdx_ >= 0 && dragIdx_ < (int)page->widgets.size()) {
        const Widget& w = page->widgets[dragIdx_];
        dragValue_ = valueFromTouch(w, layout::widgetRect(*page, w), g.x, g.y);
      }
      break;
    case GestureEvent::DragEnd:
      if (dragIdx_ >= 0 && dragIdx_ < (int)page->widgets.size()) {
        const Widget& w = page->widgets[dragIdx_];
        float v = dragValue_;
        activate(w, now, false, ActionPhase::Trigger, nullptr, &v);
      }
      dragIdx_ = -1;
      pressedIdx_ = -1;
      break;
    case GestureEvent::SwipeLeft:
    case GestureEvent::SwipeRight:
      pressedIdx_ = -1;
      if (overlay_ == Overlay::Sheet) {
        closeOverlay();
        break;
      }
      if (cfg_->settings.swipe) navigate(g.ev == GestureEvent::SwipeLeft ? "next" : "prev");
      break;
    case GestureEvent::SwipeDown:
      if (overlay_ == Overlay::Sheet) closeOverlay();
      pressedIdx_ = -1;
      break;
    default:
      break;
  }
}

void Ui::pressDown(const Widget& w, uint32_t now) {
  momentaryDown_ = true;
  host_->feedback(Pattern::Tap);
  if (w.type == WidgetType::SatKey) {
    std::string err;
    if (!host_->satPress(w.connection, w.key, true, err)) {
      showToast(err, kError);
      host_->feedback(Pattern::Error);
      momentaryDown_ = false;
    }
    return;
  }
  if (w.actionType == ActionType::Companion) runAction(w, w.action, w.actionType, ActionPhase::Down, now, nullptr, nullptr);
  else runAction(w, w.action, w.actionType, ActionPhase::Trigger, now, nullptr, nullptr);
}

void Ui::pressUp(const Widget& w, uint32_t now) {
  momentaryDown_ = false;
  if (w.type == WidgetType::SatKey) {
    std::string err;
    host_->satPress(w.connection, w.key, false, err);
    return;
  }
  // Release must always be sent, even if the press is still in flight.
  if (w.actionType == ActionType::Companion) runAction(w, w.action, w.actionType, ActionPhase::Up, now, nullptr, nullptr);
  else if (w.releaseActionType != ActionType::None)
    runAction(w, w.releaseAction, w.releaseActionType, ActionPhase::Trigger, now, nullptr, nullptr);
}

void Ui::activate(const Widget& w, uint32_t now, bool bypassGuard, ActionPhase phase, const std::string* overrideJson,
                  float* value, const std::string* option) {
  Visibility vis = evaluateVisibility(w, host_->store());
  if (vis == Visibility::Disabled) {
    showToast("Not supported by this device", kTextDim);
    return;
  }
  if (!bypassGuard && w.guard == Guard::Hold) {
    showToast(w.confirmText.empty() ? "Hold to activate" : w.confirmText, kWarn, 1800);
    host_->feedback(Pattern::Warning);
    return;
  }
  if (!bypassGuard && w.guard == Guard::Confirm) {
    pendingValueValid_ = value != nullptr;
    if (value) pendingValue_ = *value;
    openConfirm(w, now);
    return;
  }
  if (w.type == WidgetType::Chip && w.actionType == ActionType::None && !overrideJson) {
    auto& g = groups_[w.group];
    auto it = std::find(g.begin(), g.end(), w.value);
    if (it == g.end()) g.push_back(w.value);
    else g.erase(it);
    host_->feedback(Pattern::Tap);
    return;
  }
  if (w.type == WidgetType::Select && !overrideJson && !option) {
    openPicker(w);
    return;
  }
  std::string json = overrideJson ? *overrideJson : w.action;
  ActionType type = overrideJson ? w.longActionType : w.actionType;
  if (json.empty()) {
    json = defaultActionFor(w);
    if (!json.empty()) type = ActionType::Ha;  // implicit actions are Home Assistant calls
  }
  if (json.empty()) {
    if (w.type != WidgetType::Sensor && w.type != WidgetType::Graph && w.type != WidgetType::Text &&
        w.type != WidgetType::Status && w.type != WidgetType::Gauge && w.type != WidgetType::Clock &&
        w.type != WidgetType::Battery && w.type != WidgetType::Progress)
      showToast("No action configured", kTextDim);
    return;
  }
  if (type == ActionType::None) {
    JsonDocument d;
    deserializeJson(d, json);
    type = actionTypeFromString(d["type"] | "");
  }
  if (w.actionType == ActionType::Companion && w.action.find("\"latch\"") != std::string::npos && !overrideJson) {
    std::string key = widgetKey(w);
    bool down = latched_.count(key) == 0;
    if (down) latched_.insert(key);
    else latched_.erase(key);
    phase = down ? ActionPhase::Down : ActionPhase::Up;
  }
  runAction(w, json, type, phase, now, value, option);
}

bool Ui::runAction(const Widget& w, const std::string& jsonIn, ActionType type, ActionPhase phase, uint32_t now,
                   float* value, const std::string* option) {
  std::string json = jsonIn;
  PlaceholderContext ctx;
  if (value) {
    ctx.hasValue = true;
    ctx.value = *value;
  }
  if (option) ctx.option = *option;
  ctx.group = [this](const std::string& name, bool segments, std::string& out) {
    auto it = groups_.find(name);
    if (it == groups_.end() || it->second.empty()) return false;
    JsonDocument d;
    JsonArray arr = d.to<JsonArray>();
    const Page* p = currentPage();
    for (const auto& v : it->second) {
      if (!segments) {
        arr.add(v);
        continue;
      }
      if (!p) continue;
      for (const auto& wd : p->widgets) {
        if (wd.type != WidgetType::Chip || wd.group != name || wd.value != v || wd.segmentsJson.empty()) continue;
        JsonDocument s;
        if (!deserializeJson(s, wd.segmentsJson))
          for (JsonVariant e : s.as<JsonArray>()) arr.add(e);
      }
    }
    out.clear();
    serializeJson(d, out);
    return arr.size() > 0;
  };
  std::string err;
  if (!expandActionPlaceholders(json, ctx, &err)) {
    showToast(err, kWarn);
    host_->feedback(Pattern::Warning);
    return false;
  }
  const std::string key = widgetKey(w);
  if (type == ActionType::Nav) {
    JsonDocument d;
    deserializeJson(d, json);
    host_->feedback(Pattern::Tap);
    navigate(d["to"] | "");
    return true;
  }
  if (type == ActionType::Local) {
    std::string msg;
    host_->feedback(Pattern::Tap);
    JsonDocument d;
    deserializeJson(d, json);
    std::string cmd = d["command"] | "";
    if (cmd == "lock") {
      setLocked(true);
      showToast("Locked \xC2\xB7 hold the middle button to unlock", kWarn);
      return true;
    }
    if (cmd == "clear_group") {
      clearGroup(d["group"] | "");
      return true;
    }
    tracker_.begin(key, 0, w.entity, host_->store().entityRev(w.entity), w.expectStateChange, 1500, now);
    bool ok = host_->local(json, msg);
    TrackerEvent ev;
    tracker_.onResult(0, ok ? ResultKind::Acked : ResultKind::Failed, msg, now, &ev);
    if (!ok) showToast(msg, kError);
    else if (!msg.empty()) showToast(msg, kTextDim);
    return ok;
  }
  // Remote action
  if (phase != ActionPhase::Up && tracker_.busy(key)) {
    host_->feedback(Pattern::Warning);
    return false;
  }
  uint32_t rev0 = w.entity.empty() ? 0 : host_->store().entityRev(w.entity);
  uint32_t id = host_->submit(key, type, json, phase, err);
  bool expect = w.expectStateChange && !w.entity.empty() &&
                (type == ActionType::Ha || type == ActionType::HaScript || type == ActionType::Obs ||
                 type == ActionType::Mqtt);
  uint32_t timeout = w.confirmTimeoutMs ? w.confirmTimeoutMs : (entityDomain(w.entity) == "vacuum" ? 15000 : 6000);
  if (phase == ActionPhase::Up) return id != 0;  // release: no separate feedback
  tracker_.begin(key, id, w.entity, rev0, expect, timeout, now);
  if (!id) {
    TrackerEvent ev;
    tracker_.onResult(0, ResultKind::Rejected, err, now, &ev);
    showToast(err.empty() ? "Not sent" : err, kError);
    host_->feedback(Pattern::Error);
    return false;
  }
  if (phase != ActionPhase::Down) host_->feedback(Pattern::Tap);
  return true;
}

void Ui::onResult(const ActionResult& r, uint32_t now) {
  TrackerEvent ev;
  if (tracker_.onResult(r.id, r.kind, r.message, now, &ev)) {
    if (ev.feedback == Feedback::Failed) {
      host_->feedback(Pattern::Error);
      if (!r.message.empty()) showToast(r.message, kError);
    }
  }
}

bool Ui::navigate(const std::string& to) {
  if (to.empty()) return false;
  int before = nav_.visiblePosition();
  std::string beforeKey = nav_.key();
  bool ok = false;
  if (overlay_ == Overlay::Sheet) closeOverlay();
  if (to == "next") ok = nav_.next();
  else if (to == "prev") ok = nav_.prev();
  else if (to == "home") ok = nav_.home();
  else if (to == "settings") ok = nav_.goSettings();
  else if (to == "favourite") ok = nav_.favourite();
  else if (to == "back") ok = nav_.back();
  else if (to.rfind("page:", 0) == 0) ok = nav_.goPage(to.substr(5));
  else if (to.rfind("profile:", 0) == 0) ok = nav_.goProfile(to.substr(8));
  if (ok && nav_.key() != beforeKey) {
    int after = nav_.visiblePosition();
    changedPage(to == "prev" || (after >= 0 && before > after && to != "next") ? 1 : -1);
  }
  return ok;
}

void Ui::changedPage(int dir) {
  pressedIdx_ = dragIdx_ = -1;
  pressVisual_ = momentaryDown_ = holdActive_ = false;
  gestures_.reset();
  navLockUntil_ = millis() + (cfg_ ? cfg_->settings.navLockoutMs : 250);
  needFull_ = true;
  pendingWipe_ = cfg_ && cfg_->settings.transitions ? dir : 0;
  keys_.clear();
  const Profile* p = nav_.profile();
  const Page* pg = nav_.page();
  if (p && pg) host_->pageChanged(p->id, pg->id);
}

void Ui::clearGroup(const std::string& group) {
  groups_.erase(group);
  needFull_ = true;
}

void Ui::setLocked(bool locked) {
  locked_ = locked;
  statusValid_ = false;
}

void Ui::showToast(const std::string& msg, const Rgb& color, uint32_t ms) {
  if (msg.empty()) return;
  toast_ = msg;
  toastColor_ = color;
  toastUntil_ = millis() + ms;
  toastShown_ = false;
}

void Ui::showSetup(const SetupInfo& info) {
  setup_ = info;
  setupActive_ = true;
  overlay_ = Overlay::Setup;
  needFull_ = true;
}

void Ui::hideSetup() {
  if (!setupActive_) return;
  setupActive_ = false;
  overlay_ = Overlay::None;
  needFull_ = true;
}

// ---------------------------------------------------------------------------
// Overlays
// ---------------------------------------------------------------------------
void Ui::openConfirm(const Widget& w, uint32_t now) {
  overlay_ = Overlay::Confirm;
  overlayWidget_ = &w;
  overlaySince_ = now;
  overlayDirty_ = true;
  needFull_ = true;
  host_->feedback(Pattern::Warning);
}

void Ui::openPicker(const Widget& w) {
  picker_.clear();
  pickerPage_ = 0;
  EntityState st;
  bool have = host_->store().get(w.entity, st) && st.known;
  pickerCurrent_.clear();
  if (have) {
    if (w.attribute.empty()) pickerCurrent_ = st.state;
    else attrString(st.attrs, w.attribute, pickerCurrent_);
  }
  if (!w.options.empty()) {
    for (const auto& o : w.options) picker_.push_back(PickerItem{o.label, o.value, o.action});
  } else if (have) {
    std::vector<std::string> opts;
    if (w.attribute.empty()) opts = attrList(st.attrs, "options");
    else if (w.attribute == "preset_mode") opts = attrList(st.attrs, "preset_modes");
    else if (w.attribute == "hvac_mode") opts = attrList(st.attrs, "hvac_modes");
    else opts = attrList(st.attrs, w.attribute + "_list");
    for (const auto& o : opts) {
      std::string label = o;
      for (auto& ch : label)
        if (ch == '_') ch = ' ';
      picker_.push_back(PickerItem{label, o, ""});
    }
  }
  if (picker_.empty()) {
    showToast(have ? "No options available" : "Waiting for data\xE2\x80\xA6", kTextDim);
    return;
  }
  overlay_ = Overlay::Picker;
  overlayWidget_ = &w;
  overlaySince_ = millis();
  overlayDirty_ = true;
  needFull_ = true;
}

void Ui::openSheet(const Widget& src) {
  EntityState st;
  bool have = host_->store().get(src.entity, st) && st.known;
  sheet_ = Page();
  sheet_.id = "sheet";
  sheet_.cols = 3;
  sheet_.rows = 2;
  std::string d = entityDomain(src.entity);
  auto base = [&](const char* id, WidgetType t, uint8_t x, uint8_t y, uint8_t w) {
    Widget wd;
    wd.id = id;
    wd.type = t;
    wd.x = x;
    wd.y = y;
    wd.w = w;
    wd.entity = src.entity;
    wd.hasColor = src.hasColor;
    wd.color = src.color;
    return wd;
  };
  Widget tog = base("power", WidgetType::Toggle, 0, 0, 1);
  tog.label = src.label.empty() ? "Power" : src.label;
  tog.icon = d == "fan" ? "fan" : "bulb";
  sheet_.widgets.push_back(tog);
  if (d == "light") {
    Widget bri = base("bri", WidgetType::Slider, 1, 0, 2);
    bri.label = "Brightness";
    bri.icon = "sun";
    bri.attribute = "brightness";
    bri.min = 0;
    bri.max = 255;
    bri.step = 5;
    bri.unit = "%";
    bri.hasUnit = true;
    sheet_.widgets.push_back(bri);
    bool ct = have && attrContains(st.attrs, "supported_color_modes", "color_temp");
    bool color = have && (attrContains(st.attrs, "supported_color_modes", "hs") ||
                          attrContains(st.attrs, "supported_color_modes", "rgb") ||
                          attrContains(st.attrs, "supported_color_modes", "xy"));
    if (ct) {
      Widget w = base("ct", WidgetType::Slider, 0, 1, 2);
      w.label = "White";
      w.icon = "thermometer";
      w.attribute = "color_temp_kelvin";
      float mn = 2200, mx = 6500;
      attrNumber(st.attrs, "min_color_temp_kelvin", mn);
      attrNumber(st.attrs, "max_color_temp_kelvin", mx);
      w.min = mn;
      w.max = mx;
      w.step = 100;
      w.unit = "K";
      w.hasUnit = true;
      w.action = "{\"type\":\"ha\",\"service\":\"light.turn_on\",\"target\":{\"entity_id\":\"" + src.entity +
                 "\"},\"data\":{\"color_temp_kelvin\":\"${value}\"}}";
      w.actionType = ActionType::Ha;
      sheet_.widgets.push_back(w);
    }
    if (color) {
      Widget w = base("color", WidgetType::Select, 2, 1, 1);
      w.label = "Colour";
      w.icon = "palette";
      w.attribute = "color_mode";
      const char* names[] = {"Warm", "Daylight", "Red", "Green", "Blue", "Purple"};
      const char* data[] = {"{\"color_temp_kelvin\":2700}", "{\"color_temp_kelvin\":5000}", "{\"rgb_color\":[255,40,30]}",
                            "{\"rgb_color\":[40,220,90]}", "{\"rgb_color\":[40,90,255]}", "{\"rgb_color\":[170,60,255]}"};
      for (int i = 0; i < 6; ++i) {
        SelectOption o;
        o.label = names[i];
        o.value = names[i];
        o.action = "{\"type\":\"ha\",\"service\":\"light.turn_on\",\"target\":{\"entity_id\":\"" + src.entity +
                   "\"},\"data\":" + data[i] + "}";
        w.options.push_back(o);
      }
      sheet_.widgets.push_back(w);
    }
  } else if (d == "fan") {
    Widget sp = base("speed", WidgetType::Slider, 1, 0, 2);
    sp.label = "Speed";
    sp.icon = "fan";
    sp.attribute = "percentage";
    sp.min = 0;
    sp.max = 100;
    sp.step = 10;
    sp.unit = "%";
    sp.hasUnit = true;
    sheet_.widgets.push_back(sp);
    if (have && !attrList(st.attrs, "preset_modes").empty()) {
      Widget pm = base("preset", WidgetType::Select, 0, 1, 2);
      pm.label = "Mode";
      pm.icon = "refresh";
      pm.attribute = "preset_mode";
      sheet_.widgets.push_back(pm);
    }
  }
  sheetTitle_ = (src.label.empty() ? src.entity : src.label) + " \xC2\xB7 details";
  overlay_ = Overlay::Sheet;
  overlaySince_ = millis();
  keys_.clear();
  needFull_ = true;
}

void Ui::closeOverlay() {
  overlay_ = setupActive_ ? Overlay::Setup : Overlay::None;
  overlayWidget_ = nullptr;
  pressedIdx_ = dragIdx_ = -1;
  keys_.clear();
  needFull_ = true;
}

void Ui::onOverlayGesture(const GestureOut& g, uint32_t now) {
  if (g.ev != GestureEvent::Tap) {
    if (overlay_ == Overlay::Picker && (g.ev == GestureEvent::SwipeLeft || g.ev == GestureEvent::SwipeRight)) {
      int pages = ((int)picker_.size() + 7) / 8;
      if (pages > 1) {
        pickerPage_ = (pickerPage_ + (g.ev == GestureEvent::SwipeLeft ? 1 : pages - 1)) % pages;
        overlayDirty_ = true;
      }
    }
    return;
  }
  const Rect c = contentInner();
  switch (overlay_) {
    case Overlay::Selector: {
      // profile tabs on the bottom row
      int nProf = (int)cfg_->profiles.size();
      Rect tabs(c.x + 5, c.bottom() - 34, c.w - 10, 29);
      if (tabs.contains(g.x, g.y) && nProf > 0) {
        int i = (g.x - tabs.x) * nProf / tabs.w;
        if (i >= 0 && i < nProf) {
          selectorProfile_ = i;
          overlayDirty_ = true;
          host_->feedback(Pattern::Tap);
        }
        return;
      }
      const Profile& p = cfg_->profiles[selectorProfile_];
      std::vector<int> vis;
      for (size_t i = 0; i < p.pages.size(); ++i)
        if (!p.pages[i].hidden) vis.push_back((int)i);
      int idx = layout::hitTest([&] {
        Page tmp;
        tmp.cols = 4;
        tmp.rows = 4;
        for (size_t k = 0; k < vis.size() && k < 12; ++k) {
          Widget w;
          w.x = (uint8_t)(k % 4);
          w.y = (uint8_t)(k / 4);
          tmp.widgets.push_back(w);
        }
        return tmp;
      }(), g.x, g.y);
      if (idx >= 0 && idx < (int)vis.size()) {
        host_->feedback(Pattern::Tap);
        closeOverlay();
        std::string before = nav_.key();
        if (selectorProfile_ != nav_.profileIndex()) nav_.goProfile(p.id);
        nav_.goPage(p.pages[vis[idx]].id);
        if (nav_.key() != before) changedPage(-1);
      } else {
        closeOverlay();
      }
      break;
    }
    case Overlay::Confirm: {
      if (now - overlaySince_ < 350) return;  // ignore the finger that opened it
      Rect panel(30, 50, 260, 160);
      Rect cancel(panel.x + 12, panel.bottom() - 52, 112, 40), ok(panel.right() - 124, panel.bottom() - 52, 112, 40);
      const Widget* w = overlayWidget_;
      if (ok.contains(g.x, g.y) && w) {
        closeOverlay();
        float v = pendingValue_;
        activate(*w, now, true, ActionPhase::Trigger, nullptr, pendingValueValid_ ? &v : nullptr);
      } else if (cancel.contains(g.x, g.y) || !panel.contains(g.x, g.y)) {
        closeOverlay();
        showToast("Cancelled", kTextDim, 1200);
      }
      break;
    }
    case Overlay::Picker: {
      if (now - overlaySince_ < 250) return;
      Page grid;
      grid.cols = 2;
      grid.rows = 4;
      for (int k = 0; k < 8; ++k) {
        Widget w;
        w.x = (uint8_t)(k % 2);
        w.y = (uint8_t)(k / 2);
        grid.widgets.push_back(w);
      }
      int idx = layout::hitTest(grid, g.x, g.y);
      int item = pickerPage_ * 8 + idx;
      const Widget* w = overlayWidget_;
      if (idx >= 0 && item < (int)picker_.size() && w) {
        PickerItem it = picker_[item];
        closeOverlay();
        if (!it.action.empty()) {
          JsonDocument d;
          deserializeJson(d, it.action);
          runAction(*w, it.action, actionTypeFromString(d["type"] | ""), ActionPhase::Trigger, now, nullptr, nullptr);
        } else {
          std::string json = w->action.empty() ? defaultActionFor(*w) : w->action;
          if (json.empty()) {
            showToast("No action configured", kTextDim);
          } else {
            JsonDocument d;
            deserializeJson(d, json);
            runAction(*w, json, actionTypeFromString(d["type"] | ""), ActionPhase::Trigger, now, nullptr, &it.value);
          }
        }
      } else {
        closeOverlay();
      }
      break;
    }
    default:
      break;
  }
}

// ---------------------------------------------------------------------------
// Rendering
// ---------------------------------------------------------------------------
void Ui::buildCtx(const Widget& w, const Rect& r, WidgetCtx& c, uint32_t now) {
  c.w = &w;
  c.r = r;
  c.accent = accent();
  c.nowMs = now;
  c.nowEpochS = (int64_t)time(nullptr);
  if (c.nowEpochS < 1700000000) c.nowEpochS = 0;
  c.demo = host_->demo();
  if (!w.entity.empty()) c.hasState = host_->store().get(w.entity, c.st);
  const std::string key = widgetKey(w);
  c.fb = tracker_.get(key);
  if (c.fb != Feedback::Idle) c.fbMsg = tracker_.message(key);
  c.spinner = spinner_;
  const Page* p = currentPage();
  int idx = p ? (int)(&w - &p->widgets[0]) : -1;
  c.pressed = (pressVisual_ && idx == pressedIdx_) || (momentaryDown_ && idx == pressedIdx_);
  if (holdActive_ && idx == pressedIdx_) c.holdProgress = (float)(now - downAt_) / kHoldMs;
  c.vis = evaluateVisibility(w, host_->store());
  if (w.type == WidgetType::Chip) {
    auto it = groups_.find(w.group);
    c.selected = it != groups_.end() && std::find(it->second.begin(), it->second.end(), w.value) != it->second.end();
  }
  if (dragIdx_ >= 0 && idx == dragIdx_) {
    c.dragging = true;
    c.dragValue = dragValue_;
  }
  if (w.type == WidgetType::Graph) c.hist = host_->history(w.entity, w.periodS);
  if (w.type == WidgetType::SatKey) host_->satKey(w.connection, w.key, c.sat);
  if (w.type == WidgetType::Clock) {
    time_t t = time(nullptr);
    struct tm lt;
    localtime_r(&t, &lt);
    if (lt.tm_year >= 124) {
      char b[32];
      strftime(b, sizeof(b), "%H:%M", &lt);
      c.clockText = b;
      strftime(b, sizeof(b), "%a %d %b", &lt);
      c.dateText = b;
    }
  }
}

void Ui::render(uint32_t now) {
  if (now - lastSpin_ >= 120) {
    lastSpin_ = now;
    spinner_ = (spinner_ + 1) & 7;
  }
  bool inputActive = gestures_.active();
  if (!needFull_ && !overlayDirty_ && now - lastRender_ < (inputActive ? 16u : kFrameMs)) return;
  lastRender_ = now;

  StatusInfo si;
  host_->status(si);
  si.locked = locked_;
  if (overlay_ == Overlay::Sheet) si.page = sheetTitle_;

  bool full = needFull_;
  if (full) {
    gfx_->canvas().fillScreen(col(kBackground));
    gfx_->invalidateAll();
    keys_.clear();
    statusValid_ = false;
    overlayDirty_ = true;
    needFull_ = false;
    toastShown_ = false;
  }
  if (!statusValid_ || si != lastStatus_) {
    paintStatusBar(*gfx_, si);
    lastStatus_ = si;
    statusValid_ = true;
  }
  if (overlay_ == Overlay::None || overlay_ == Overlay::Sheet) renderPage(now, full);
  else if (overlayDirty_) {
    renderOverlay(now);
    overlayDirty_ = false;
  }
  renderToast(now);
  if (full && pendingWipe_ != 0) {
    gfx_->flushWipe(pendingWipe_);
    pendingWipe_ = 0;
  } else {
    gfx_->flush();
  }
}

void Ui::renderPage(uint32_t now, bool force) {
  const Page* page = currentPage();
  if (!page) {
    gfx_->text("No pages configured", 160, 130, Font::M, kTextDim, align::kMC);
    return;
  }
  if (page->kind == PageKind::Satellite && page->widgets.empty()) {
    gfx_->text("Satellite surface not configured", 160, 130, Font::M, kTextDim, align::kMC);
    return;
  }
  if (keys_.size() != page->widgets.size()) keys_.assign(page->widgets.size(), 0);
  for (size_t i = 0; i < page->widgets.size(); ++i) {
    const Widget& w = page->widgets[i];
    Rect r = layout::widgetRect(*page, w);
    WidgetCtx c;
    buildCtx(w, r, c, now);
    uint32_t k = widgetRenderKey(c);
    if (!force && k == keys_[i]) continue;
    keys_[i] = k;
    paintWidget(*gfx_, c);
    if (toastShown_ && r.intersects(kToastRect)) toastShown_ = false;  // repaint toast on top
  }
  (void)force;
}

void Ui::renderToast(uint32_t now) {
  bool visible = !toast_.empty() && (int32_t)(toastUntil_ - now) > 0;
  if (visible && !toastShown_) {
    Rect r = kToastRect;
    int w = gfx_->textWidth(toast_, Font::S) + 28;
    if (w > 300) w = 300;
    r = Rect(160 - w / 2, r.y, w, r.h);
    gfx_->fillRound(r, 15, kSurfaceRaised);
    gfx_->fillRound(Rect(r.x + 10, r.y + r.h / 2 - 3, 6, 6), 3, toastColor_);
    gfx_->textFit(toast_, r.x + 22, r.y + r.h / 2, r.w - 30, Font::S, kText, align::kML);
    gfx_->invalidate(r);
    toastShown_ = true;
  } else if (!visible && !toast_.empty()) {
    toast_.clear();
    // Repaint whatever was under the toast.
    gfx_->canvas().fillRect(kToastRect.x - 30, kToastRect.y, kToastRect.w + 60, kToastRect.h, col(kBackground));
    gfx_->invalidate(Rect(0, kToastRect.y, 320, kToastRect.h));
    keys_.assign(keys_.size(), 0);
    overlayDirty_ = true;
    toastShown_ = false;
  }
}

void Ui::renderOverlay(uint32_t now) {
  Gfx& g = *gfx_;
  const Rect c = contentInner();
  g.canvas().fillRect(c.x, c.y, c.w, c.h, col(kBackground));
  g.invalidate(c);
  switch (overlay_) {
    case Overlay::Selector: {
      if (selectorProfile_ < 0 || selectorProfile_ >= (int)cfg_->profiles.size()) selectorProfile_ = 0;
      const Profile& p = cfg_->profiles[selectorProfile_];
      Rgb acc = p.hasAccent ? p.accent : cfg_->settings.accent;
      Page grid;
      grid.cols = 4;
      grid.rows = 4;
      int k = 0;
      for (size_t i = 0; i < p.pages.size() && k < 12; ++i) {
        if (p.pages[i].hidden) continue;
        Rect r = layout::cellRect(4, 4, (uint8_t)(k % 4), (uint8_t)(k / 4), 1, 1);
        bool cur = selectorProfile_ == nav_.profileIndex() && (int)i == nav_.pageIndex();
        Rgb bg = cur ? acc : kSurface;
        Rgb fg = cur ? readableOn(acc) : kText;
        g.fillRound(r, 8, bg);
        std::string icon = p.pages[i].icon.empty() ? (p.pages[i].kind == PageKind::Settings ? "gear" : "grid") : p.pages[i].icon;
        g.icon(icon, r.x + r.w / 2, r.y + 15, 18, fg, bg);
        g.textFit(p.pages[i].title, r.x + r.w / 2, r.bottom() - 5, r.w - 6, Font::XS, fg, align::kBC);
        ++k;
      }
      int nProf = (int)cfg_->profiles.size();
      Rect tabs(c.x + 5, c.bottom() - 34, c.w - 10, 29);
      for (int i = 0; i < nProf; ++i) {
        Rect t(tabs.x + i * tabs.w / nProf + 2, tabs.y, tabs.w / nProf - 4, tabs.h);
        const Profile& pr = cfg_->profiles[i];
        Rgb a = pr.hasAccent ? pr.accent : cfg_->settings.accent;
        bool sel = i == selectorProfile_;
        g.fillRound(t, 14, sel ? a : kSurface);
        g.textFit(pr.name, t.x + t.w / 2, t.y + t.h / 2, t.w - 8, Font::S, sel ? readableOn(a) : kTextDim, align::kMC);
      }
      break;
    }
    case Overlay::Confirm: {
      const Widget* w = overlayWidget_;
      Rect panel(30, 50, 260, 160);
      g.fillRound(panel, 14, kSurfaceRaised);
      Rgb wc = w && w->hasColor ? w->color : kWarn;
      g.icon("warning", panel.x + 26, panel.y + 26, 24, wc, kSurfaceRaised);
      g.textFit(w ? w->label : "Confirm", panel.x + 48, panel.y + 26, panel.w - 60, Font::L, kText, align::kML);
      std::string msg = w && !w->confirmText.empty() ? w->confirmText : "Are you sure?";
      g.wrap(msg, Rect(panel.x + 16, panel.y + 48, panel.w - 32, 44), Font::M, kTextDim, 2, 0, 1);
      Rect cancel(panel.x + 12, panel.bottom() - 52, 112, 40), ok(panel.right() - 124, panel.bottom() - 52, 112, 40);
      g.fillRound(cancel, 10, kSurface);
      g.text("Cancel", cancel.x + cancel.w / 2, cancel.y + cancel.h / 2, Font::M, kText, align::kMC);
      g.fillRound(ok, 10, wc);
      g.text("Confirm", ok.x + ok.w / 2, ok.y + ok.h / 2, Font::M, readableOn(wc), align::kMC);
      break;
    }
    case Overlay::Picker: {
      for (int k = 0; k < 8; ++k) {
        int item = pickerPage_ * 8 + k;
        if (item >= (int)picker_.size()) break;
        Rect r = layout::cellRect(2, 4, (uint8_t)(k % 2), (uint8_t)(k / 2), 1, 1);
        bool cur = iequals(picker_[item].value, pickerCurrent_);
        Rgb acc = accent();
        g.fillRound(r, 8, cur ? acc : kSurface);
        g.textFit(picker_[item].label, r.x + 12, r.y + r.h / 2, r.w - 24, Font::M, cur ? readableOn(acc) : kText,
                  align::kML);
      }
      int pages = ((int)picker_.size() + 7) / 8;
      if (pages > 1) {
        std::string t = std::to_string(pickerPage_ + 1) + "/" + std::to_string(pages);
        g.text(t, 312, 236, Font::XS, kTextDim, align::kBR);
      }
      break;
    }
    case Overlay::Setup: {
      // Status line across the full width under both columns: up to 3 lines.
      const Rect msg(c.x + 12, c.y + 172, c.w - 24, 42);
      if (setup_.connected) {
        g.text("Wi-Fi connected", c.x + 12, c.y + 12, Font::L, kGood, align::kTL);
        g.text("Network", c.x + 12, c.y + 44, Font::S, kTextDim, align::kTL);
        g.textFit(setup_.netSsid, c.x + 12, c.y + 60, 170, Font::M, kText, align::kTL);
        g.text("Configurator", c.x + 12, c.y + 84, Font::S, kTextDim, align::kTL);
        g.textFit(setup_.netUrl, c.x + 12, c.y + 100, 170, Font::M, kAccent, align::kTL);
        if (!setup_.netAltUrl.empty()) g.textFit(setup_.netAltUrl, c.x + 12, c.y + 122, 170, Font::S, kAccent, align::kTL);
        g.fillRound(Rect(192, c.y + 30, 120, 120), 8, Rgb(0xFFFFFF));
        g.canvas().qrcode(setup_.netUrl.c_str(), 198, c.y + 36, 108, 6);
        g.text("scan to open", 252, c.y + 156, Font::XS, kTextDim, align::kTC);
        g.wrap(setup_.message, msg, Font::XS, kTextDim, 3, 0, 0);
        break;
      }
      g.text("Wi-Fi setup", c.x + 12, c.y + 12, Font::L, kText, align::kTL);
      g.text("1. Join this network:", c.x + 12, c.y + 44, Font::S, kTextDim, align::kTL);
      g.textFit(setup_.ssid, c.x + 12, c.y + 60, 170, Font::M, kText, align::kTL);
      g.text("Password", c.x + 12, c.y + 84, Font::S, kTextDim, align::kTL);
      g.text(setup_.password, c.x + 12, c.y + 100, Font::M, kText, align::kTL);
      g.text("2. Open", c.x + 12, c.y + 126, Font::S, kTextDim, align::kTL);
      g.textFit(setup_.url, c.x + 12, c.y + 142, 170, Font::M, kAccent, align::kTL);
      if (!setup_.message.empty()) g.wrap(setup_.message, msg, Font::XS, setup_.warn ? kWarn : kTextDim, 3, 0, 0);
      if (!setup_.qr.empty()) {
        g.fillRound(Rect(192, c.y + 30, 120, 120), 8, Rgb(0xFFFFFF));
        g.canvas().qrcode(setup_.qr.c_str(), 198, c.y + 36, 108, 6);
        g.text("scan to join", 252, c.y + 156, Font::XS, kTextDim, align::kTC);
      }
      break;
    }
    default:
      break;
  }
  (void)now;
}

}  // namespace pcd
