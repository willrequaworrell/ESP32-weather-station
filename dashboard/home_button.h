#pragma once
#include <atomic>

namespace coastal {
enum class HomePress { None, Short, Hold };

class HomeButton {
public:
  HomePress sample(bool down, unsigned now) {
    if (down != raw) { raw = down; changedAt = now; }
    if (raw != pressed && now - changedAt >= 30) {
      pressed = raw;
      if (pressed) { held = false; pressedAt = now; }
      else if (!held) return HomePress::Short;
    }
    if (raw && pressed && !held && now - pressedAt >= 3000) {
      held = true;
      return HomePress::Hold;
    }
    return HomePress::None;
  }

private:
  bool raw = false, pressed = false, held = false;
  unsigned changedAt = 0, pressedAt = 0;
};

class HomeRequests {
public:
  void sample(bool down, unsigned now) {
    switch (button.sample(down, now)) {
      case HomePress::Hold: pending.fetch_or(Setup); break;
      case HomePress::Short: pending.fetch_xor(Diagnostics); break;
      case HomePress::None: break;
    }
  }

  HomePress take() {
    const auto requests = pending.exchange(0);
    if (requests & Setup) return HomePress::Hold;
    return requests & Diagnostics ? HomePress::Short : HomePress::None;
  }

private:
  static constexpr unsigned Setup = 1, Diagnostics = 2;
  HomeButton button;
  std::atomic<unsigned> pending{0};
};
}
