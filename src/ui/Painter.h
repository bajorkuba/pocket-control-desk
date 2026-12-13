// Widget and status bar painters (stateless drawing functions).
// The browser simulator mirrors these layouts in web/js/render.js.
#pragma once

#include <string>

#include "pcd/ActionTracker.h"
#include "pcd/Config.h"
#include "pcd/HaProtocol.h"
#include "pcd/Rules.h"
#include "pcd/StateStore.h"
#include "ui/Gfx.h"
#include "ui/UiTypes.h"

namespace pcd {

struct WidgetCtx {
  const Widget* w = nullptr;
  Rect r;
  bool hasState = false;
  EntityState st;
  Feedback fb = Feedback::Idle;
  std::string fbMsg;
  bool pressed = false;
  float holdProgress = -1;   // 0..1 while a hold guard is in progress
  Visibility vis = Visibility::Visible;
  Rgb accent;
  bool selected = false;     // chip
  bool dragging = false;
  float dragValue = 0;
  const HistoryBuffer* hist = nullptr;
  int64_t nowEpochS = 0;
  uint32_t nowMs = 0;
  SatKeyView sat;
  uint8_t spinner = 0;
  std::string clockText, dateText;
  bool demo = false;
};

void paintWidget(Gfx& g, const WidgetCtx& c);
void paintStatusBar(Gfx& g, const StatusInfo& s);
// Shared helper: render key used to decide whether a widget must be redrawn.
uint32_t widgetRenderKey(const WidgetCtx& c);

}  // namespace pcd
