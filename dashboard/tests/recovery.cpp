#include "recovery.h"
#include "home_button.h"
#include <cassert>
#include <cstdint>

using namespace coastal;

struct FakeIo {
  uint32_t tick;
  uint32_t now() const { return tick; }
  void wait() { tick += 10; }
};

int main() {
  Startup startup;
  assert(!startup.waiting(0, false, false));
  startup.begin(100);
  assert(startup.waiting(10100, true, false));
  assert(startup.waiting(36100, true, false));
  assert(!startup.waiting(40100, true, true));
  assert(!startup.waiting(40200, true, false));
  startup.begin(UINT32_MAX - 99);
  assert(startup.waiting(59899, true, false));
  assert(!startup.waiting(59900, true, false));
  startup.begin(0);
  assert(!startup.waiting(15000, false, false));
  startup.begin(0);
  assert(!startup.waiting(1, true, true));

  HomeRequests home;
  FakeIo stalled{0};
  assert(!withinDeadline(stalled, 10000, [&] {
    const auto now = stalled.now();
    home.sample((now >= 100 && now < 200) || (now >= 1000 && now < 4500), now);
    return Poll::Pending;
  }));
  assert(home.take() == HomePress::Hold);
  assert(home.take() == HomePress::None);
  home.sample(true, 10100);
  home.sample(true, 10130);
  home.sample(false, 10200);
  home.sample(false, 10230);
  assert(home.take() == HomePress::Short);
  assert(home.take() == HomePress::None);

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
