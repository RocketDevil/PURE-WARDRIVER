#pragma once

#include <stdint.h>

// PURE WARDRIVER input lock (tester list D1). While locked, MenuFunctions
// swallows every touch and key event; the lock opens only on the unlock
// combo - the select control activated three times inside a rolling1.5 s
// window. Pure logic on purpose: host-tested in test/test_input_lock,
// no Arduino dependencies.
class InputLock {
 public:
  bool locked = false;

  static constexpr uint32_t kWindowMs = 1500;
  static constexpr uint8_t kNeeded = 3;

  void lock() {
    locked = true;
    count_ = 0;
    prev_sel_ = false;
    prev_tap_ = false;
  }

  // Raw select state (button pulse or keyboard level). Edge-detected, so
  // a held key counts once. Returns true exactly when the combo completes
  // and the lock just opened.
  bool feedSelect(bool down, uint32_t now_ms) {
    return step(down, now_ms, prev_sel_);
  }

  // Raw touch-down inside the lock-icon zone. Separate edge tracking so a
  // held finger cannot swallow a concurrent button press.
  bool feedTap(bool down, uint32_t now_ms) {
    return step(down, now_ms, prev_tap_);
  }

  void reset() {
    count_ = 0;
    prev_sel_ = false;
    prev_tap_ = false;
  }

 private:
  bool step(bool down, uint32_t now_ms, bool& prev) {
    const bool edge = down && !prev;
    prev = down;
    if (!locked || !edge) {
      return false;
    }
    if (now_ms - last_ms_ > kWindowMs) {
      count_ = 0;  // gap too long - the combo starts over
    }
    last_ms_ = now_ms;
    if (++count_ < kNeeded) {
      return false;
    }
    locked = false;
    count_ = 0;
    return true;
  }

  uint8_t count_ = 0;
  uint32_t last_ms_ = 0;
  bool prev_sel_ = false;
  bool prev_tap_ = false;
};
