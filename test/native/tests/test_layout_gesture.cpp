#include <cstdio>
#include <cstdlib>
#include <fstream>

#include "pcd/Gesture.h"
#include "pcd/Layout.h"
#include "pcd_test.h"

using namespace pcd;

TEST(layout_grid_geometry) {
  Rect r = layout::cellRect(3, 2, 0, 0, 1, 1);
  CHECK_EQ(r.x, (int16_t)5);
  CHECK_EQ(r.y, (int16_t)(layout::kStatusH + 5));
  // The last column ends exactly at the inner right edge.
  Rect last = layout::cellRect(3, 2, 2, 1, 1, 1);
  CHECK_EQ(last.right(), (int16_t)(320 - 5));
  CHECK_EQ(last.bottom(), (int16_t)(240 - 5));
  // Spans include the gaps between cells.
  Rect wide = layout::cellRect(3, 2, 0, 0, 3, 1);
  CHECK_EQ(wide.w, (int16_t)(320 - 10));
  // Gaps are consistent
  Rect a = layout::cellRect(4, 3, 0, 0, 1, 1), b = layout::cellRect(4, 3, 1, 0, 1, 1);
  CHECK_EQ(b.x - a.right(), (int)layout::kGap);
}

TEST(layout_hit_test_ignores_gaps) {
  Page p;
  p.cols = 2;
  p.rows = 1;
  Widget w1, w2;
  w1.x = 0;
  w2.x = 1;
  p.widgets = {w1, w2};
  Rect r0 = layout::widgetRect(p, p.widgets[0]);
  CHECK_EQ(layout::hitTest(p, r0.x + 2, r0.y + 2), 0);
  CHECK_EQ(layout::hitTest(p, r0.right() + 1, r0.y + 5), -1);  // in the gap
  CHECK_EQ(layout::hitTest(p, 300, 120), 1);
  CHECK_EQ(layout::hitTest(p, 100, 5), -1);  // status bar
}

// Golden values shared with the browser simulator (test/web/layout.test.mjs).
TEST(layout_golden_parity) {
  std::string out = "{\n";
  bool first = true;
  const int grids[][2] = {{1, 1}, {2, 2}, {3, 2}, {2, 3}, {4, 3}, {4, 2}, {4, 1}, {3, 3}};
  for (auto& g : grids) {
    for (int y = 0; y < g[1]; ++y)
      for (int x = 0; x < g[0]; ++x) {
        Rect r = layout::cellRect(g[0], g[1], x, y, 1, 1);
        char buf[96];
        std::snprintf(buf, sizeof(buf), "%s  \"%dx%d:%d,%d\": [%d, %d, %d, %d]", first ? "" : ",\n", g[0], g[1], x, y, r.x,
                      r.y, r.w, r.h);
        out += buf;
        first = false;
      }
  }
  out += "\n}\n";
  std::string path = pcdtest::root() + "/test/web/layout_golden.json";
  if (std::getenv("PCD_WRITE_GOLDEN")) {
    std::ofstream f(path);
    f << out;
    std::printf("    wrote %s\n", path.c_str());
  }
  std::string existing = pcdtest::readFile("test/web/layout_golden.json");
  CHECK_EQ(existing, out);
}

namespace {
struct Rec {
  GestureRecognizer g;
  std::vector<GestureOut> evs;
  void feed(bool t, int x, int y, uint32_t ms) {
    GestureOut o[6];
    size_t n = g.update(t, (int16_t)x, (int16_t)y, ms, o, 6);
    for (size_t i = 0; i < n; ++i) evs.push_back(o[i]);
  }
  bool has(GestureEvent e) const {
    for (auto& x : evs)
      if (x.ev == e) return true;
    return false;
  }
};
}  // namespace

TEST(gesture_tap) {
  Rec r;
  r.feed(true, 100, 100, 0);
  r.feed(true, 102, 101, 40);
  r.feed(true, 102, 101, 80);  // stationary past the press delay
  r.feed(false, 0, 0, 90);
  CHECK(r.has(GestureEvent::Down));
  CHECK(r.has(GestureEvent::PressConfirmed));
  CHECK(r.has(GestureEvent::Tap));
  CHECK(!r.has(GestureEvent::LongPress));
}

TEST(gesture_long_press_does_not_tap) {
  Rec r;
  r.feed(true, 50, 50, 0);
  r.feed(true, 50, 50, 300);
  r.feed(true, 51, 50, 600);
  r.feed(false, 0, 0, 700);
  CHECK(r.has(GestureEvent::LongPress));
  CHECK(r.has(GestureEvent::Release));
  CHECK(!r.has(GestureEvent::Tap));
}

TEST(gesture_swipe_cancels_press_before_anything_fires) {
  Rec r;
  r.feed(true, 200, 120, 0);
  r.feed(true, 170, 121, 30);  // moved beyond slop before the press delay
  r.feed(true, 120, 122, 80);
  r.feed(false, 0, 0, 160);
  CHECK(r.has(GestureEvent::Cancel));
  CHECK(r.has(GestureEvent::SwipeLeft));
  CHECK(!r.has(GestureEvent::Tap));
  CHECK(!r.has(GestureEvent::PressConfirmed));  // a momentary button was never engaged
}

TEST(gesture_swipe_right_and_vertical) {
  Rec r;
  r.feed(true, 50, 120, 0);
  r.feed(true, 150, 125, 100);
  r.feed(false, 0, 0, 150);
  CHECK(r.has(GestureEvent::SwipeRight));
  Rec v;
  v.feed(true, 160, 50, 0);
  v.feed(true, 162, 150, 100);
  v.feed(false, 0, 0, 150);
  CHECK(v.has(GestureEvent::SwipeDown));
  CHECK(!v.has(GestureEvent::SwipeRight));
}

TEST(gesture_slow_drag_is_not_a_swipe) {
  Rec r;
  r.feed(true, 50, 120, 0);
  r.feed(true, 150, 120, 900);
  r.feed(false, 0, 0, 1000);
  CHECK(!r.has(GestureEvent::SwipeRight));
  CHECK(!r.has(GestureEvent::Tap));
}

TEST(gesture_drag_capture_for_sliders) {
  Rec r;
  r.feed(true, 40, 200, 0);
  r.g.setCaptureDrag(true);
  r.feed(true, 80, 200, 50);
  r.feed(true, 120, 200, 100);
  r.feed(false, 0, 0, 150);
  CHECK(r.has(GestureEvent::DragStart));
  CHECK(r.has(GestureEvent::Drag));
  CHECK(r.has(GestureEvent::DragEnd));
  CHECK(!r.has(GestureEvent::SwipeRight));
}

TEST(gesture_reset_swallows_rest_of_contact) {
  Rec r;
  r.feed(true, 10, 10, 0);
  r.feed(true, 10, 10, 100);
  r.g.reset();
  r.feed(true, 10, 10, 120);
  r.feed(false, 0, 0, 200);
  CHECK(r.has(GestureEvent::Cancel));
  CHECK(!r.has(GestureEvent::Tap));
  r.evs.clear();
  r.feed(true, 10, 10, 300);  // next contact works normally
  r.feed(false, 0, 0, 340);
  CHECK(r.has(GestureEvent::Tap));
}
