#pragma once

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
}
