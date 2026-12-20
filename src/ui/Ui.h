// Screen manager: input routing, navigation, overlays and redraw scheduling.
// Runs on the UI task only. Never blocks: actions are handed to UiHost::submit.
#pragma once

#include <map>
#include <set>
#include <string>
#include <vector>

#include "hal/Hal.h"
#include "pcd/ActionTracker.h"
#include "pcd/Gesture.h"
#include "pcd/Navigator.h"
#include "ui/Gfx.h"
#include "ui/Painter.h"
#include "ui/UiTypes.h"

namespace pcd {

class Ui {
 public:
  void begin(Hal* hal, Gfx* gfx, UiHost* host);
  void setConfig(const Config* cfg);
  void restore(const std::string& profile, const std::string& page);

  // One UI iteration. `screenOn` false skips drawing; `swallow` means the next
  // touch/button only wakes the screen. Returns true if there was user input.
  bool loop(uint32_t nowMs, bool screenOn, bool swallow);

  void onResult(const ActionResult& r, uint32_t nowMs);
  void showToast(const std::string& msg, const Rgb& color, uint32_t ms = 2200);
  void showSetup(const SetupInfo& info);
  void hideSetup();
  bool takeSetupDismiss() {  // the user tapped a dismissible setup screen
    bool d = setupDismiss_;
    setupDismiss_ = false;
    return d;
  }
  void setLocked(bool locked);
  bool locked() const { return locked_; }
  bool navigate(const std::string& to);
  void clearGroup(const std::string& group);
  void fullRedraw() { needFull_ = true; }
  Navigator& nav() { return nav_; }
  ActionTracker& tracker() { return tracker_; }
  bool gestureActive() const { return gestures_.active() || dragIdx_ >= 0; }
  // Current page as JSON-ish description for /api/status.
  std::string currentPageKey() const { return nav_.key(); }

 private:
  enum class Overlay : uint8_t { None, Selector, Confirm, Picker, Sheet, Setup };
  struct PickerItem {
    std::string label, value, action;
  };

  const Page* currentPage() const;
  std::string widgetKey(const Widget& w) const;
  Rgb accent() const;
  void buildCtx(const Widget& w, const Rect& r, WidgetCtx& c, uint32_t now);

  void handleButtons(uint32_t now, bool swallow, bool& input);
  void handleTouch(uint32_t now, bool swallow, bool& input);
  void onGesture(const GestureOut& g, uint32_t now);
  void onPageGesture(const GestureOut& g, uint32_t now);
  void onOverlayGesture(const GestureOut& g, uint32_t now);

  void activate(const Widget& w, uint32_t now, bool bypassGuard, ActionPhase phase = ActionPhase::Trigger,
                const std::string* overrideJson = nullptr, float* value = nullptr, const std::string* option = nullptr);
  bool runAction(const Widget& w, const std::string& json, ActionType type, ActionPhase phase, uint32_t now,
                 float* value, const std::string* option);
  void pressDown(const Widget& w, uint32_t now);
  void pressUp(const Widget& w, uint32_t now);
  bool isMomentary(const Widget& w) const;
  float valueFromTouch(const Widget& w, const Rect& r, int x, int y) const;
  void openPicker(const Widget& w);
  void openSheet(const Widget& w);
  void openConfirm(const Widget& w, uint32_t now);
  void closeOverlay();
  void changedPage(int dir);

  void render(uint32_t now);
  void renderPage(uint32_t now, bool force);
  void renderOverlay(uint32_t now);
  void renderToast(uint32_t now);

  Hal* hal_ = nullptr;
  Gfx* gfx_ = nullptr;
  UiHost* host_ = nullptr;
  const Config* cfg_ = nullptr;
  Navigator nav_;
  GestureRecognizer gestures_;
  ActionTracker tracker_;

  // input state
  bool swallowing_ = false;
  int pressedIdx_ = -1, dragIdx_ = -1;
  bool pressVisual_ = false, momentaryDown_ = false;
  uint32_t downAt_ = 0, holdStart_ = 0;
  bool holdActive_ = false, holdDone_ = false;
  float dragValue_ = 0;
  uint32_t navLockUntil_ = 0;
  uint32_t lastLockedToast_ = 0;
  bool locked_ = false;
  std::set<std::string> latched_;
  std::map<std::string, std::vector<std::string>> groups_;

  // overlays
  Overlay overlay_ = Overlay::None;
  uint32_t overlaySince_ = 0;
  const Widget* overlayWidget_ = nullptr;
  float pendingValue_ = 0;          // slider value waiting for confirmation
  bool pendingValueValid_ = false;
  std::vector<PickerItem> picker_;
  int pickerPage_ = 0;
  std::string pickerCurrent_;
  int selectorProfile_ = 0;
  Page sheet_;
  std::string sheetTitle_;
  SetupInfo setup_;
  bool setupActive_ = false, setupDismiss_ = false;

  // rendering
  bool needFull_ = true, overlayDirty_ = true;
  int pendingWipe_ = 0;
  std::vector<uint32_t> keys_;
  StatusInfo lastStatus_;
  bool statusValid_ = false;
  uint32_t lastRender_ = 0, lastStoreRev_ = 0;
  uint8_t spinner_ = 0;
  uint32_t lastSpin_ = 0;
  std::string toast_;
  Rgb toastColor_;
  uint32_t toastUntil_ = 0;
  bool toastShown_ = false;
};

}  // namespace pcd
