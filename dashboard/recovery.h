#pragma once
#include <cstdint>

namespace coastal {
class Startup {
  static constexpr uint32_t ClockDeadlineMs = 60000;
  uint32_t started = 0;
  bool active = false;
public:
  void begin(uint32_t now) { started = now; active = true; }
  bool pending() const { return active; }
  bool waiting(uint32_t now, bool online, bool synced) {
    active = active && online && !synced && uint32_t(now - started) < ClockDeadlineMs;
    return active;
  }
};

enum class Poll { Pending, Done, Failed };

template<class Io, class Operation>
bool withinDeadline(Io& io, uint32_t budget, Operation operation) {
  const uint32_t start = io.now();
  while (uint32_t(io.now() - start) < budget) {
    const auto result = operation();
    if (result == Poll::Failed) return false;
    if (result == Poll::Done) return uint32_t(io.now() - start) < budget;
    io.wait();
  }
  return false;
}

template<class Io, class Connect, class Headers, class Body>
bool receiveWithinDeadlines(Io& io, Connect connect, Headers headers, Body body) {
  return withinDeadline(io, 10000, connect) &&
         withinDeadline(io, 10000, headers) &&
         withinDeadline(io, 15000, body);
}

enum class WatchdogAction { Wait, Restart, Rearm };

inline WatchdogAction watchdogAction(uint32_t uptime, uint32_t heartbeat, bool recoveryUsed) {
  constexpr uint32_t HangMs = 180000;
  constexpr uint32_t RearmMs = 600000;
  constexpr uint32_t FreshHeartbeatMs = 2000;
  const uint32_t idle = uptime - heartbeat;
  if (!recoveryUsed && idle >= HangMs) return WatchdogAction::Restart;
  if (recoveryUsed && uptime >= RearmMs && idle < FreshHeartbeatMs) return WatchdogAction::Rearm;
  return WatchdogAction::Wait;
}
}
