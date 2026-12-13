#include "pcd/Gesture.h"

#include <cstdlib>

namespace pcd {

namespace {
struct Emitter {
  GestureOut* out;
  size_t max, n = 0;
  void emit(GestureEvent ev, int16_t x, int16_t y, int16_t sx, int16_t sy, uint32_t dur) {
    if (n >= max) return;
    out[n].ev = ev;
    out[n].x = x;
    out[n].y = y;
    out[n].startX = sx;
    out[n].startY = sy;
    out[n].durationMs = dur;
    ++n;
  }
};
}  // namespace

void GestureRecognizer::reset() {
  if (state_ == State::Pressed || state_ == State::Dragging) pendingCancel_ = true;
  if (state_ != State::Idle) state_ = State::Swallowed;  // ignore the rest of this contact
  capture_ = false;
}

size_t GestureRecognizer::update(bool touching, int16_t x, int16_t y, uint32_t now, GestureOut* out, size_t maxOut) {
  Emitter e{out, maxOut};
  if (pendingCancel_) {
    pendingCancel_ = false;
    e.emit(GestureEvent::Cancel, lx_, ly_, sx_, sy_, now - t0_);
  }
  const uint32_t dur = now - t0_;
  switch (state_) {
    case State::Idle:
      if (touching) {
        state_ = State::Pressed;
        sx_ = lx_ = x;
        sy_ = ly_ = y;
        t0_ = now;
        pressConfirmed_ = longFired_ = false;
        capture_ = false;
        e.emit(GestureEvent::Down, x, y, x, y, 0);
      }
      break;

    case State::Swallowed:
      if (!touching) state_ = State::Idle;
      break;

    case State::Pressed: {
      if (touching) {
        lx_ = x;
        ly_ = y;
        int dx = x - sx_, dy = y - sy_;
        if (std::abs(dx) > cfg_.slopPx || std::abs(dy) > cfg_.slopPx) {
          if (capture_) {
            state_ = State::Dragging;
            e.emit(GestureEvent::DragStart, x, y, sx_, sy_, dur);
            e.emit(GestureEvent::Drag, x, y, sx_, sy_, dur);
          } else {
            state_ = State::Moving;
            e.emit(GestureEvent::Cancel, x, y, sx_, sy_, dur);
          }
          break;
        }
        if (!pressConfirmed_ && dur >= cfg_.pressDelayMs) {
          pressConfirmed_ = true;
          e.emit(GestureEvent::PressConfirmed, x, y, sx_, sy_, dur);
        }
        if (!longFired_ && dur >= cfg_.longPressMs) {
          longFired_ = true;
          e.emit(GestureEvent::LongPress, x, y, sx_, sy_, dur);
        }
      } else {
        state_ = State::Idle;
        if (pressConfirmed_ || longFired_) e.emit(GestureEvent::Release, lx_, ly_, sx_, sy_, dur);
        if (!longFired_ && dur >= cfg_.minPressMs) e.emit(GestureEvent::Tap, lx_, ly_, sx_, sy_, dur);
        else if (!longFired_ && !pressConfirmed_) e.emit(GestureEvent::Cancel, lx_, ly_, sx_, sy_, dur);
      }
      break;
    }

    case State::Moving:
      if (touching) {
        lx_ = x;
        ly_ = y;
      } else {
        state_ = State::Idle;
        int dx = lx_ - sx_, dy = ly_ - sy_;
        int adx = std::abs(dx), ady = std::abs(dy);
        if (dur <= cfg_.swipeMaxMs) {
          if (adx >= cfg_.swipeMinPx && adx > 2 * ady) {
            e.emit(dx < 0 ? GestureEvent::SwipeLeft : GestureEvent::SwipeRight, lx_, ly_, sx_, sy_, dur);
          } else if (ady >= cfg_.swipeMinPx && ady > 2 * adx) {
            e.emit(dy < 0 ? GestureEvent::SwipeUp : GestureEvent::SwipeDown, lx_, ly_, sx_, sy_, dur);
          }
        }
      }
      break;

    case State::Dragging:
      if (touching) {
        if (x != lx_ || y != ly_) {
          lx_ = x;
          ly_ = y;
          e.emit(GestureEvent::Drag, x, y, sx_, sy_, dur);
        }
      } else {
        state_ = State::Idle;
        e.emit(GestureEvent::DragEnd, lx_, ly_, sx_, sy_, dur);
      }
      break;
  }
  return e.n;
}

}  // namespace pcd
