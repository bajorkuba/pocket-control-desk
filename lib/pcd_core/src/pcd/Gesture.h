// Touch gesture recogniser: tap, long press, press/release, swipe and drag.
//
// Design goals (see docs/ARCHITECTURE.md "Input"):
//  * a swipe must never trigger the button it started on: movement beyond the
//    slop radius cancels the pending press before anything is sent;
//  * momentary (press/release) controls only engage after the finger has been
//    stationary for `pressDelayMs`, which is shorter than any real swipe start;
//  * the recogniser is pure logic (no hardware access) so it is unit tested.
#pragma once

#include <cstddef>
#include <cstdint>

namespace pcd {

struct GestureConfig {
  uint16_t slopPx = 12;         // movement tolerated for a tap
  uint16_t longPressMs = 550;
  uint16_t pressDelayMs = 70;   // stationary time before PressConfirmed
  uint16_t minPressMs = 15;     // shorter contacts are treated as noise
  uint16_t swipeMinPx = 50;
  uint16_t swipeMaxMs = 700;
};

enum class GestureEvent : uint8_t {
  None,
  Down,            // finger landed
  PressConfirmed,  // finger stationary for pressDelayMs
  LongPress,       // finger stationary for longPressMs (fires once)
  Tap,             // released quickly without moving
  Release,         // released after PressConfirmed (no movement)
  Cancel,          // press aborted (moved beyond slop or reset)
  SwipeLeft,
  SwipeRight,
  SwipeUp,
  SwipeDown,
  DragStart,       // only when drag capture is enabled (sliders)
  Drag,
  DragEnd
};

struct GestureOut {
  GestureEvent ev = GestureEvent::None;
  int16_t x = 0, y = 0;            // current position
  int16_t startX = 0, startY = 0;  // where the gesture began
  uint32_t durationMs = 0;
};

class GestureRecognizer {
 public:
  explicit GestureRecognizer(const GestureConfig& cfg = GestureConfig()) : cfg_(cfg) {}
  void configure(const GestureConfig& cfg) { cfg_ = cfg; }

  // While true, movement produces Drag events instead of swipe detection.
  // Set it from the Down event handler when the touch started on a slider.
  void setCaptureDrag(bool capture) { capture_ = capture; }

  // Feed one sample (call every input poll). Returns the number of events written.
  size_t update(bool touching, int16_t x, int16_t y, uint32_t nowMs, GestureOut* out, size_t maxOut);

  // Abort the current gesture (e.g. when the screen changes underneath it).
  // A Cancel event is emitted on the next update if a press was active.
  void reset();
  bool active() const { return state_ != State::Idle; }

 private:
  enum class State : uint8_t { Idle, Pressed, Moving, Dragging, Swallowed };
  GestureConfig cfg_;
  State state_ = State::Idle;
  bool capture_ = false;
  bool pressConfirmed_ = false, longFired_ = false, pendingCancel_ = false;
  int16_t sx_ = 0, sy_ = 0, lx_ = 0, ly_ = 0;
  uint32_t t0_ = 0;
};

}  // namespace pcd
