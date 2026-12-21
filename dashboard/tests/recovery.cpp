#include "recovery.h"
#include <cassert>
#include <cstdint>

using namespace coastal;

struct FakeIo {
  uint32_t tick;
  uint32_t now() const { return tick; }
  void wait() { tick += 10; }
};

int main() {
  FakeIo io{UINT32_MAX - 50};
  const auto start = io.now();
  assert(!withinDeadline(io, 100, [] { return Poll::Pending; }));
  assert(io.now() - start == 100);

  // A stalled source does not consume the next source's budget.
  const auto next = io.now();
  assert(withinDeadline(io, 100, [&] {
    return io.now() - next >= 80 ? Poll::Done : Poll::Pending;
  }));

  // Even a call reporting success must not publish after the deadline.
  assert(!withinDeadline(io, 100, [&] { io.tick += 110; return Poll::Done; }));
  assert(!withinDeadline(io, 100, [] { return Poll::Failed; }));

  for (unsigned stalled = 0; stalled < 3; ++stalled) {
    unsigned calls[3]{};
    auto phase = [&](unsigned index) {
      return [&, index] {
        ++calls[index];
        return index == stalled || calls[index] < 3 ? Poll::Pending : Poll::Done;
      };
    };
    const auto before = io.now();
    assert(!receiveWithinDeadlines(io, phase(0), phase(1), phase(2)));
    assert(io.now() - before == stalled * 20 + (stalled == 2 ? 15000 : 10000));
    for (auto later = stalled + 1; later < 3; ++later) assert(!calls[later]);
  }
  assert(receiveWithinDeadlines(io, [] { return Poll::Done; },
                               [] { return Poll::Done; }, [] { return Poll::Done; }));

  assert(watchdogAction(180000, 0, false) == WatchdogAction::Restart);
  assert(watchdogAction(180000, 0, true) == WatchdogAction::Wait);
  assert(watchdogAction(599999, 599990, true) == WatchdogAction::Wait);
  assert(watchdogAction(600000, 599990, true) == WatchdogAction::Rearm);
  assert(watchdogAction(600000, 0, true) == WatchdogAction::Wait);
}
